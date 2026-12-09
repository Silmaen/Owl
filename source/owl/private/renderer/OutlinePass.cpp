/**
 * @file OutlinePass.cpp
 * @author Silmaen
 * @date 23/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "renderer/OutlinePass.h"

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

inline namespace detail_outlinepass {
constexpr auto g_rendererKey = "outline";

static auto blockId() -> gpu::RendererId {
	static const gpu::RendererId sId = gpu::RendererDescriptors::getId(g_rendererKey);
	return sId;
}

struct OutlineUbo {
	math::vec4 color{1.f, 0.8f, 0.35f, 1.f};
	// xy: frame size in pixels, z: line width in pixels, w: opacity of the hidden edges.
	math::vec4 frame{1.f, 1.f, 2.f, 0.35f};
	// x: 1 when the scene depth is bound.
	std::array<int32_t, 4> flags{0, 0, 0, 0};
};

struct InternalData {
	// The renderer owning this state, its engine renderer and its device.
	OutlinePass* owner = nullptr;
	Renderer* renderer = nullptr;
	gpu::RenderDevice* device = nullptr;
	shared<gpu::DrawData> drawData;
	shared<gpu::UniformBuffer> uniformBuffer;
	OutlineUbo params;
};


}// namespace detail_outlinepass

struct OutlinePass::Data : InternalData {};

OutlinePass::OutlinePass(Renderer& ioRenderer) : m_renderer{ioRenderer} {}

OutlinePass::~OutlinePass() = default;

void OutlinePass::init() {
	OWL_PROFILE_FUNCTION()

	if (mp_data) {
		OWL_CORE_WARN("OutlinePass: Already initiated.")
		mp_data.reset();
	}
	mp_data = mkUniq<Data>();
	mp_data->owner = this;
	mp_data->renderer = &m_renderer;
	mp_data->device = &m_renderer.getDevice();
	const std::array<gpu::BindingDecl, 2> bindings{
			gpu::BindingDecl{.binding = 0,
							 .type = gpu::BindingType::UniformBuffer,
							 .count = 1,
							 .stages = gpu::ShaderStage::Fragment},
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
	mp_data->uniformBuffer = gpu::UniformBuffer::create(m_renderer.getDevice(), sizeof(OutlineUbo), 0, g_rendererKey);
	mp_data->uniformBuffer->bind();
}

void OutlinePass::shutdown() {
	OWL_PROFILE_FUNCTION()

	if (!mp_data) {
		OWL_CORE_WARN("OutlinePass: Already shut down.")
		return;
	}
	mp_data->drawData.reset();
	mp_data->uniformBuffer.reset();
	mp_data.reset();
	gpu::RendererDescriptors::release(g_rendererKey);
}

void OutlinePass::draw(const OutlineInputs& iInputs) {
	OWL_PROFILE_FUNCTION()

	if (!mp_data || !iInputs.mask)
		return;
	const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};
	auto& params = mp_data->params;
	params.color = iInputs.color;
	params.frame = math::vec4{static_cast<float>(std::max(iInputs.frameSize.x(), 1u)),
							  static_cast<float>(std::max(iInputs.frameSize.y(), 1u)),
							  std::clamp(iInputs.width, 1.f, 8.f), std::clamp(iInputs.hiddenOpacity, 0.f, 1.f)};
	params.flags = {iInputs.sceneDepth ? 1 : 0, 0, 0, 0};
	mp_data->uniformBuffer->setData(&params, sizeof(OutlineUbo), 0);
	const std::array textures{iInputs.mask, iInputs.sceneDepth ? iInputs.sceneDepth : iInputs.mask};
	m_renderer.getDevice().bindTextures(textures);
	m_renderer.getDevice().drawData(mp_data->drawData, 6);
}

}// namespace owl::renderer
