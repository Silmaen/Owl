/**
 * @file RenderAPI.cpp
 * @author Silmaen
 * @date 09/12/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "GpuProfiler.h"
#include "RenderAPI.h"

#include "BindingTable.h"
#include "Shader.h"
#include "StorageBuffer.h"
#include "Texture.h"
#include "app/Application.h"
#include "core/external/opengl46.h"
#include "renderer/ClipSpace.h"

#include <algorithm>

namespace owl::renderer::gpu::opengl {

namespace {
[[maybe_unused]] void messageCallback(unsigned iSource, unsigned iType, unsigned iId, const unsigned iSeverity,
									  [[maybe_unused]] int iLength, const char* iMessage, const void* iUserParam) {
	switch (iSeverity) {
		case GL_DEBUG_SEVERITY_HIGH:
			OWL_CORE_ERROR("OpenGL: {}({})-{}: {} ({})", iSource, iType, iId, iMessage, iUserParam)
			return;
		case GL_DEBUG_SEVERITY_MEDIUM:
			OWL_CORE_WARN("OpenGL: {}({})-{}: {} ({})", iSource, iType, iId, iMessage, iUserParam)
			return;
		case GL_DEBUG_SEVERITY_LOW:
			OWL_CORE_DEBUG("OpenGL: {}({})-{}: {} ({})", iSource, iType, iId, iMessage, iUserParam)
			return;
		case GL_DEBUG_SEVERITY_NOTIFICATION:
			OWL_CORE_TRACE("OpenGL: {}({})-{}: {} ({})", iSource, iType, iId, iMessage, iUserParam)
			return;
		default:
			OWL_CORE_TRACE("OpenGL: {}({})-{}: {} ({})", iSource, iType, iId, iMessage, iUserParam)
	}

	OWL_CORE_ASSERT(false, "Unknown severity level!")
}
}// namespace

void RenderAPI::init() {
	OWL_PROFILE_FUNCTION()

	auto [major, minor] = app::Application::get().getWindow().getGraphContext()->getVersion();
	if (const bool goodVersion = major > 4 || (major == 4 && minor >= 5); !goodVersion) {
		setState(State::Error);
		OWL_CORE_ERROR("OpenGL: The renderer needs OpenGL 4.5 or later, version {}.{} found.", major, minor)
	}

	if (getState() != State::Created)
		return;
#ifdef OWL_DEBUG_BUILD
	glEnable(GL_DEBUG_OUTPUT);
	glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
	glDebugMessageCallback(messageCallback, nullptr);

	glDebugMessageControl(GL_DONT_CARE, GL_DONT_CARE, GL_DEBUG_SEVERITY_NOTIFICATION, 0, nullptr, GL_FALSE);
#endif

	OWL_CORE_DEBUG("OpenGL: Shaders loaded as {}.",
				   getShaderFormat() == ShaderFormat::Spirv ? "SPIR-V" : "GLSL 4.50 (no GL_ARB_gl_spirv)")

	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

	// Reversed-Z in [0, 1] as on Vulkan: the float depth buffer keeps its precision at any distance.
	glClipControl(GL_LOWER_LEFT, GL_ZERO_TO_ONE);
	glDepthFunc(GL_GREATER);
	glClearDepth(static_cast<GLdouble>(g_farDepth));

	// Every draw applies its own PipelineState (depth, culling, blending); only the line style is global.
	glEnable(GL_LINE_SMOOTH);
	glLineWidth(2.0f);
	glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);

	// renderer is now ready
	setState(State::Ready);
}

void RenderAPI::setViewport(const uint32_t iX, const uint32_t iY, const uint32_t iWidth, const uint32_t iHeight) {
	glViewport(static_cast<int32_t>(iX), static_cast<int32_t>(iY), static_cast<int32_t>(iWidth),
			   static_cast<int32_t>(iHeight));
}

void RenderAPI::setScissor(const math::vec2ui& iPosition, const math::vec2ui& iSize, const uint32_t iTargetHeight) {
	const uint32_t top = std::min(iPosition.y(), iTargetHeight);
	const uint32_t height = std::min(iSize.y(), iTargetHeight - top);
	glEnable(GL_SCISSOR_TEST);
	glScissor(static_cast<int32_t>(iPosition.x()), static_cast<int32_t>(iTargetHeight - top - height),
			  static_cast<int32_t>(iSize.x()), static_cast<int32_t>(height));
}

void RenderAPI::clearScissor() { glDisable(GL_SCISSOR_TEST); }

void RenderAPI::setClearColor(const math::vec4& iColor) {
	glClearColor(iColor.r(), iColor.g(), iColor.b(), iColor.a());
}

void RenderAPI::clear() {
	// glClear honours the depth mask: a draw that left it off would keep the old depth.
	glDepthMask(GL_TRUE);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	m_appliedState.reset();
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

auto RenderAPI::prepareDraw(const shared<DrawData>& iData) -> uint32_t {
	const auto& state = iData->getPipelineState();
	const bool depthMask = !state.depthTest || state.depthWrite;
	const bool first = !m_appliedState.has_value();
	if (first || m_appliedState->depthTest != state.depthTest) {
		if (state.depthTest)
			glEnable(GL_DEPTH_TEST);
		else
			glDisable(GL_DEPTH_TEST);
	}
	if (first || (!m_appliedState->depthTest || m_appliedState->depthWrite) != depthMask)
		glDepthMask(depthMask ? GL_TRUE : GL_FALSE);
	if (first || m_appliedState->cullMode != state.cullMode) {
		if (state.cullMode == CullMode::None) {
			glDisable(GL_CULL_FACE);
		} else {
			glEnable(GL_CULL_FACE);
			glCullFace(state.cullMode == CullMode::Back ? GL_BACK : GL_FRONT);
		}
	}
	if (first || m_appliedState->blendMode != state.blendMode) {
		if (state.blendMode == BlendMode::Opaque)
			glDisable(GL_BLEND);
		else
			glEnable(GL_BLEND);
		if (state.blendMode == BlendMode::Additive)
			glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ZERO, GL_ONE);
		else if (state.blendMode == BlendMode::Premultiplied)
			glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
		else if (state.blendMode == BlendMode::Alpha && (first || m_appliedState->blendMode == BlendMode::Additive ||
														 m_appliedState->blendMode == BlendMode::Premultiplied))
			glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	}
	if (first || m_appliedState->colorWrite != state.colorWrite) {
		const GLboolean mask = state.colorWrite ? GL_TRUE : GL_FALSE;
		glColorMask(mask, mask, mask, mask);
	}
	m_appliedState = state;
	iData->bind();
	BindingTable::applyActive();
	return state.topology == PrimitiveTopology::Lines ? GL_LINES : GL_TRIANGLES;
}

void RenderAPI::drawData(const shared<DrawData>& iData, const uint32_t iIndexCount) {
	const auto mode = prepareDraw(iData);
	const uint32_t count = (iIndexCount != 0u) ? iIndexCount : iData->getIndexCount();
	glDrawElements(mode, static_cast<int32_t>(count), GL_UNSIGNED_INT, nullptr);
}

void RenderAPI::drawDataInstanced(const shared<DrawData>& iData, const uint32_t iIndexCount,
								  const uint32_t iInstanceCount) {
	if (iInstanceCount == 0)
		return;
	const auto mode = prepareDraw(iData);
	const uint32_t count = (iIndexCount != 0u) ? iIndexCount : iData->getIndexCount();
	glDrawElementsInstanced(mode, static_cast<int32_t>(count), GL_UNSIGNED_INT, nullptr,
							static_cast<int32_t>(iInstanceCount));
}

void RenderAPI::bindTextures(const std::span<const shared<renderer::gpu::Texture2D>> iTextures) {
	thread_local std::vector<uint32_t> names;
	names.clear();
	for (const auto& texture: iTextures)
		names.push_back(texture ? static_cast<uint32_t>(texture->getRendererId()) : 0u);
	BindingTable::bindTextures(names);
}

void RenderAPI::bindTextures(const std::span<const shared<renderer::gpu::Texture2D>> iTextures,
							 const std::span<const shared<renderer::gpu::TextureCube>> iCubes) {
	thread_local std::vector<uint32_t> names;
	names.clear();
	for (const auto& texture: iTextures)
		names.push_back(texture ? static_cast<uint32_t>(texture->getRendererId()) : 0u);
	for (const auto& cube: iCubes) names.push_back(cube ? static_cast<uint32_t>(cube->getRendererId()) : 0u);
	BindingTable::bindTextures(names);
}

auto RenderAPI::supportsFormat(const ImageFormat iFormat) const -> bool {
	switch (iFormat) {
		case ImageFormat::Bc7:
			return GLAD_GL_VERSION_4_2 != 0 || GLAD_GL_ARB_texture_compression_bptc != 0;
		case ImageFormat::Astc4x4:
			return GLAD_GL_KHR_texture_compression_astc_ldr != 0;
		case ImageFormat::None:
		case ImageFormat::R8:
		case ImageFormat::Rgb8:
		case ImageFormat::Rgba8:
		case ImageFormat::Rgba32F:
		case ImageFormat::R32F:
		case ImageFormat::Rgba16F:
			return true;
	}
	return false;
}

auto RenderAPI::getMaxTextureSlots() const -> uint32_t {
	int32_t textureUnits = 0;
	glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS, &textureUnits);
	return std::min(32u, static_cast<uint32_t>(textureUnits));
}


void RenderAPI::storageBufferMemoryBarrier() {
	glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT | GL_VERTEX_ATTRIB_ARRAY_BARRIER_BIT | GL_UNIFORM_BARRIER_BIT |
					GL_COMMAND_BARRIER_BIT);
}

void RenderAPI::drawIndexedIndirect(const shared<DrawData>& iData,
									const shared<renderer::gpu::StorageBuffer>& iCommandBuffer,
									const shared<renderer::gpu::StorageBuffer>& iCountBuffer,
									const uint32_t iMaxDrawCount) {
	if (!iData || !iCommandBuffer || !iCountBuffer || iMaxDrawCount == 0)
		return;
	const auto mode = prepareDraw(iData);
	const auto* cmdSsbo = dynamic_cast<const StorageBuffer*>(iCommandBuffer.get());
	const auto* countSsbo = dynamic_cast<const StorageBuffer*>(iCountBuffer.get());
	if (cmdSsbo == nullptr || countSsbo == nullptr || cmdSsbo->getHandle() == 0 || countSsbo->getHandle() == 0) {
		OWL_CORE_WARN_ONCE("OpenGL: drawIndexedIndirect called with non-OpenGL or empty SSBOs.")
		return;
	}
	if (glad_glMultiDrawElementsIndirectCount == nullptr) {
		OWL_CORE_WARN_ONCE("OpenGL: drawIndexedIndirect needs OpenGL 4.6 or GL_ARB_indirect_parameters, skipped.")
		return;
	}
	glBindBuffer(GL_DRAW_INDIRECT_BUFFER, cmdSsbo->getHandle());
	glBindBuffer(GL_PARAMETER_BUFFER, countSsbo->getHandle());
	glMultiDrawElementsIndirectCount(mode, GL_UNSIGNED_INT, /*indirect=*/nullptr,
									 /*drawcount=*/0, static_cast<GLsizei>(iMaxDrawCount),
									 /*stride=*/static_cast<GLsizei>(sizeof(uint32_t) * 5));
	glBindBuffer(GL_DRAW_INDIRECT_BUFFER, 0);
	glBindBuffer(GL_PARAMETER_BUFFER, 0);
}

