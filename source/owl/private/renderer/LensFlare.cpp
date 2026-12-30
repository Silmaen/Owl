/**
 * @file LensFlare.cpp
 * @author Silmaen
 * @date 29/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "renderer/LensFlare.h"

#include "renderer/Renderer.h"
#include "renderer/gpu/DrawData.h"
#include "renderer/gpu/Framebuffer.h"
#include "renderer/gpu/RenderDevice.h"
#include "renderer/gpu/RendererDescriptors.h"
#include "renderer/gpu/UniformBuffer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace owl::renderer {

inline namespace detail_lensflare {

constexpr auto g_rendererKey = "lens_flare";

static auto blockId() -> gpu::RendererId {
	static const gpu::RendererId sId = gpu::RendererDescriptors::getId(g_rendererKey);
	return sId;
}

struct FlareUbo {
	math::mat4 viewProjection = math::identity<float, 4>();
	std::array<math::vec4, LensFlare::g_maxSources> sources{};
	std::array<math::vec4, LensFlare::g_maxSources> colors{};
	std::array<math::vec4, LensFlare::g_maxSources> discs{};
	math::vec4 params{0.f, 0.f, 0.f, 0.f};
	math::vec4 frame{1.f, 1.f, 1.f, 0.f};
	std::array<uint32_t, 4> counts{0, 0, 0, 0};
};

struct InternalData {
	// The renderer owning this state, its engine renderer and its device.
	LensFlare* owner = nullptr;
	Renderer* renderer = nullptr;
	gpu::RenderDevice* device = nullptr;
	shared<gpu::DrawData> copyDraw;
	shared<gpu::DrawData> flareDraw;
	shared<gpu::UniformBuffer> uniforms;
	FlareUbo ubo;
	RenderGraph::Resource color;
	RenderGraph::Resource depth;
	uint32_t instances = 0;
	// Shares of the sources, one texel per slot: those of the frame before are read while the others are written.
	std::array<shared<gpu::Framebuffer>, 2> shares;
	uint32_t current = 0;
	// Whether the current shares were ever drawn.
	bool drawn = false;
	// The light each slot holds from frame to frame, 0 for an empty one.
	std::array<uint64_t, LensFlare::g_maxSources> slots{};
};


// Slot of each source and whether it held it the frame before; a light keeps its slot while it flares.
static auto assignSlots(std::array<uint64_t, LensFlare::g_maxSources>& ioSlots,
						const std::span<const LensFlareSource> iSources)
		-> std::array<std::pair<uint32_t, bool>, LensFlare::g_maxSources> {
	std::array<std::pair<uint32_t, bool>, LensFlare::g_maxSources> places{};
	std::array<bool, LensFlare::g_maxSources> used{};
	for (size_t rank = 0; rank < iSources.size(); ++rank) {
		for (uint32_t slot = 0; iSources[rank].id != 0 && !places[rank].second && slot < ioSlots.size(); ++slot) {
			if (ioSlots[slot] != iSources[rank].id || used[slot])
				continue;
			places[rank] = {slot, true};
			used[slot] = true;
		}
	}
	for (size_t rank = 0; rank < iSources.size(); ++rank) {
		if (places[rank].second)
			continue;
		const auto slot = static_cast<uint32_t>(std::ranges::find(used, false) - used.begin());
		places[rank] = {slot, false};
		used[slot] = true;
		ioSlots[slot] = iSources[rank].id;
	}
	for (size_t slot = 0; slot < ioSlots.size(); ++slot)
		if (!used[slot])
			ioSlots[slot] = 0;
	return places;
}

}// namespace detail_lensflare

struct LensFlare::Data : InternalData {};

LensFlare::LensFlare(Renderer& ioRenderer) : m_renderer{ioRenderer} {}

LensFlare::~LensFlare() = default;

void LensFlare::init() {
	OWL_PROFILE_FUNCTION()

	mp_data = mkUniq<Data>();
	mp_data->owner = this;
	mp_data->renderer = &m_renderer;
	mp_data->device = &m_renderer.getDevice();
	const std::array<gpu::BindingDecl, 2> bindings{
			gpu::BindingDecl{.binding = 0,
							 .type = gpu::BindingType::UniformBuffer,
							 .count = 1,
							 .stages = gpu::ShaderStage::VertexFragment},
			gpu::BindingDecl{.binding = 1,
							 .type = gpu::BindingType::CombinedImageSampler,
							 .count = 3,
							 .stages = gpu::ShaderStage::VertexFragment},
	};
	gpu::RendererDescriptors::declare(m_renderer.getDevice(), g_rendererKey, bindings);
	const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};
	constexpr std::array<int32_t, 4> corners{0, 1, 2, 3};
	for (const auto blend: {gpu::BlendMode::Opaque, gpu::BlendMode::Additive}) {
		std::vector<uint32_t> indices{0, 1, 2, 2, 3, 0};
		auto draw = gpu::DrawData::create(m_renderer.getDevice());
		draw->init({{"i_CornerIndex", gpu::ShaderDataType::Int}}, g_rendererKey, indices, "lens_flare",
				   {.blendMode = blend, .depthTest = false, .depthWrite = false});
		draw->setVertexData(corners.data(), static_cast<uint32_t>(corners.size() * sizeof(int32_t)));
		(blend == gpu::BlendMode::Opaque ? mp_data->copyDraw : mp_data->flareDraw) = std::move(draw);
	}
	mp_data->uniforms = gpu::UniformBuffer::create(m_renderer.getDevice(), static_cast<uint32_t>(sizeof(FlareUbo)), 0,
												   g_rendererKey);
	mp_data->uniforms->bind();
}

void LensFlare::shutdown() {
	if (!mp_data)
		return;
	mp_data.reset();
	gpu::RendererDescriptors::release(g_rendererKey);
}

auto LensFlare::ghostOffset(const uint32_t iGhost, const float iSpacing) -> float {
	return 1.f - iSpacing * static_cast<float>(iGhost + 1);
}

auto LensFlare::brightnessOf(const float iIntensity, const float iDistance, const float iExposure,
							 const float iStrength) -> float {
	const float illuminance = iDistance > 0.f ? iIntensity / std::max(iDistance * iDistance, 1e-2f) : iIntensity;
	return std::clamp(illuminance * iExposure * std::max(iStrength, 0.f), 0.f, g_maxBrightness);
}

auto LensFlare::getEaseShare(const float iSeconds) -> float {
	return iSeconds > 0.f ? 1.f - std::exp(-iSeconds / g_easeSeconds) : 1.f;
}

auto LensFlare::recordLensFlares(RenderGraph& ioGraph, const RenderGraph::Resource iColor,
								 const RenderGraph::Resource iDepth, const PostProcessSettings& iSettings,
								 const math::mat4& iViewProjection, const std::span<const LensFlareSource> iSources,
								 const math::vec2ui& iFrameSize, const float iSeconds) -> RenderGraph::Resource {
	using Graph = RenderGraph;
	if (!mp_data || !iSettings.lensFlare || !iDepth.isValid() || iSources.empty() || iFrameSize.y() == 0)
		return {};
	for (auto& share: mp_data->shares) {
		if (!share)
			share = Graph::createTargetFramebuffer(m_renderer.getDevice(), Graph::TargetFormat::Linear,
												   {g_maxSources, 1});
		if (!share)
			return {};
	}
	auto& ubo = mp_data->ubo;
	const auto sources = iSources.first(std::min<size_t>(iSources.size(), g_maxSources));
	const auto places = assignSlots(mp_data->slots, sources);
	// The second row of a view-projection is as long as the focal length, in half frame heights.
	const math::vec3 row{iViewProjection(1, 0), iViewProjection(1, 1), iViewProjection(1, 2)};
	const float focal = row.norm();
	ubo.colors = {};
	uint32_t count = 0;
	const float intensity = std::max(iSettings.lensFlareIntensity, 0.f);
	for (size_t rank = 0; rank < sources.size(); ++rank) {
		const auto& source = sources[rank];
		const auto [index, known] = places[rank];
		count = std::max(count, index + 1);
		ubo.discs[index] = {std::tan(std::clamp(source.angularRadius, 0.f, 1.5f)) * focal,
							known ? getEaseShare(iSeconds) : 1.f, 0.f, 0.f};
		ubo.sources[index] = math::vec4{source.position.x(), source.position.y(), source.position.z(),
										source.directional ? 0.f : 1.f};
		ubo.colors[index] = math::vec4{source.color.x() * intensity, source.color.y() * intensity,
									   source.color.z() * intensity, 0.f};
	}
	const uint32_t ghosts = std::min(iSettings.lensFlareGhosts, g_maxGhosts);
	ubo.viewProjection = iViewProjection;
	ubo.params = math::vec4{static_cast<float>(ghosts), std::max(iSettings.lensFlareSpacing, 0.f),
							std::max(iSettings.lensFlareHalo, 0.f), std::max(iSettings.lensFlareSize, 0.f)};
	ubo.frame = math::vec4{static_cast<float>(iFrameSize.x()), static_cast<float>(iFrameSize.y()),
						   static_cast<float>(iFrameSize.x()) / static_cast<float>(iFrameSize.y()), 0.f};
	ubo.counts = {count, 0, 0, 0};
	mp_data->color = iColor;
	mp_data->depth = iDepth;
	mp_data->instances = count * (ghosts + 2);
	const uint32_t written = mp_data->current ^ 1u;
	// Shares never drawn are never sampled: the colour fills their slot.
	const auto before = mp_data->drawn
								? ioGraph.importFramebuffer("flare shares before", *mp_data->shares[mp_data->current])
								: iColor;
	const auto shares = ioGraph.importFramebuffer("flare shares", *mp_data->shares[written]);
	mp_data->current = written;
	mp_data->drawn = true;
	ioGraph.addPass(
			"flare shares",
			[iColor, iDepth, before, shares](Graph::PassBuilder& ioBuilder) -> void {
				ioBuilder.read(iColor);
				ioBuilder.read(iDepth);
				ioBuilder.read(before);
				ioBuilder.write(shares);
			},
			[this, before](const Graph::PassContext& iContext) -> void {
				if (!mp_data)
					return;
				const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};
				const std::array textures{iContext.getTexture(mp_data->color), iContext.getTexture(mp_data->depth),
										  iContext.getTexture(before)};
				mp_data->ubo.frame.w() = 2.f;
				mp_data->uniforms->setData(&mp_data->ubo, static_cast<uint32_t>(sizeof(FlareUbo)), 0);
				m_renderer.getDevice().bindTextures(textures);
				m_renderer.getDevice().drawData(mp_data->copyDraw, 6);
			});
	const auto target = ioGraph.createTarget("lens flares", Graph::TargetFormat::Linear);
	ioGraph.addPass(
			"lens flares",
			[iColor, iDepth, shares, target](Graph::PassBuilder& ioBuilder) -> void {
				ioBuilder.read(iColor);
				ioBuilder.read(iDepth);
				ioBuilder.read(shares);
				ioBuilder.write(target);
			},
			[this, shares](const Graph::PassContext& iContext) -> void {
				if (!mp_data)
					return;
				const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};
				const std::array textures{iContext.getTexture(mp_data->color), iContext.getTexture(mp_data->depth),
										  iContext.getTexture(shares)};
				mp_data->ubo.frame.w() = 1.f;
				mp_data->uniforms->setData(&mp_data->ubo, static_cast<uint32_t>(sizeof(FlareUbo)), 0);
				m_renderer.getDevice().bindTextures(textures);
				m_renderer.getDevice().drawData(mp_data->copyDraw, 6);
				mp_data->ubo.frame.w() = 0.f;
				mp_data->uniforms->setData(&mp_data->ubo, static_cast<uint32_t>(sizeof(FlareUbo)), 0);
				m_renderer.getDevice().bindTextures(textures);
				m_renderer.getDevice().drawDataInstanced(mp_data->flareDraw, 6, mp_data->instances);
			});
	return target;
}

}// namespace owl::renderer
