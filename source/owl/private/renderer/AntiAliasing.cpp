/**
 * @file AntiAliasing.cpp
 * @author Silmaen
 * @date 14/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "renderer/AntiAliasing.h"
#include "renderer/Renderer.h"
#include "renderer/gpu/DrawData.h"
#include "renderer/gpu/RenderDevice.h"
#include "renderer/gpu/RendererDescriptors.h"
#include "renderer/gpu/UniformBuffer.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace owl::renderer {

namespace {

constexpr auto g_rendererKey = "fxaa";
constexpr auto g_shaderFolder = "post_process";

auto blockId() -> gpu::RendererId {
	static const gpu::RendererId sId = gpu::RendererDescriptors::getId(g_rendererKey);
	return sId;
}

struct FxaaUbo {
	// xy: size of the frame in pixels, z: edge threshold, w: subpixel smoothing.
	math::vec4 frame{1.f, 1.f, 0.125f, 0.75f};
};

}// namespace

struct AntiAliasing::Data {
	shared<gpu::DrawData> drawData;
	shared<gpu::UniformBuffer> uniformBuffer;
};

AntiAliasing::AntiAliasing(Renderer& ioRenderer) : m_renderer{ioRenderer} {}

AntiAliasing::~AntiAliasing() = default;

void AntiAliasing::init() {
	OWL_PROFILE_FUNCTION()

	if (mp_data) {
		OWL_CORE_WARN("AntiAliasing: Already initiated.")
		mp_data.reset();
	}
	mp_data = mkUniq<Data>();
	const std::array<gpu::BindingDecl, 2> bindings{
			gpu::BindingDecl{.binding = 0,
							 .type = gpu::BindingType::UniformBuffer,
							 .count = 1,
							 .stages = gpu::ShaderStage::Fragment},
			gpu::BindingDecl{.binding = 1,
							 .type = gpu::BindingType::CombinedImageSampler,
							 .count = 1,
							 .stages = gpu::ShaderStage::Fragment},
	};
	gpu::RendererDescriptors::declare(m_renderer.getDevice(), g_rendererKey, bindings);
	const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};
	std::vector<uint32_t> indices{0, 1, 2, 2, 3, 0};
	mp_data->drawData = gpu::DrawData::create(m_renderer.getDevice());
	mp_data->drawData->init({{"i_Position", gpu::ShaderDataType::Float2}}, g_shaderFolder, indices, g_rendererKey,
							{.blendMode = gpu::BlendMode::Opaque, .depthTest = false, .depthWrite = false});
	constexpr std::array<float, 8> corners{-1.f, -1.f, 1.f, -1.f, 1.f, 1.f, -1.f, 1.f};
	mp_data->drawData->setVertexData(corners.data(), static_cast<uint32_t>(corners.size() * sizeof(float)));
	mp_data->uniformBuffer = gpu::UniformBuffer::create(m_renderer.getDevice(), sizeof(FxaaUbo), 0, g_rendererKey);
	mp_data->uniformBuffer->bind();
}

void AntiAliasing::shutdown() {
	OWL_PROFILE_FUNCTION()

	if (!mp_data) {
		OWL_CORE_WARN("AntiAliasing: Already shut down.")
		return;
	}
	mp_data.reset();
	gpu::RendererDescriptors::release(g_rendererKey);
}

void AntiAliasing::draw(const shared<gpu::Texture2D>& iDisplay, const PostProcessSettings& iSettings,
						const math::vec2ui& iFrameSize) {
	OWL_PROFILE_FUNCTION()

	if (!mp_data || !iDisplay)
		return;
	const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};
	const FxaaUbo params{.frame = {static_cast<float>(iFrameSize.x()), static_cast<float>(iFrameSize.y()),
								   std::clamp(iSettings.antiAliasingThreshold, 0.063f, 0.333f),
								   std::clamp(iSettings.antiAliasingSubpixel, 0.f, 1.f)}};
	mp_data->uniformBuffer->setData(&params, sizeof(FxaaUbo), 0);
	const std::array textures{iDisplay};
	m_renderer.getDevice().bindTextures(textures);
	m_renderer.getDevice().drawData(mp_data->drawData, 6);
}

}// namespace owl::renderer