void RenderAPI::drawIndexedIndirectAt(const shared<DrawData>& iData,
									  const shared<renderer::gpu::StorageBuffer>& iCommandBuffer,
									  const uint32_t iCommandIndex) {
	if (!iData || !iCommandBuffer)
		return;
	const auto* cmdSsbo = dynamic_cast<const StorageBuffer*>(iCommandBuffer.get());
	if (cmdSsbo == nullptr || cmdSsbo->getHandle() == 0) {
		OWL_CORE_WARN_ONCE("OpenGL: drawIndexedIndirectAt called with a non-OpenGL or empty SSBO.")
		return;
	}
	const auto mode = prepareDraw(iData);
	constexpr uintptr_t stride = sizeof(uint32_t) * 5;
	glBindBuffer(GL_DRAW_INDIRECT_BUFFER, cmdSsbo->getHandle());
	// NOLINTNEXTLINE(performance-no-int-to-ptr): the GL API takes the offset in the indirect buffer as a pointer.
	glDrawElementsIndirect(mode, GL_UNSIGNED_INT, reinterpret_cast<const void*>(iCommandIndex * stride));
	glBindBuffer(GL_DRAW_INDIRECT_BUFFER, 0);
}

RenderAPI::~RenderAPI() {
	if (m_queriesCreated)
		glDeleteQueries(static_cast<GLsizei>(g_slotCount * 2), m_queries.front().data());
}

