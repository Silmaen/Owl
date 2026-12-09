/**
 * @file BackgroundRenderer.cpp
 * @author Silmaen
 * @date 02/15/26
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "renderer/BackgroundRenderer.h"

#include "renderer/Renderer.h"
#include "renderer/gpu/DrawData.h"
#include "renderer/gpu/Framebuffer.h"
#include "renderer/gpu/RenderDevice.h"
#include "renderer/gpu/RendererDescriptors.h"

#include <cstdint>

namespace owl::renderer {

inline namespace detail_backgroundrenderer {
// Identifier of this renderer's descriptor block, resolved once.
static auto blockId() -> gpu::RendererId {
	static const gpu::RendererId sId = gpu::RendererDescriptors::getId("Renderer2D");
	return sId;
}

struct BackgroundVertex {
	math::vec3 position;
	math::vec2 texCoord;
	float texIndex;
	math::vec4 color;
	math::vec4 topColor;
	int mode;
	int entityId;
	math::vec4 invVR0;// column 0 of inverseViewRotation
	math::vec4 invVR1;// column 1
	math::vec4 invVR2;// column 2
	math::vec4 invVR3;// column 3
	// 1 when the bound framebuffer stores linear colour (the fragment colour is decoded from sRGB).
	int linearOutput;
};

struct InternalData {
	// The renderer owning this state, its engine renderer and its device.
	BackgroundRenderer* owner = nullptr;
	Renderer* renderer = nullptr;
	gpu::RenderDevice* device = nullptr;
	shared<gpu::DrawData> drawData;
	bool pending = false;
	BackgroundRenderer::BackgroundData pendingData;
};


}// namespace detail_backgroundrenderer

struct BackgroundRenderer::Data : InternalData {};

BackgroundRenderer::BackgroundRenderer(Renderer& ioRenderer) : m_renderer{ioRenderer} {}

BackgroundRenderer::~BackgroundRenderer() = default;

void BackgroundRenderer::init() {
	OWL_PROFILE_FUNCTION()

	if (mp_data) {
		OWL_CORE_WARN("BackgroundRenderer: Already initiated.")
		mp_data.reset();
	}
	mp_data = mkUniq<Data>();
	mp_data->owner = this;
	mp_data->renderer = &m_renderer;
	mp_data->device = &m_renderer.getDevice();

	std::vector<uint32_t> indices = {0, 1, 2, 2, 3, 0};

	const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};

	mp_data->drawData = gpu::DrawData::create(m_renderer.getDevice());
	mp_data->drawData->init(
			{
					{"i_Position", gpu::ShaderDataType::Float3},
					{"i_TexCoord", gpu::ShaderDataType::Float2},
					{"i_TexIndex", gpu::ShaderDataType::Float},
					{"i_Color", gpu::ShaderDataType::Float4},
					{"i_TopColor", gpu::ShaderDataType::Float4},
					{"i_Mode", gpu::ShaderDataType::Int},
					{"i_EntityID", gpu::ShaderDataType::Int},
					{"i_InvVR0", gpu::ShaderDataType::Float4},
					{"i_InvVR1", gpu::ShaderDataType::Float4},
					{"i_InvVR2", gpu::ShaderDataType::Float4},
					{"i_InvVR3", gpu::ShaderDataType::Float4},
					{"i_LinearOutput", gpu::ShaderDataType::Int},
			},
			"background", indices, "background", {.depthTest = false, .depthWrite = false});
}

void BackgroundRenderer::shutdown() {
	OWL_PROFILE_FUNCTION()

	if (!mp_data) {
		OWL_CORE_WARN("BackgroundRenderer: Already shut down.")
		return;
	}
	mp_data->drawData.reset();
	mp_data.reset();
}

void BackgroundRenderer::drawBackground(const BackgroundData& iData) {
	OWL_PROFILE_FUNCTION()

	if (!mp_data)
		return;

	mp_data->pending = true;
	mp_data->pendingData = iData;
}

auto BackgroundRenderer::hasPending() -> bool { return mp_data && mp_data->pending; }

auto BackgroundRenderer::getPendingTexture() -> shared<gpu::Texture2D> {
	if (!mp_data || !mp_data->pending)
		return nullptr;
	const auto& data = mp_data->pendingData;
	if (data.texture && (data.mode == 2 || data.mode == 3))
		return data.texture;
	return nullptr;
}

void BackgroundRenderer::flushPending(const float iTexIndex) {
	OWL_PROFILE_FUNCTION()

	if (!mp_data || !mp_data->pending)
		return;

	const auto& data = mp_data->pendingData;
	const int linearOutput = gpu::Framebuffer::isLinearTargetBound() ? 1 : 0;

	// Extract matrix columns
	const auto& m = data.inverseViewRotation;
	const math::vec4 col0 = m.column(0);
	const math::vec4 col1 = m.column(1);
	const math::vec4 col2 = m.column(2);
	const math::vec4 col3 = m.column(3);

	// Upload fullscreen quad vertices: NDC (-1,-1) to (1,1), UVs (0,0) to (1,1)
	const std::array<BackgroundVertex, 4> vertices = {
			BackgroundVertex{{-1.0f, -1.0f, 0.0f},
							 {0.0f, 0.0f},
							 iTexIndex,
							 data.color,
							 data.topColor,
							 data.mode,
							 -1,
							 col0,
							 col1,
							 col2,
							 col3,
							 linearOutput},
			BackgroundVertex{{1.0f, -1.0f, 0.0f},
							 {1.0f, 0.0f},
							 iTexIndex,
							 data.color,
							 data.topColor,
							 data.mode,
							 -1,
							 col0,
							 col1,
							 col2,
							 col3,
							 linearOutput},
			BackgroundVertex{{1.0f, 1.0f, 0.0f},
							 {1.0f, 1.0f},
							 iTexIndex,
							 data.color,
							 data.topColor,
							 data.mode,
							 -1,
							 col0,
							 col1,
							 col2,
							 col3,
							 linearOutput},
			BackgroundVertex{{-1.0f, 1.0f, 0.0f},
							 {0.0f, 1.0f},
							 iTexIndex,
							 data.color,
							 data.topColor,
							 data.mode,
							 -1,
							 col0,
							 col1,
							 col2,
							 col3,
							 linearOutput},
	};
	mp_data->drawData->setVertexData(vertices.data(),
									 static_cast<uint32_t>(vertices.size() * sizeof(BackgroundVertex)));

	m_renderer.getDevice().drawData(mp_data->drawData, 6);

	mp_data->pending = false;
}

}// namespace owl::renderer
