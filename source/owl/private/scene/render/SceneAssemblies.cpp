/**
 * @file SceneAssemblies.cpp
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "SceneRenderer.h"

#include "app/EngineContext.h"
#include "core/task/Scheduler.h"
#include "renderer/MeshCache.h"
#include "renderer/MeshMerge.h"
#include "renderer/Renderer.h"
#include "renderer/RendererMesh.h"
#include "renderer/gpu/RenderDevice.h"
#include "renderer/gpu/StorageBuffer.h"
#include "scene/component/components.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <ranges>
#include <span>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace owl::scene::render {

namespace {
auto sameLocal(const math::Transform& iA, const math::Transform& iB) -> bool {
	return iA.translation() == iB.translation() && iA.rotation() == iB.rotation() && iA.scale() == iB.scale();
}

// Hash of the resolved materials of a mesh renderer: a new material of a slot merges the assembly again.
auto materialsOf(const component::MeshRenderer& iMesh) -> size_t {
	size_t hash = iMesh.materials.size();
	for (const auto& slot: iMesh.materials) hash = hash * 31U + std::hash<const void*>{}(slot.resolved.get());
	return hash;
}

// Writes the range of the values by part that differs from what a buffer holds, made when their count changed.
template<typename Value>
auto uploadChanged(const renderer::gpu::RenderDevice& iDevice, const std::vector<Value>& iValues,
				   std::vector<Value>& ioUploaded, shared<renderer::gpu::StorageBuffer>& ioBuffer,
				   const uint32_t iBinding) -> bool {
	constexpr auto stride = static_cast<uint32_t>(sizeof(Value));
	size_t first = 0;
	size_t end = iValues.size();
	if (!ioBuffer || ioUploaded.size() != iValues.size()) {
		ioBuffer = renderer::gpu::StorageBuffer::createPersistent(
				iDevice, static_cast<uint32_t>(iValues.size()) * stride, iBinding, "Renderer3D");
		ioUploaded.resize(iValues.size());
	} else {
		while (first < end && iValues[first] == ioUploaded[first]) ++first;
		while (end > first && iValues[end - 1] == ioUploaded[end - 1]) --end;
	}
	if (!ioBuffer || first == end)
		return false;
	const auto changed = std::span{iValues}.subspan(first, end - first);
	ioBuffer->setData(changed.data(), static_cast<uint32_t>(changed.size()) * stride,
					  static_cast<uint32_t>(first) * stride);
	std::ranges::copy(changed, ioUploaded.begin() + static_cast<std::ptrdiff_t>(first));
	return true;
}
}// namespace

auto SceneRenderer::lookOfMember(const entt::entity iHandle, const bool iEditorMode) const -> MergedAssembly::Member {
	const auto& registry = m_scene.m_registry;
	MergedAssembly::Member member;
	member.handle = iHandle;
	const auto& hierarchy = registry.get<component::Hierarchy>(iHandle);
	member.parent = hierarchy.parentId;
	member.children = hierarchy.childrenIds.size();
	member.local = registry.get<component::Transform>(iHandle).transform;
	member.visible = m_scene.isEffectivelyVisible(Entity{iHandle, &m_scene}, iEditorMode);
	if (const auto* body = registry.try_get<component::PhysicBody>(iHandle); body != nullptr)
		member.ownBody = !body->body.part;
	member.animated = registry.all_of<component::Animator>(iHandle);
	if (const auto* mesh = registry.try_get<component::MeshRenderer>(iHandle); mesh != nullptr) {
		member.mesh = mesh->mesh.get();
		member.materials = materialsOf(*mesh);
		member.color = mesh->color;
	}
	return member;
}

auto SceneRenderer::isMergedMemberCurrent(MergedAssembly::Member& ioMember, const bool iRoot,
										  const bool iEditorMode) const -> std::optional<bool> {
	if (!m_scene.m_registry.valid(ioMember.handle))
		return std::nullopt;
	const auto look = lookOfMember(ioMember.handle, iEditorMode);
	if (look.parent != ioMember.parent || look.children != ioMember.children || look.visible != ioMember.visible ||
		look.ownBody != ioMember.ownBody || look.animated != ioMember.animated || look.mesh != ioMember.mesh ||
		look.materials != ioMember.materials || look.color != ioMember.color)
		return std::nullopt;
	if (iRoot || ioMember.moving || sameLocal(look.local, ioMember.local))
		return true;
	// A part that moved relative to the root (a joint, a servo, a script) is drawn on its own from now on.
	ioMember.moving = true;
	return false;
}

void SceneRenderer::collectMembers(const entt::entity iRoot, MergedAssembly& ioState, const bool iEditorMode) {
	std::unordered_map<entt::entity, bool> moving;
	for (const auto& member: ioState.members)
		if (member.moving)
			moving.emplace(member.handle, true);
	ioState.members.clear();
	std::vector<std::pair<entt::entity, bool>> stack{{iRoot, false}};
	while (!stack.empty()) {
		const auto [handle, excludedAbove] = stack.back();
		stack.pop_back();
		auto member = lookOfMember(handle, iEditorMode);
		member.moving = handle != iRoot && moving.contains(handle);
		const bool excluded =
				excludedAbove || member.moving || (handle != iRoot && (member.ownBody || member.animated));
		member.merged = !excluded && member.visible && member.mesh != nullptr && !member.mesh->isSkinned() &&
						!member.mesh->getFile().generic_string().starts_with("runtime://");
		if (member.merged) {
			const auto& mesh = m_scene.m_registry.get<component::MeshRenderer>(handle);
			member.merged =
					!mesh.materials.empty() && std::ranges::all_of(mesh.materials, [](const auto& iSlot) -> bool {
						return iSlot.resolved && !iSlot.resolved->isBlended();
					});
		}
		ioState.members.push_back(member);
		for (const auto& child: m_scene.m_registry.get<component::Hierarchy>(handle).childrenIds)
			if (const Entity entity = m_scene.findEntityByUUID(child); entity)
				stack.emplace_back(static_cast<entt::entity>(entity), excluded);
	}
}

void SceneRenderer::requestMerge(const entt::entity iRoot, MergedAssembly& ioState) {
	ioState.ready = false;
	++ioState.generation;
	ioState.batches.clear();
	ioState.parts.clear();
	std::vector<renderer::MeshMergePiece> pieces;
	std::vector<shared<renderer::MeshResource>> meshes;
	std::vector<float> areas;
	const auto batchOf = [&ioState](const shared<const renderer::Material>& iMaterial,
									const math::vec4& iTint) -> uint32_t {
		for (size_t index = 0; index < ioState.batches.size(); ++index)
			if (ioState.batches[index].material == iMaterial && ioState.batches[index].tint == iTint)
				return static_cast<uint32_t>(index);
		ioState.batches.push_back({.material = iMaterial, .tint = iTint});
		return static_cast<uint32_t>(ioState.batches.size() - 1);
	};
	for (const auto& member: ioState.members) {
		if (!member.merged)
			continue;
		// The frame of the part in the root's: its local transforms up to the root.
		math::mat4 transform = math::identity<float, 4>();
		for (entt::entity at = member.handle; at != iRoot && at != entt::null;) {
			transform = m_scene.m_registry.get<component::Transform>(at).transform() * transform;
			const Entity parent = m_scene.findEntityByUUID(m_scene.m_registry.get<component::Hierarchy>(at).parentId);
			at = parent ? static_cast<entt::entity>(parent) : entt::null;
		}
		const auto& meshRenderer = m_scene.m_registry.get<component::MeshRenderer>(member.handle);
		const auto& submeshes = meshRenderer.mesh->getSubmeshes();
		meshes.push_back(meshRenderer.mesh);
		const auto part = static_cast<uint32_t>(ioState.parts.size());
		ioState.parts.push_back(member.handle);
		const auto& geometry = meshRenderer.mesh->getGeometry();
		areas.push_back(boundingArea(geometry.boundsMin, geometry.boundsMax, transform));
		for (size_t index = 0; index < std::min(submeshes.size(), meshRenderer.materials.size()); ++index)
			pieces.push_back({.geometry = &geometry,
							  .firstIndex = submeshes[index].firstIndex,
							  .indexCount = submeshes[index].indexCount,
							  .transform = transform,
							  .entityId = static_cast<int32_t>(member.handle),
							  .batch = batchOf(meshRenderer.materials[index].resolved, meshRenderer.color),
							  .part = part});
	}
	ioState.cardLook.setAreas(std::move(areas));
	const auto batchCount = static_cast<uint32_t>(ioState.batches.size());
	// Hash of what the merge draws: identical assemblies share it, and their impostor atlas.
	size_t design = pieces.size() + 1;
	const auto mix = [&design](const size_t iValue) -> void {
		design ^= iValue + 0x9e3779b97f4a7c15ULL + (design << 6U) + (design >> 2U);
	};
	for (const auto& piece: pieces) {
		mix(std::hash<const void*>{}(piece.geometry));
		mix(piece.firstIndex);
		mix(piece.batch);
		for (size_t row = 0; row < 3; ++row)
			for (size_t column = 0; column < 4; ++column) mix(std::hash<float>{}(piece.transform(row, column)));
	}
	for (const auto& batch: ioState.batches) {
		mix(std::hash<const void*>{}(batch.material.get()));
		for (size_t channel = 0; channel < 4; ++channel) mix(std::hash<float>{}(batch.tint[channel]));
	}
	ioState.design = design;
	// The meshes are kept alive with the task: it reads their geometry.
	auto build = [work = std::move(pieces), held = std::move(meshes), batchCount, inbox = ioState.inbox,
				  generation = ioState.generation]() -> void {
		auto merged = renderer::mergeMeshes(work, batchCount);
		const std::lock_guard<std::mutex> lock{inbox->mutex};
		inbox->generation = generation;
		inbox->done = std::move(merged);
	};
	if (auto* scheduler = m_scene.mp_taskScheduler; scheduler != nullptr)
		scheduler->pushTask(core::task::Task{std::move(build)});
	else
		build();
}

void SceneRenderer::takeMerge(const entt::entity iRoot, MergedAssembly& ioState) {
	std::optional<renderer::MergedMesh> done;
	{
		const std::lock_guard<std::mutex> lock{ioState.inbox->mutex};
		if (!ioState.inbox->done || ioState.inbox->generation != ioState.generation)
			return;
		done.swap(ioState.inbox->done);
	}
	if (!ioState.mesh)
		ioState.mesh = mkShared<renderer::MeshResource>(
				rendering(), renderer::MeshCache::runtimePath("merged_assembly"), data::geometry::LoadedMesh{});
	ioState.mesh->setGeometry(std::move(done->geometry), done->batchIndexCounts);
	// The GPU meshes are made here: an upload would split a render pass.
	for (size_t index = 0; index < ioState.mesh->getSubmeshes().size(); ++index)
		std::ignore = ioState.mesh->getSubmeshMesh(index, false);
	ioState.ready = true;
	ioState.looks.clear();
	for (size_t index = 0; index < ioState.parts.size(); ++index) {
		const auto slot = static_cast<size_t>(entt::to_entity(ioState.parts[index]));
		if (slot >= m_partPlaces.size())
			m_partPlaces.resize(slot + 1);
		m_partPlaces[slot] = {.root = iRoot, .index = static_cast<uint32_t>(index)};
	}
}

auto SceneRenderer::getPartLook(const entt::entity iHandle) const -> uint32_t {
	const auto& registry = m_scene.m_registry;
	const auto* look = registry.try_get<component::PartLook>(iHandle);
	if (look == nullptr)
		return 0;
	float glow = look->glow;
	if (look->heatGlow)
		if (const auto* thermal = registry.try_get<component::ThermalPart>(iHandle); thermal != nullptr)
			glow = std::max(glow, look->glowAt(thermal->temperature));
	return renderer::packPartLook({glow, look->soot, look->frost});
}

void SceneRenderer::updatePartLooks() {
	for (auto& state: m_mergedAssemblies | std::views::values) {
		state.looksShown = false;
		std::ranges::fill(state.looks, 0U);
	}
	// The parts of an assembly mostly follow each other: its merge is looked up once.
	auto current = m_mergedAssemblies.end();
	for (const auto handle: m_scene.m_registry.view<const component::PartLook>()) {
		const auto slot = static_cast<size_t>(entt::to_entity(handle));
		const uint32_t look = getPartLook(handle);
		if (look == 0 || slot >= m_partPlaces.size())
			continue;
		const auto& place = m_partPlaces[slot];
		if (current == m_mergedAssemblies.end() || current->first != place.root)
			current = m_mergedAssemblies.find(place.root);
		if (current == m_mergedAssemblies.end())
			continue;
		auto& state = current->second;
		if (!state.ready || place.index >= state.parts.size() || state.parts[place.index] != handle)
			continue;
		if (state.looks.empty())
			state.looks.resize(state.parts.size(), 0U);
		state.looks[place.index] = look;
		state.looksShown = true;
	}
	uint32_t uploads = 0;
	for (auto& state: m_mergedAssemblies | std::views::values)
		if (state.looksShown && uploadPartLooks(state))
			++uploads;
	m_scene.m_cullingStats.partLookUploads = uploads;
}

auto SceneRenderer::uploadPartLooks(MergedAssembly& ioState) -> bool {
	return uploadChanged(rendering().getDevice(), ioState.looks, ioState.uploadedLooks, ioState.lookBuffer,
						 renderer::Renderer3D::g_partLookBinding);
}

auto SceneRenderer::uploadPartBends(MergedAssembly& ioState) -> bool {
	return uploadChanged(rendering().getDevice(), ioState.bends, ioState.uploadedBends, ioState.bendBuffer,
						 renderer::Renderer3D::g_partBendBinding);
}

void SceneRenderer::prepareMergedAssemblies() {
	OWL_PROFILE_FUNCTION()

	auto& registry = m_scene.m_registry;
	std::erase_if(m_mergedAssemblies, [&registry](const auto& iEntry) -> bool {
		const auto* drawing =
				registry.valid(iEntry.first) ? registry.try_get<component::AssemblyDrawing>(iEntry.first) : nullptr;
		return drawing == nullptr || !drawing->merge;
	});
	std::ranges::fill(m_mergedParts, uint8_t{0});
	const bool editorMode = m_scene.status == Scene::Status::Editing;
	for (const auto [handle, drawing]: registry.view<component::AssemblyDrawing>().each()) {
		if (!drawing.merge)
			continue;
		auto& state = m_mergedAssemblies[handle];
		takeMerge(handle, state);
		bool current = !state.members.empty();
		for (size_t index = 0; current && index < state.members.size(); ++index) {
			const auto result = isMergedMemberCurrent(state.members[index], index == 0, editorMode);
			current = result.value_or(false);
			if (!result)
				break;
		}
		if (!current) {
			collectMembers(handle, state, editorMode);
			requestMerge(handle, state);
			takeMerge(handle, state);
		}
		if (!state.ready)
			continue;
		if (drawing.impostor)
			updateImpostorSource(handle, state);
		for (const auto& member: state.members) {
			if (!member.merged)
				continue;
			const auto slot = static_cast<size_t>(entt::to_entity(member.handle));
			if (slot >= m_mergedParts.size())
				m_mergedParts.resize(slot + 1, 0);
			m_mergedParts[slot] = 1;
		}
	}
	updatePartLooks();
	updateBends();
}

auto SceneRenderer::isMergedPart(const entt::entity iHandle) const -> bool {
	const auto slot = static_cast<size_t>(entt::to_entity(iHandle));
	return slot < m_mergedParts.size() && m_mergedParts[slot] != 0;
}

void SceneRenderer::renderMergedAssemblies() {
	uint32_t draws = 0;
	uint32_t parts = 0;
	for (const auto& [handle, state]: m_mergedAssemblies) {
		// The air meets the whole craft, also when it is drawn as an impostor.
		if (!state.ready || !state.mesh || (state.impostor && !m_flowPass))
			continue;
		const Entity root{handle, &m_scene};
		if (!layerAccepts(root) || isLeftOutOfShadowPass(state) ||
			(m_meshFilterRoot != entt::null && !m_scene.isInSubtree(handle, m_meshFilterRoot)))
			continue;
		const math::mat4 model = drawnWorld(root)();
		const auto count = std::min(state.mesh->getSubmeshes().size(), state.batches.size());
		if (recordMotion(handle, model, false)) {
			for (const auto& member: state.members)
				if (member.merged)
					m_motions.share(static_cast<int32_t>(member.handle));
		}
		for (size_t index = 0; index < count; ++index)
			rendering().getMesh().drawSubmesh(*state.mesh, index, 0, model,
											  {.tint = state.batches[index].tint,
											   .entityId = static_cast<int32_t>(handle),
											   .material = state.batches[index].material.get(),
											   .vertexEntityIds = true,
											   .partLooks = state.looksShown ? state.lookBuffer.get() : nullptr,
											   .partBends = state.bendReach > 0.f ? state.bendBuffer.get() : nullptr,
											   .bendReach = state.bendReach});
		draws += static_cast<uint32_t>(count);
		parts += static_cast<uint32_t>(
				std::ranges::count_if(state.members, [](const auto& iMember) -> bool { return iMember.merged; }));
	}
	if (!rendering().get3D().isShadowPass()) {
		m_scene.m_cullingStats.mergedDraws = draws;
		m_scene.m_cullingStats.mergedParts = parts;
	}
}

}// namespace owl::scene::render
