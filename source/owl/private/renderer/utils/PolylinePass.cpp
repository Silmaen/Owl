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
	const float pixelScale =
			iSettings.viewportHeight > 0.f ? 2.f / (m_projectionScale * iSettings.viewportHeight) : 0.f;
	m_lines.push_back({.first = first,
					   .segments = closed ? count : count - 1,
					   .color = iSettings.color,
					   .width = std::max(iSettings.width, 0.f),
					   .pixelScale = pixelScale,
					   .screenWidth = iSettings.screenWidth && pixelScale > 0.f,
					   .emissive = std::max(iSettings.emissive, 0.f),
					   .entityId = iSettings.entityId});
	return true;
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
		Params params{.viewProjection = m_viewProjection,
					  .color = line.color,
					  .forward = math::vec4{m_forward.x(), m_forward.y(), m_forward.z(), m_perspective ? 1.f : 0.f},
					  .params = math::vec4{line.width, line.pixelScale, line.emissive * iExposure, linear},
					  .ids = {static_cast<int32_t>(line.first), line.entityId, line.screenWidth ? 1 : 0, 0}};
		m_uniforms->setData(&params, static_cast<uint32_t>(sizeof(Params)), 0);
		m_uniforms->bind();
		m_pointBuffer->bind(g_pointBinding);
		gpu::beginRenderPass(*mp_device);
		mp_device->drawDataInstanced(m_draw, 6, line.segments);
		++m_drawn;
	}
}

}// namespace owl::renderer::utils
