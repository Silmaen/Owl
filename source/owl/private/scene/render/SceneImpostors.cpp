/**
 * @file SceneImpostors.cpp
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "SceneRenderer.h"

#include "math/matrixCreation.h"
#include "math/trigonometry.h"
#include "renderer/Material.h"
#include "renderer/MeshCache.h"
#include "renderer/MeshMerge.h"
#include "renderer/QualitySettings.h"
#include "renderer/Renderer.h"
#include "renderer/RendererMesh.h"
#include "renderer/gpu/Framebuffer.h"
#include "renderer/gpu/RenderDevice.h"
#include "scene/component/components.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <numbers>
#include <ranges>
#include <string>
#include <tuple>
#include <utility>

namespace owl::scene::render {

namespace {
// Directions an impostor is captured from: eight around the root's Y axis on three rows of elevation.
constexpr uint32_t g_columns = 8;
constexpr uint32_t g_rows = 3;
constexpr uint32_t g_cellSize = 128;
constexpr std::array g_elevations{-0.7f, 0.f, 0.7f};
// Atlases captured in one frame at most.
constexpr uint32_t g_captureBudget = 2;
// Frames an atlas no assembly uses is kept.
constexpr uint64_t g_atlasKeepFrames = 120;
constexpr float g_cardRoughness = 0.8f;
// How far the normals of a card lean outward at its corners: it is shaded as a rounded volume, not a flat sheet.
constexpr float g_cardBulge = 0.7f;

// The capture frame of a cell, in the root's frame: right, up, and the direction to the eye.
auto cellFrame(const uint32_t iRow, const uint32_t iColumn) -> std::array<math::vec3, 3> {
	const float azimuth = 2.f * std::numbers::pi_v<float> * static_cast<float>(iColumn) / static_cast<float>(g_columns);
	const float elevation = g_elevations[iRow];
	const math::vec3 back{std::sin(azimuth) * std::cos(elevation), std::sin(elevation),
						  std::cos(azimuth) * std::cos(elevation)};
	const math::vec3 right = (math::vec3{0.f, 1.f, 0.f} ^ back).normalized();
	return {right, back ^ right, back};
}

// The cell whose direction is nearest to a direction of the root's frame.
auto nearestCell(const math::vec3& iDirection) -> std::pair<uint32_t, uint32_t> {
	const float step = 2.f * std::numbers::pi_v<float> / static_cast<float>(g_columns);
	const float azimuth = std::atan2(iDirection.x(), iDirection.z());
	const auto column =
			static_cast<uint32_t>((static_cast<int>(std::lround(azimuth / step)) + static_cast<int>(g_columns)) %
								  static_cast<int>(g_columns));
	const float elevation = std::asin(std::clamp(iDirection.y(), -1.f, 1.f));
	uint32_t row = 0;
	for (uint32_t index = 1; index < g_rows; ++index)
		if (std::abs(g_elevations[index] - elevation) < std::abs(g_elevations[row] - elevation))
			row = index;
	return {row, column};
}

// Puts the clip space of a capture into the rectangle of its cell.
auto cellViewport(const uint32_t iRow, const uint32_t iColumn) -> math::mat4 {
	math::mat4 remap = math::identity<float, 4>();
	remap(0, 0) = 1.f / static_cast<float>(g_columns);
	remap(1, 1) = 1.f / static_cast<float>(g_rows);
	remap(0, 3) = (2.f * static_cast<float>(iColumn) + 1.f) / static_cast<float>(g_columns) - 1.f;
	remap(1, 3) = (2.f * static_cast<float>(iRow) + 1.f) / static_cast<float>(g_rows) - 1.f;
	return remap;
}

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
	auto& atlas = m_impostorAtlases[impostorKey(iRoot, iState)];
	if (atlas.source)
		return;
	const auto& geometry = iState.mesh->getGeometry();
	atlas.source = iState.mesh;
	atlas.batches = iState.batches;
	// Captured without light: the lights of the scene shade the cards.
	renderer::MaterialOverrides unlit;
	unlit.values.shadingModel = renderer::ShadingModel::Unlit;
	unlit.set(renderer::MaterialField::ShadingModel);
	unlit.set(renderer::MaterialField::Emissive);
	for (auto& batch: atlas.batches)
		if (batch.material)
			batch.material = mkShared<const renderer::Material>(batch.material->withOverrides(unlit));
	atlas.centre = (geometry.boundsMin + geometry.boundsMax) * 0.5f;
	atlas.radius = std::max((geometry.boundsMax - geometry.boundsMin).norm() * 0.5f, 1e-3f);
	atlas.captured = false;
}

void SceneRenderer::chooseImpostors(const renderer::Camera& iCamera) {
	++m_impostorFrame;
	for (auto& atlas: m_impostorAtlases | std::views::values) atlas.cards.clear();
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
		auto& atlas = found->second;
		atlas.lastUsed = m_impostorFrame;
		if (!atlas.captured)
			continue;
		const math::mat4 model = drawnWorld(Entity{handle, &m_scene})();
		const math::vec4 centre = model * math::vec4{atlas.centre.x(), atlas.centre.y(), atlas.centre.z(), 1.f};
		const math::vec4 clip = viewProjection * centre;
		const float screenSize = atlas.radius * largestScale(model) * rowScale / std::max(clip.w(), 1e-4f);
		if (clip.w() <= 0.f || quality.biasedScreenSize(screenSize) >= threshold)
			continue;
		state.impostor = true;
		atlas.root = handle;
		++impostors;
		const math::vec4 local = inverse(model) * eye;
		const math::vec3 toEye = math::vec3{local.x(), local.y(), local.z()} - atlas.centre;
		const auto [row, column] = nearestCell(toEye.normSq() > 0.f ? toEye.normalized() : math::vec3{0.f, 0.f, 1.f});
		atlas.cards.push_back({.model = model, .row = row, .column = column, .entityId = static_cast<int32_t>(handle)});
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
	for (auto& atlas: m_impostorAtlases | std::views::values) {
		if (atlas.cards.empty())
			continue;
		renderer::MeshGeometry geometry;
		geometry.vertices.reserve(atlas.cards.size() * 4);
		geometry.indices.reserve(atlas.cards.size() * 6);
		constexpr float big = std::numeric_limits<float>::max();
		geometry.boundsMin = math::vec3{big, big, big};
		geometry.boundsMax = math::vec3{-big, -big, -big};
		for (const auto& card: atlas.cards) {
			const auto [right, up, back] = cellFrame(card.row, card.column);
			const auto first = static_cast<uint32_t>(geometry.vertices.size());
			for (const auto& [s, t]:
				 {std::pair{-1.f, -1.f}, std::pair{1.f, -1.f}, std::pair{1.f, 1.f}, std::pair{-1.f, 1.f}}) {
				const math::vec3 corner = atlas.centre + right * (s * atlas.radius) + up * (t * atlas.radius);
				const math::vec4 placed = card.model * math::vec4{corner.x(), corner.y(), corner.z(), 1.f};
				renderer::Mesh3DVertex vertex;
				vertex.position = {placed.x(), placed.y(), placed.z()};
				const math::vec3 bulged = back + (right * s + up * t) * g_cardBulge;
				const math::vec4 normal = card.model * math::vec4{bulged.x(), bulged.y(), bulged.z(), 0.f};
				vertex.normal = math::vec3{normal.x(), normal.y(), normal.z()}.normalized();
				// Rows the right way up on either backend: the bottom of the image at the upper data of the atlas.
				const float v = (static_cast<float>(card.row) + (t + 1.f) * 0.5f) / static_cast<float>(g_rows);
				vertex.uv = {(static_cast<float>(card.column) + (s + 1.f) * 0.5f) / static_cast<float>(g_columns),
							 atlas.uvHigh.y() + v * (atlas.uvLow.y() - atlas.uvHigh.y())};
				vertex.textureIndex = 1;
				vertex.tileRect = renderer::packVertexEntityId(card.entityId);
				for (size_t axis = 0; axis < 3; ++axis) {
					geometry.boundsMin[axis] = std::min(geometry.boundsMin[axis], vertex.position[axis]);
					geometry.boundsMax[axis] = std::max(geometry.boundsMax[axis], vertex.position[axis]);
				}
				geometry.vertices.push_back(vertex);
			}
			for (const uint32_t corner: {0U, 1U, 2U, 0U, 2U, 3U}) geometry.indices.push_back(first + corner);
		}
		if (!atlas.cardMesh)
			atlas.cardMesh = mkShared<renderer::MeshResource>(
					rendering(), renderer::MeshCache::runtimePath("assembly_impostors"), data::geometry::LoadedMesh{});
		atlas.cardMesh->setGeometry(std::move(geometry));
		std::ignore = atlas.cardMesh->getSubmeshMesh(0, false);
	}
}

void SceneRenderer::captureImpostors() {
	OWL_PROFILE_FUNCTION()

	uint32_t budget = g_captureBudget;
	auto* const previous = renderer::gpu::Framebuffer::getBound();
	bool drawn = false;
	for (auto& atlas: m_impostorAtlases | std::views::values) {
		if (atlas.captured || !atlas.source || budget == 0)
			continue;
		--budget;
		if (!atlas.framebuffer) {
			using Attachment = renderer::gpu::AttachmentSpecification;
			atlas.framebuffer = renderer::gpu::Framebuffer::create(
					rendering().getDevice(),
					{.size = {g_columns * g_cellSize, g_rows * g_cellSize},
					 .attachments = {{.format = Attachment::Format::Surface, .tiling = Attachment::Tiling::Optimal},
									 {.format = Attachment::Format::RedInteger, .tiling = Attachment::Tiling::Optimal},
									 {.format = Attachment::Format::Depth32F, .tiling = Attachment::Tiling::Optimal}},
					 .samples = 1,
					 .swapChainTarget = false,
					 .debugName = "assembly_impostor"});
			renderer::MaterialParameters parameters;
			parameters.roughness = g_cardRoughness;
			parameters.alphaMode = renderer::AlphaMode::Mask;
			parameters.doubleSided = true;
			atlas.uvLow = atlas.framebuffer->getLowerData();
			atlas.uvHigh = atlas.framebuffer->getUpperData();
			atlas.material = mkShared<const renderer::Material>(renderer::Material{parameters}.withTexture(
					renderer::MaterialMap::BaseColor, atlas.framebuffer->getAttachmentTexture(0)));
		}
		atlas.framebuffer->bind();
		rendering().getDevice().setClearColor({0.f, 0.f, 0.f, 0.f});
		rendering().getDevice().clear();
		atlas.framebuffer->clearAttachment(1, -1);
		const float radius = atlas.radius;
		const math::mat4 projection = math::orthoReversedZ(-radius, radius, -radius, radius, 0.f, 4.f * radius);
		for (uint32_t row = 0; row < g_rows; ++row) {
			for (uint32_t column = 0; column < g_columns; ++column) {
				const auto [right, up, back] = cellFrame(row, column);
				const math::vec3 eye = atlas.centre + back * (2.f * radius);
				math::mat4 cameraToRoot = math::identity<float, 4>();
				for (size_t axis = 0; axis < 3; ++axis) {
					cameraToRoot(axis, 0) = right[axis];
					cameraToRoot(axis, 1) = up[axis];
					cameraToRoot(axis, 2) = back[axis];
					cameraToRoot(axis, 3) = eye[axis];
				}
				renderer::Camera camera{cellViewport(row, column) * projection};
				camera.setTransform(cameraToRoot);
				rendering().getMesh().beginScene(camera, {});
				const auto count = std::min(atlas.source->getSubmeshes().size(), atlas.batches.size());
				for (size_t index = 0; index < count; ++index)
					rendering().getMesh().drawSubmesh(*atlas.source, index, 0, math::identity<float, 4>(),
													  {.tint = atlas.batches[index].tint,
													   .material = atlas.batches[index].material.get(),
													   .vertexEntityIds = true});
				rendering().getMesh().endScene();
			}
		}
		atlas.framebuffer->unbind();
		atlas.captured = true;
		drawn = true;
	}
	if (drawn && previous != nullptr)
		previous->bind();
}

void SceneRenderer::renderImpostors() {
	uint32_t draws = 0;
	for (const auto& atlas: m_impostorAtlases | std::views::values) {
		if (atlas.cards.empty() || !atlas.cardMesh || !atlas.material || !layerAccepts(Entity{atlas.root, &m_scene}))
			continue;
		rendering().getMesh().drawSubmesh(*atlas.cardMesh, 0, 0, math::identity<float, 4>(),
										  {.material = atlas.material.get(), .vertexEntityIds = true});
		++draws;
	}
	m_scene.m_cullingStats.impostorDraws = draws;
}

}// namespace owl::scene::render