auto RenderAPI::hasGpuTimestamps() const -> bool {
	if (getState() != State::Ready)
		return false;
	GLint bits = 0;
	glGetQueryiv(GL_TIMESTAMP, GL_QUERY_COUNTER_BITS, &bits);
	return bits > 0;
}

void RenderAPI::setGpuTimestampsEnabled(const bool iEnabled) {
	if (iEnabled == m_timingEnabled)
		return;
	if (!iEnabled) {
		m_timingEnabled = false;
		m_frameOpen = false;
		return;
	}
	if (!hasGpuTimestamps()) {
		OWL_CORE_WARN("OpenGL: GPU timestamps are not supported by the context.")
		return;
	}
	if (!m_queriesCreated) {
		glGenQueries(static_cast<GLsizei>(g_slotCount * 2), m_queries.front().data());
		m_queriesCreated = true;
	}
	m_slotFrame.fill(0);
	m_completed.clear();
	m_frameId = 0;
	m_frameOpen = false;
	m_timingEnabled = true;
}

void RenderAPI::beginFrame() {
	GpuProfiler::beginFrame();
	if (!m_timingEnabled)
		return;
	++m_frameId;
	const auto slot = static_cast<size_t>(m_frameId % g_slotCount);
	if (m_slotFrame[slot] != 0)
		harvest(slot);
	m_slotFrame[slot] = m_frameId;
	glQueryCounter(m_queries[slot][0], GL_TIMESTAMP);
	m_frameOpen = true;
}

