/**
 * @file DecalPass.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "renderer/DecalPass.h"

#include "math/linAlgebra.h"
#include "renderer/Renderer.h"
#include "renderer/gpu/DrawData.h"
#include "renderer/gpu/Framebuffer.h"
#include "renderer/gpu/RenderDevice.h"
#include "renderer/gpu/RendererDescriptors.h"
#include "renderer/gpu/UniformBuffer.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace owl::renderer {

inline namespace detail_decal {

constexpr auto g_rendererKey = "decal";

static auto blockId() -> gpu::RendererId {
	static const gpu::RendererId sId = gpu::RendererDescriptors::getId(g_rendererKey);
	return sId;
}

struct DecalUbo {
	math::mat4 inverseViewProjection = math::identity<float, 4>();
	math::mat4 toLocal = math::identity<float, 4>();
	math::vec4 tint{1.f, 1.f, 1.f, 1.f};
	// xy: frame size in pixels, z: 1 when the target stores linear colour.
	math::vec4 frame{1.f, 1.f, 0.f, 0.f};
	// x: depth fade, y: angle fade.
	math::vec4 fade{0.f, 0.f, 0.f, 0.f};
	// x: entity id, y: 1 when textured.
	std::array<int32_t, 4> ids{-1, 0, 0, 0};
};

}// namespace detail_decal

struct DecalPass::Data {
	gpu::RenderDevice* device = nullptr;
	shared<gpu::DrawData> drawData;
	shared<gpu::UniformBuffer> uniformBuffer;
	shared<gpu::Texture2D> white;
};

DecalPass::DecalPass(Renderer& ioRenderer) : m_renderer{ioRenderer} {}

DecalPass::~DecalPass() = default;

void DecalPass::init() {
	OWL_PROFILE_FUNCTION()

	if (mp_data) {
		OWL_CORE_WARN("DecalPass: Already initiated.")
		mp_data.reset();
	}
	mp_data = mkUniq<Data>();
	mp_data->device = &m_renderer.getDevice();
	const std::array<gpu::BindingDecl, 2> bindings{
			gpu::BindingDecl{.binding = 0,
							 .type = gpu::BindingType::UniformBuffer,
							 .count = 1,
							 .stages = gpu::ShaderStage::VertexFragment},
			gpu::BindingDecl{.binding = 1,
							 .type = gpu::BindingType::CombinedImageSampler,
							 .count = 2,
							 .stages = gpu::ShaderStage::Fragment},
	};
	gpu::RendererDescriptors::declare(m_renderer.getDevice(), g_rendererKey, bindings);
	const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};
	std::vector<uint32_t> indices{0, 1, 2, 2, 3, 0};
	mp_data->drawData = gpu::DrawData::create(m_renderer.getDevice());
	mp_data->drawData->init({{"i_Position", gpu::ShaderDataType::Float2}}, g_rendererKey, indices, g_rendererKey,
							{.blendMode = gpu::BlendMode::Alpha, .depthTest = false, .depthWrite = false});
	constexpr std::array<float, 8> corners{-1.f, -1.f, 1.f, -1.f, 1.f, 1.f, -1.f, 1.f};
	mp_data->drawData->setVertexData(corners.data(), static_cast<uint32_t>(corners.size() * sizeof(float)));
	mp_data->uniformBuffer = gpu::UniformBuffer::create(m_renderer.getDevice(), sizeof(DecalUbo), 0, g_rendererKey);
	mp_data->uniformBuffer->bind();
	mp_data->white = gpu::Texture2D::create(
			m_renderer.getDevice(), gpu::Texture2D::Specification{.size = {1, 1}, .format = gpu::ImageFormat::Rgba8});
	uint32_t whiteData = 0xffffffff;
	mp_data->white->setData(&whiteData, sizeof(uint32_t));
}

void DecalPass::shutdown() {
	OWL_PROFILE_FUNCTION()

	if (!mp_data) {
		OWL_CORE_WARN("DecalPass: Already shut down.")
		return;
	}
	mp_data.reset();
	gpu::RendererDescriptors::release(g_rendererKey);
}

auto DecalPass::draw(const Inputs& iInputs) -> bool {
	OWL_PROFILE_FUNCTION()

	if (!mp_data || !iInputs.sceneDepth)
		return false;
	const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};
	DecalUbo params;
	params.inverseViewProjection = iInputs.inverseViewProjection;
	params.toLocal = inverse(iInputs.model);
	params.tint = iInputs.tint;
	params.frame = {static_cast<float>(std::max(iInputs.frameSize.x(), 1u)),
					static_cast<float>(std::max(iInputs.frameSize.y(), 1u)),
					gpu::Framebuffer::isLinearTargetBound() ? 1.f : 0.f, 0.f};
	params.fade = {std::clamp(iInputs.depthFade, 0.f, 1.f), std::clamp(iInputs.angleFade, 0.f, 1.f), 0.f, 0.f};
	params.ids = {iInputs.entityId, iInputs.image ? 1 : 0, 0, 0};
	mp_data->uniformBuffer->setData(&params, sizeof(DecalUbo), 0);
	const std::array textures{iInputs.image ? iInputs.image : mp_data->white, iInputs.sceneDepth};
	m_renderer.getDevice().bindTextures(textures);
	m_renderer.getDevice().drawData(mp_data->drawData, 6);
	++m_drawCount;
	return true;
}

}// namespace owl::renderer
