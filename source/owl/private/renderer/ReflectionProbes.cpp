/**
 * @file ReflectionProbes.cpp
 * @author Silmaen
 * @date 29/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "renderer/ReflectionProbes.h"

#include "renderer/Renderer.h"
#include "renderer/gpu/DrawData.h"
#include "renderer/gpu/RenderDevice.h"
#include "renderer/gpu/RendererDescriptors.h"
#include "renderer/gpu/UniformBuffer.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <span>
#include <vector>

namespace owl::renderer {

inline namespace detail_reflectionprobes {
constexpr auto g_rendererKey = "probe_filter";
constexpr uint32_t g_smallestProbeFace = 8;

static auto blockId() -> gpu::RendererId {
	static const gpu::RendererId sId = gpu::RendererDescriptors::getId(g_rendererKey);
	return sId;
}

struct FilterUbo {
	// x: face, y: mode (0 downsample, 1 GGX), z: level read by a downsample.
	std::array<int32_t, 4> face{0, 0, 0, 0};
	// x: GGX alpha of the level, y: face size of level 0 of the capture, z: last level of the capture.
	math::vec4 params{0.f, 0.f, 0.f, 0.f};
};

struct InternalData {
	// The renderer owning this state, its engine renderer and its device.
	ReflectionProbes* owner = nullptr;
	Renderer* renderer = nullptr;
	gpu::RenderDevice* device = nullptr;
	shared<gpu::DrawData> drawData;
	shared<gpu::UniformBuffer> uniformBuffer;
};


}// namespace detail_reflectionprobes

auto getProbeLevelCount(const uint32_t iResolution) -> uint32_t {
	const uint32_t faceLevels = iResolution <= g_smallestProbeFace
										? 1u
										: static_cast<uint32_t>(std::bit_width(iResolution / g_smallestProbeFace));
	return std::clamp(faceLevels, 1u, g_maxProbeLevels);
}

auto getProbeFilterAlpha(const uint32_t iLevel, const uint32_t iLevelCount) -> float {
	if (iLevel == 0 || iLevelCount < 2)
		return 0.f;
	const float roughness = static_cast<float>(iLevel) / static_cast<float>(iLevelCount - 1);
	return roughness * roughness;
}

struct ReflectionProbes::Data : InternalData {};

ReflectionProbes::ReflectionProbes(Renderer& ioRenderer) : m_renderer{ioRenderer} {}

ReflectionProbes::~ReflectionProbes() = default;

void ReflectionProbes::init() {
	OWL_PROFILE_FUNCTION()

	if (mp_data) {
		OWL_CORE_WARN("ReflectionProbes: Already initiated.")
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
							 .type = gpu::BindingType::CombinedImageSamplerCube,
							 .count = 1,
							 .stages = gpu::ShaderStage::Fragment},
	};
	gpu::RendererDescriptors::declare(m_renderer.getDevice(), g_rendererKey, bindings);
	const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};

	std::vector<uint32_t> indices{0, 1, 2, 2, 3, 0};
	mp_data->drawData = gpu::DrawData::create(m_renderer.getDevice());
	mp_data->drawData->init({{"i_Position", gpu::ShaderDataType::Float2}}, g_rendererKey, indices, g_rendererKey,
							{.blendMode = gpu::BlendMode::Opaque, .depthTest = false, .depthWrite = false});
	constexpr std::array<float, 8> corners{-1.f, -1.f, 1.f, -1.f, 1.f, 1.f, -1.f, 1.f};
	mp_data->drawData->setVertexData(corners.data(), static_cast<uint32_t>(corners.size() * sizeof(float)));
	mp_data->uniformBuffer = gpu::UniformBuffer::create(m_renderer.getDevice(), sizeof(FilterUbo), 0, g_rendererKey);
	mp_data->uniformBuffer->bind();
}

void ReflectionProbes::shutdown() {
	OWL_PROFILE_FUNCTION()

	if (!mp_data)
		return;
	mp_data->drawData.reset();
	mp_data->uniformBuffer.reset();
	mp_data.reset();
	gpu::RendererDescriptors::release(g_rendererKey);
}

auto ReflectionProbes::isReady() -> bool { return mp_data != nullptr; }

void ReflectionProbes::drawDownsampledFace(const shared<gpu::TextureCube>& iCapture, const uint32_t iFace,
										   const uint32_t iLevel) {
	drawFace(iCapture, iFace, 0, iLevel);
}

void ReflectionProbes::drawFilteredFace(const shared<gpu::TextureCube>& iCapture, const uint32_t iFace,
										const uint32_t iLevel) {
	drawFace(iCapture, iFace, 1, iLevel);
}

void ReflectionProbes::drawFace(const shared<gpu::TextureCube>& iCapture, const uint32_t iFace, const int32_t iMode,
								const uint32_t iLevel) {
	if (!mp_data || !iCapture || iLevel == 0 || iLevel >= iCapture->getLevelCount())
		return;
	const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};
	const uint32_t levels = iCapture->getLevelCount();
	const FilterUbo params{.face = {static_cast<int32_t>(iFace), iMode, static_cast<int32_t>(iLevel - 1), 0},
						   .params = {getProbeFilterAlpha(iLevel, levels), static_cast<float>(iCapture->getFaceSize(0)),
									  static_cast<float>(levels - 1), 0.f}};
	mp_data->uniformBuffer->setData(&params, sizeof(FilterUbo), 0);
	const std::array cubes{iCapture};
	m_renderer.getDevice().bindTextures(std::span<const shared<gpu::Texture2D>>{}, cubes);
	m_renderer.getDevice().drawData(mp_data->drawData, 6);
}

}// namespace owl::renderer
