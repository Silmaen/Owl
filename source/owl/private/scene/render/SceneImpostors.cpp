/**
 * @file SceneImpostors.cpp
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "SceneRenderer.h"

#include "renderer/Camera.h"
#include "renderer/MeshCache.h"
#include "renderer/QualitySettings.h"
#include "renderer/Renderer.h"
#include "renderer/RendererMesh.h"
#include "renderer/gpu/Framebuffer.h"
#include "renderer/utils/ImpostorAtlas.h"
#include "scene/component/components.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

namespace owl::scene::render {

namespace {
using renderer::utils::ImpostorAtlas;

// Side of a cell, in texels: an assembly is judged on its screen size, the scattered objects are small and many.
constexpr uint32_t g_assemblyCellSize = 128;
constexpr uint32_t g_scatterCellSize = 64;
// What grows or lies on a ground is lit mostly from above.
constexpr float g_scatterLean = 1.5f;
// Atlases captured in one frame at most.
constexpr uint32_t g_captureBudget = 2;
// Frames an atlas no assembly uses is kept.
constexpr uint64_t g_atlasKeepFrames = 120;

auto largestScale(const math::mat4& iModel) -> float {
	float scale = 0.f;
	for (size_t column = 0; column < 3; ++column)
		scale = std::max(scale, math::vec3{iModel(0, column), iModel(1, column), iModel(2, column)}.norm());
	return scale;
}
}// namespace

auto SceneRenderer::impostorKey(const entt::entity iRoot, const MergedAssembly& iState) const -> size_t {
	const auto* tag = m_scene.m_registry.try_get<component::RendererTag>(iRoot);
	return tag == nullptr ? iState.design : iState.design ^ (std::hash<std::string>{}(tag->rendererName) << 1U);
}

void SceneRenderer::updateImpostorSource(const entt::entity iRoot, const MergedAssembly& iState) {
	if (!iState.ready || !iState.mesh || iState.batches.empty())
		return;
	auto& impostors = m_impostorAtlases[impostorKey(iRoot, iState)];
	if (impostors.atlas)
		return;
	std::vector<ImpostorAtlas::Part> parts;
	parts.reserve(iState.batches.size());
	for (const auto& batch: iState.batches) parts.push_back({.material = batch.material, .tint = batch.tint});
	impostors.atlas = mkUniq<ImpostorAtlas>(iState.mesh, std::move(parts), g_assemblyCellSize, true);
}

void SceneRenderer::updateScatterImpostor(PlanetScatterState::Rule& ioRule) {
	if (!ioRule.mesh || ioRule.rule.impostorDistance <= 0.f || !ImpostorAtlas::canCapture(*ioRule.mesh)) {
		ioRule.impostor.reset();
		return;
	}
	if (ioRule.impostor && ioRule.impostor->getSource() == ioRule.mesh)
		return;
	// An atlas keeps its mesh alive, so the address of a live entry names that mesh alone.
	auto& kept = m_scatterImpostors[ioRule.mesh.get()];
	if (!kept)
		kept = mkShared<ImpostorAtlas>(ioRule.mesh, ImpostorAtlas::getFileParts(*ioRule.mesh), g_scatterCellSize, false,
									   g_scatterLean);
	ioRule.impostor = kept;
}

auto SceneRenderer::getScatterShadowReach(const PlanetScatterState::Rule& iRule) -> float {
	float reach = iRule.rule.distance;
	if (iRule.rule.shadowDistance > 0.f)
		reach = std::min(reach, iRule.rule.shadowDistance);
	if (iRule.impostor)
		reach = std::min(reach, iRule.rule.impostorDistance);
	return reach;
}

void SceneRenderer::chooseImpostors(const renderer::Camera& iCamera) {
	++m_impostorFrame;
	for (auto& group: m_impostorAtlases | std::views::values) group.cards.clear();
	const auto& quality = rendering().getQuality();
	const float threshold = quality.clamped().impostorScreenSize;
	const math::mat4 viewProjection = iCamera.getViewProjection();
	const math::mat4 eyeMatrix = inverse(iCamera.getView());
	const math::vec4 eye{eyeMatrix(0, 3), eyeMatrix(1, 3), eyeMatrix(2, 3), 1.f};
	const float rowScale = math::vec3{viewProjection(1, 0), viewProjection(1, 1), viewProjection(1, 2)}.norm();
	uint32_t impostors = 0;
	for (auto& [handle, state]: m_mergedAssemblies) {
		state.impostor = false;
		const auto* drawing = m_scene.m_registry.try_get<component::AssemblyDrawing>(handle);
		if (drawing == nullptr || !drawing->impostor || !state.ready || threshold <= 0.f)
			continue;
		const auto found = m_impostorAtlases.find(impostorKey(handle, state));
		if (found == m_impostorAtlases.end())
			continue;
		auto& group = found->second;
		group.lastUsed = m_impostorFrame;
		if (!group.atlas || !group.atlas->isCaptured())
			continue;
		const auto& atlas = *group.atlas;
		const math::mat4 model = drawnWorld(Entity{handle, &m_scene})();
		const auto& middle = atlas.getCentre();
		const math::vec4 centre = model * math::vec4{middle.x(), middle.y(), middle.z(), 1.f};
		const math::vec4 clip = viewProjection * centre;
		const float screenSize = atlas.getRadius() * largestScale(model) * rowScale / std::max(clip.w(), 1e-4f);
		if (clip.w() <= 0.f || quality.biasedScreenSize(screenSize) >= threshold)
			continue;
		state.impostor = true;
		group.root = handle;
		++impostors;
		const math::vec4 local = inverse(model) * eye;
		const auto cell = ImpostorAtlas::getCell(math::vec3{local.x(), local.y(), local.z()} - middle);
		if (state.looksShown)
			state.cardLook.update(state.looks);
		group.cards.push_back({.model = atlas.getCardModel(model, cell),
							   .tile = ImpostorAtlas::getTile(cell),
							   .entityId = static_cast<int32_t>(handle),
							   .look = state.looksShown ? state.cardLook.getLook() : 0U});
		for (const auto& member: state.members) {
			const auto slot = static_cast<size_t>(entt::to_entity(member.handle));
			if (slot >= m_mergedParts.size())
				m_mergedParts.resize(slot + 1, 0);
			m_mergedParts[slot] = 1;
		}
	}
	m_scene.m_cullingStats.impostors = impostors;
	std::erase_if(m_impostorAtlases, [this](const auto& iEntry) -> bool {
		return iEntry.second.lastUsed + g_atlasKeepFrames < m_impostorFrame;
	});
}

void SceneRenderer::captureImpostors(const bool iWarmUp) {
	OWL_PROFILE_FUNCTION()

	uint32_t budget = g_captureBudget;
	auto* const previous = renderer::gpu::Framebuffer::getBound();
	const auto capture = [this, iWarmUp, &budget](ImpostorAtlas& ioAtlas) -> void {
		if (ioAtlas.isCaptured() || budget == 0)
			return;
		--budget;
		ioAtlas.capture(rendering(), iWarmUp);
	};
	for (const auto& impostors: m_impostorAtlases | std::views::values)
		if (impostors.atlas)
			capture(*impostors.atlas);
	for (const auto& kept: m_scatterImpostors | std::views::values) capture(*kept);
	if (budget < g_captureBudget && previous != nullptr)
		previous->bind();
}

void SceneRenderer::renderImpostors() {
	uint32_t draws = 0;
	for (const auto& impostors: m_impostorAtlases | std::views::values) {
		if (impostors.cards.empty() || !layerAccepts(Entity{impostors.root, &m_scene}))
			continue;
		const auto& atlas = *impostors.atlas;
		// The mesh renderer draws the instances of one mesh and material together.
		for (const auto& card: impostors.cards) {
			const auto handle = static_cast<entt::entity>(card.entityId);
			if (recordsMotions())
				recordMotion(handle, drawnWorld(Entity{handle, &m_scene})(), false);
			rendering().getMesh().drawSubmesh(*atlas.getCardMesh(), 0, 0, card.model,
											  {.entityId = card.entityId,
											   .material = atlas.getMaterial().get(),
											   .atlasTile = card.tile,
											   .partLook = card.look});
		}
		++draws;
	}
	m_scene.m_cullingStats.impostorDraws = draws;
}

}// namespace owl::scene::render