void RenderAPI::endFrame() {
	GpuProfiler::endFrame();
	if (!m_timingEnabled || !m_frameOpen)
		return;
	glQueryCounter(m_queries[static_cast<size_t>(m_frameId % g_slotCount)][1], GL_TIMESTAMP);
	m_frameOpen = false;
}

void RenderAPI::harvest(const size_t iSlot) {
	GpuFrameTiming timing{.frameId = m_slotFrame[iSlot], .busyMs = 0.0, .spanMs = 0.0, .intervalCount = 0};
	GLint available = 0;
	glGetQueryObjectiv(m_queries[iSlot][1], GL_QUERY_RESULT_AVAILABLE, &available);
	if (available != 0) {
		GLuint64 begin = 0;
		GLuint64 end = 0;
		glGetQueryObjectui64v(m_queries[iSlot][0], GL_QUERY_RESULT, &begin);
		glGetQueryObjectui64v(m_queries[iSlot][1], GL_QUERY_RESULT, &end);
		if (end >= begin) {
			timing.spanMs = static_cast<double>(end - begin) * 1e-6;
			timing.busyMs = timing.spanMs;
			timing.intervalCount = 1;
		}
	}
	// Nobody may hand the timings over (the dynamic resolution reads the last one only): the oldest go.
	if (m_completed.size() >= g_maxPendingTimings)
		m_completed.erase(m_completed.begin());
	m_completed.push_back(timing);
	if (timing.intervalCount > 0)
		m_lastTiming = timing;
	m_slotFrame[iSlot] = 0;
}

auto RenderAPI::getLastGpuFrameTiming() const -> std::optional<GpuFrameTiming> { return m_lastTiming; }

auto RenderAPI::popGpuFrameTimings() -> std::vector<GpuFrameTiming> {
	std::vector<GpuFrameTiming> out;
	out.swap(m_completed);
	return out;
}

auto RenderAPI::getDeviceName() const -> std::string {
	if (getState() != State::Ready)
		return "none";
	const auto* const name = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
	return name == nullptr ? std::string{"unknown"} : std::string{name};
}

}// namespace owl::renderer::gpu::opengl
