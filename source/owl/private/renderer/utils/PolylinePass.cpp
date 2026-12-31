/**
 * @file PolylinePass.cpp
 * @author Silmaen
 * @date 13/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "PolylinePass.h"

#include "renderer/gpu/Framebuffer.h"
#include "renderer/gpu/RenderDevice.h"
#include "renderer/gpu/RenderPass.h"
#include "renderer/gpu/RendererDescriptors.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <span>
#include <vector>

namespace owl::renderer::utils {

namespace {
constexpr auto g_blockKey = "polyline";
constexpr uint32_t g_pointBinding = 2;

auto blockId() -> gpu::RendererId {
	static const gpu::RendererId sId = gpu::RendererDescriptors::getId(g_blockKey);
	return sId;
}
}// namespace

void PolylinePass::init(gpu::RenderDevice& ioDevice) {
	mp_device = &ioDevice;
	if (m_draw || ioDevice.getApi() == gpu::RenderAPI::Type::Null)
		return;
	const std::array<gpu::BindingDecl, 2> bindings{
			gpu::BindingDecl{.binding = 0,
							 .type = gpu::BindingType::UniformBuffer,
							 .count = 1,
							 .stages = gpu::ShaderStage::VertexFragment},
			gpu::BindingDecl{.binding = g_pointBinding,
							 .type = gpu::BindingType::StorageBuffer,
							 .count = 1,
							 .stages = gpu::ShaderStage::Vertex},
	};
	gpu::RendererDescriptors::declare(ioDevice, g_blockKey, bindings);
	const gpu::RendererDescriptors::ScopedActive scoped{ioDevice, blockId()};
	m_uniforms = gpu::UniformBuffer::create(ioDevice, static_cast<uint32_t>(sizeof(Params)), 0, g_blockKey);
	m_draw = gpu::DrawData::create(ioDevice);
	std::vector<uint32_t> indices{0, 1, 2, 2, 1, 3};
	m_draw->init({{"i_Corner", gpu::ShaderDataType::Int}}, g_blockKey, indices, "polyline",
				 {.blendMode = gpu::BlendMode::Alpha, .depthTest = true, .depthWrite = false});
	const std::array<int32_t, 4> corners{0, 1, 2, 3};
	m_draw->setVertexData(corners.data(), static_cast<uint32_t>(corners.size() * sizeof(int32_t)));
}

void PolylinePass::shutdown() {
	if (!m_draw)
		return;
	m_draw.reset();
	m_uniforms.reset();
	m_pointBuffer.reset();
	m_pointCapacity = 0;
	m_points.clear();
	m_lines.clear();
	gpu::RendererDescriptors::release(g_blockKey);
}

void PolylinePass::begin(const math::mat4& iProjection, const math::mat4& iView, const ClipSpace iClipSpace) {
	m_points.clear();
	m_lines.clear();
	m_viewProjection = toClipSpace(iProjection * cameraRelativeView(iView), iClipSpace);
	const math::mat4 toWorld = inverse(iView);
	m_eye = {static_cast<double>(toWorld(0, 3)), static_cast<double>(toWorld(1, 3)),
			 static_cast<double>(toWorld(2, 3))};
	m_forward = math::vec3{-toWorld(0, 2), -toWorld(1, 2), -toWorld(2, 2)};
	m_perspective = std::abs(iProjection(3, 2)) > 1e-6f;
	m_projectionScale = std::max(std::abs(iProjection(1, 1)), 1e-12f);
	m_aspect = m_projectionScale / std::max(std::abs(iProjection(0, 0)), 1e-12f);
}

auto PolylinePass::push(const std::span<const math::vec3d> iPoints, const PolylineDrawSettings& iSettings) -> bool {
	const auto count = static_cast<uint32_t>(std::min<size_t>(iPoints.size(), RendererMesh::g_maxPolylinePoints));
	if (count < 2)
		return false;
	const bool closed = iSettings.closed && count > 2;
	const auto relative = [&](const math::vec3d& iPoint) -> math::vec4 {
		if (iSettings.model.has_value()) {
			const math::vec4 world =
					*iSettings.model * math::vec4{static_cast<float>(iPoint.x()), static_cast<float>(iPoint.y()),
												  static_cast<float>(iPoint.z()), 1.f};
			return {static_cast<float>(static_cast<double>(world.x()) - m_eye.x()),
					static_cast<float>(static_cast<double>(world.y()) - m_eye.y()),
					static_cast<float>(static_cast<double>(world.z()) - m_eye.z()), 1.f};
		}
		const math::vec3d delta = iPoint - iSettings.origin - m_eye;
		return {static_cast<float>(delta.x()), static_cast<float>(delta.y()), static_cast<float>(delta.z()), 1.f};
	};
	const auto first = static_cast<uint32_t>(m_points.size());
	// Padding: the neighbour before the first point and the ones after the last, so every corner has both sides.
	m_points.push_back(relative(closed ? iPoints[count - 1] : iPoints[0]));
	for (uint32_t index = 0; index < count; ++index) m_points.push_back(relative(iPoints[index]));
	if (closed) {
		m_points.push_back(relative(iPoints[0]));
		m_points.push_back(relative(iPoints[1]));
	} else {
		m_points.push_back(relative(iPoints[count - 1]));
	}
	const uint32_t segments = closed ? count : count - 1;
	const float dash = std::max(iSettings.dashLength, 0.f);
	const float period = dash + std::max(iSettings.gapLength, 0.f);
	const bool dashed = dash > 0.f && period > dash;
	if (dashed) {
		measureDashes(first, segments + 1, period, iSettings.screenWidth ? iSettings.viewportHeight : 0.f);
		// A closed line holds a whole number of periods, so its last dash meets the first one cleanly.
		if (const float total = m_points[size_t{first} + 1 + segments].w(); closed && total > 0.f)
			for (auto& point: std::span{m_points}.subspan(size_t{first} + 1, size_t{segments} + 1))
				point.w() *= std::max(std::round(total), 1.f) / total;
	}
	const float pixelScale =
			iSettings.viewportHeight > 0.f ? 2.f / (m_projectionScale * iSettings.viewportHeight) : 0.f;
	m_lines.push_back({.first = first,
					   .segments = segments,
					   .color = iSettings.color,
					   .width = std::max(iSettings.width, 0.f),
					   .pixelScale = pixelScale,
					   .screenWidth = iSettings.screenWidth && pixelScale > 0.f,
					   .emissive = std::max(iSettings.emissive, 0.f),
					   .dashShare = dashed ? dash / period : 1.f,
					   .entityId = iSettings.entityId});
	return true;
}

void PolylinePass::measureDashes(const uint32_t iFirst, const uint32_t iCount, const float iPeriod,
								 const float iViewportHeight) {
	const math::vec2 half{0.5f * iViewportHeight * m_aspect, 0.5f * iViewportHeight};
	const auto toClip = [this](const math::vec4& iPoint) -> math::vec4 {
		return m_viewProjection * math::vec4{iPoint.x(), iPoint.y(), iPoint.z(), 1.f};
	};
	const auto pixelLength = [&half](const math::vec4& iFrom, const math::vec4& iTo) -> double {
		const math::vec2 across{(iTo.x() / iTo.w() - iFrom.x() / iFrom.w()) * half.x(),
								(iTo.y() / iTo.w() - iFrom.y() / iFrom.w()) * half.y()};
		return static_cast<double>(across.norm());
	};
	// The length of a segment that goes behind the eye: its visible part measured, the rest in proportion.
	const auto partialLength = [&pixelLength](const math::vec4& iFront, const math::vec4& iBehind) -> double {
		constexpr float nearShare = 0.05f;
		if (iFront.w() <= 0.f)
			return 0.0;
		const float seen = iFront.w() * (1.f - nearShare) / (iFront.w() - iBehind.w());
		return pixelLength(iFront, iFront + (iBehind - iFront) * seen) / static_cast<double>(seen);
	};
	// The segments join the points after the leading neighbour.
	const auto line = std::span{m_points}.subspan(size_t{iFirst} + 1, iCount);
	double along = 0.0;
	math::vec4 previousClip = toClip(line[0]);
	line[0].w() = 0.f;
	for (uint32_t index = 1; index < iCount; ++index) {
		auto& point = line[index];
		const math::vec4 clip = toClip(point);
		if (iViewportHeight <= 0.f) {
			const math::vec4 step = point - line[index - 1];
			along += static_cast<double>(math::vec3{step.x(), step.y(), step.z()}.norm());
		} else if (clip.w() > 0.f && previousClip.w() > 0.f) {
			along += pixelLength(previousClip, clip);
		} else {
			along += clip.w() > 0.f ? partialLength(clip, previousClip) : partialLength(previousClip, clip);
		}
		point.w() = static_cast<float>(along / static_cast<double>(iPeriod));
		previousClip = clip;
	}
}

void PolylinePass::flush(const float iExposure) {
	OWL_PROFILE_FUNCTION()

	m_drawn = 0;
	if (!m_draw || m_lines.empty() || mp_device == nullptr)
		return;
	const auto total = static_cast<uint32_t>(m_points.size());
	if (total > m_pointCapacity || !m_pointBuffer) {
		m_pointCapacity = std::bit_ceil(total);
		m_pointBuffer = gpu::StorageBuffer::create(
				*mp_device, m_pointCapacity * static_cast<uint32_t>(sizeof(math::vec4)), g_pointBinding, g_blockKey);
	}
	if (!m_pointBuffer)
		return;
	m_pointBuffer->setData(m_points.data(), total * static_cast<uint32_t>(sizeof(math::vec4)), 0);
	const gpu::RendererDescriptors::ScopedActive scoped{*mp_device, blockId()};
	const float linear = gpu::Framebuffer::isLinearTargetBound() ? 1.f : 0.f;
	for (const auto& line: m_lines) {
		const int32_t dash = line.dashShare < 1.f ? std::max(static_cast<int32_t>(line.dashShare * 65536.f), 1) : 0;
		Params params{.viewProjection = m_viewProjection,
					  .color = line.color,
					  .forward = math::vec4{m_forward.x(), m_forward.y(), m_forward.z(), m_perspective ? 1.f : 0.f},
					  .params = math::vec4{line.width, line.pixelScale, line.emissive * iExposure, linear},
					  .ids = {static_cast<int32_t>(line.first), line.entityId, line.screenWidth ? 1 : 0, dash}};
		m_uniforms->setData(&params, static_cast<uint32_t>(sizeof(Params)), 0);
		m_uniforms->bind();
		m_pointBuffer->bind(g_pointBinding);
		gpu::beginRenderPass(*mp_device);
		mp_device->drawDataInstanced(m_draw, 6, line.segments);
		++m_drawn;
	}
}

}// namespace owl::renderer::utils
