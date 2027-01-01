/**
 * @file SceneBending.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "SceneRenderer.h"

#include "math/linAlgebra.h"
#include "physics/PhysicCommand.h"
#include "renderer/MeshCache.h"
#include "renderer/MeshMerge.h"
#include "scene/component/components.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <ranges>
#include <utility>
#include <vector>

namespace owl::scene::render {

namespace {

// What is under a part that has a body of its own goes with that body, not with the assembly.
auto hasOwnBody(const entt::registry& iRegistry, const entt::entity iHandle) -> bool {
	const auto* body = iRegistry.try_get<component::PhysicBody>(iHandle);
	return body != nullptr && !body->body.part;
}

auto meshOf(const entt::registry& iRegistry, const entt::entity iHandle) -> const renderer::MeshResource* {
	const auto* mesh = iRegistry.try_get<component::MeshRenderer>(iHandle);
	return mesh != nullptr ? mesh->mesh.get() : nullptr;
}

auto columnOf(const math::mat4& iMatrix, const size_t iColumn) -> math::vec3 {
	return {iMatrix(0, iColumn), iMatrix(1, iColumn), iMatrix(2, iColumn)};
}

auto scaled(const math::vec3& iVector, const math::vec3& iScale) -> math::vec3 {
	return {iVector.x() * iScale.x(), iVector.y() * iScale.y(), iVector.z() * iScale.z()};
}

auto isBending(const component::AssemblyDrawing& iDrawing) -> bool {
	return iDrawing.flexibility > 0.f && iDrawing.maxBend > 0.f;
}
}// namespace

auto SceneRenderer::isBentSubtreeCurrent(BentAssembly& ioState, bool& oPlaced) const -> bool {
	const auto& registry = m_scene.m_registry;
	oPlaced = true;
	for (auto& node: ioState.nodes) {
		if (!registry.valid(node.handle))
			return false;
		const auto& hierarchy = registry.get<component::Hierarchy>(node.handle);
		const bool root = node.handle == ioState.nodes.front().handle;
		const auto* body = registry.try_get<component::PhysicBody>(node.handle);
		if (hierarchy.childrenIds.size() != node.children ||
			(!root && (hierarchy.parentId != node.parentId || (body != nullptr) != node.part ||
					   (body != nullptr && !body->body.part))))
			return false;
		const auto* mesh = meshOf(registry, node.handle);
		const auto& local = registry.get<component::Transform>(node.handle).transform;
		const bool still = root || (local.translation() == node.local.translation() &&
									local.rotation() == node.local.rotation() && local.scale() == node.local.scale());
		if (mesh == node.mesh && still)
			continue;
		oPlaced = false;
		node.mesh = mesh;
		node.local = local;
	}
	const auto isLeftOut = [&registry](const entt::entity iBody) -> bool {
		return registry.valid(iBody) && hasOwnBody(registry, iBody);
	};
	return !ioState.nodes.empty() && std::ranges::all_of(ioState.ownBodies, isLeftOut);
}

void SceneRenderer::collectBentNodes(const entt::entity iRoot, BentAssembly& ioState) const {
	const auto& registry = m_scene.m_registry;
	ioState.nodes.clear();
	ioState.links.clear();
	ioState.ownBodies.clear();
	uint32_t linkCount = 0;
	std::vector<std::pair<entt::entity, uint32_t>> stack{{iRoot, 0u}};
	while (!stack.empty()) {
		const auto [handle, parent] = stack.back();
		stack.pop_back();
		const bool root = handle == iRoot;
		if (!root && hasOwnBody(registry, handle)) {
			ioState.ownBodies.push_back(handle);
			continue;
		}
		const auto& hierarchy = registry.get<component::Hierarchy>(handle);
		const bool part = root || registry.all_of<component::PhysicBody>(handle);
		const auto index = static_cast<uint32_t>(ioState.nodes.size());
		const uint32_t link = part ? linkCount++ : ioState.nodes[parent].link;
		if (part)
			ioState.links.emplace(handle, link);
		ioState.nodes.push_back({.handle = handle,
								 .parentId = hierarchy.parentId,
								 .children = hierarchy.childrenIds.size(),
								 .parent = parent,
								 .link = link,
								 .part = part,
								 .mesh = meshOf(registry, handle),
								 .local = registry.get<component::Transform>(handle).transform});
		for (const auto& child: hierarchy.childrenIds)
			if (const Entity entity = m_scene.findEntityByUUID(child); entity)
				stack.emplace_back(static_cast<entt::entity>(entity), index);
	}
}

void SceneRenderer::placeBentNodes(BentAssembly& ioState) {
	m_flexLinks.assign(ioState.links.size(), {});
	for (size_t index = 0; index < ioState.nodes.size(); ++index) {
		auto& node = ioState.nodes[index];
		const auto& parent = ioState.nodes[node.parent];
		if (index > 0)
			node.toRoot = parent.toRoot * node.local();
		auto& link = m_flexLinks[node.link];
		if (node.part) {
			link.id = static_cast<uint64_t>(entt::to_integral(node.handle));
			link.parent = parent.link;
			link.place = scaled(columnOf(node.toRoot, 3), ioState.scale);
		}
		if (node.mesh == nullptr)
			continue;
		const auto& geometry = node.mesh->getGeometry();
		const math::vec3 extent = geometry.boundsMax - geometry.boundsMin;
		std::array<float, 3> sizes{};
		for (size_t axis = 0; axis < 3; ++axis)
			sizes[axis] = std::abs(extent[axis]) * scaled(columnOf(node.toRoot, axis), ioState.scale).norm();
		const math::vec3 middle = (geometry.boundsMin + geometry.boundsMax) * 0.5f;
		const math::vec4 centre = node.toRoot * math::vec4{middle.x(), middle.y(), middle.z(), 1.f};
		const math::vec3 away = scaled({centre.x(), centre.y(), centre.z()}, ioState.scale) - link.place;
		link.radius = std::max(link.radius, away.norm() + math::vec3{sizes[0], sizes[1], sizes[2]}.norm() * 0.5f);
		// The middle size is the thickness of a beam and the width of a disc.
		std::ranges::sort(sizes);
		link.size = std::max(link.size, sizes[1]);
	}
	ioState.flex.setLinks(m_flexLinks);
}

void SceneRenderer::bendAssembly(const entt::entity iRoot, const component::AssemblyDrawing& iDrawing,
								 BentAssembly& ioState) {
	const Entity root{iRoot, &m_scene};
	const math::mat4 world = m_scene.getWorldTransform(root)();
	std::array<math::vec3, 3> axes{};
	math::vec3 scale{1.f, 1.f, 1.f};
	for (size_t axis = 0; axis < 3; ++axis) {
		const math::vec3 column = columnOf(world, axis);
		scale[axis] = std::max(column.norm(), 1e-6f);
		axes[axis] = column / scale[axis];
	}
	bool placed = true;
	if (!isBentSubtreeCurrent(ioState, placed)) {
		collectBentNodes(iRoot, ioState);
		placed = false;
	}
	// The scale read back from the world transform wavers in its last bits as the root turns.
	if (!placed || (scale - ioState.scale).norm() > 1e-4f * ioState.scale.norm()) {
		ioState.scale = scale;
		placeBentNodes(ioState);
	}
	thread_local std::vector<physics::PhysicCommand::PartLoad> loads;
	if (physics::PhysicCommand::readLoads(root, loads)) {
		const auto toRootAxes = [&axes](const math::vec3& iVector) -> math::vec3 {
			return {axes[0] * iVector, axes[1] * iVector, axes[2] * iVector};
		};
		for (const auto& load: loads)
			if (const auto link = ioState.links.find(static_cast<entt::entity>(load.part)); link != ioState.links.end())
				ioState.flex.setLoad(link->second, toRootAxes(load.force), toRootAxes(load.torque));
	} else if (loads.empty()) {
		ioState.flex.clearLoads();
	}
	const double now = m_scene.m_materialSeconds;
	const double elapsed = ioState.seconds ? now - *ioState.seconds : 0.0;
	ioState.seconds = now;
	const bool moved = ioState.flex.step({.flexibility = iDrawing.flexibility, .maxBend = iDrawing.maxBend}, elapsed);
	// Every view of a frame sees the move, the ones after the first one being drawn at the same time.
	ioState.moved = moved || (elapsed <= 0.0 && ioState.moved);
	const auto bends = ioState.flex.getBends();
	ioState.bends.assign(bends.begin(), bends.end());
	for (auto& bend: ioState.bends)
		for (size_t axis = 0; axis < 3; ++axis) bend.offset[axis] /= ioState.scale[axis];
	if (ioState.flex.getReach() <= 0.f)
		return;
	for (size_t index = 0; index < ioState.nodes.size(); ++index) {
		const auto slot = static_cast<size_t>(entt::to_entity(ioState.nodes[index].handle));
		if (slot >= m_bentParts.size())
			m_bentParts.resize(slot + 1);
		m_bentParts[slot] = {.assembly = &ioState, .node = static_cast<uint32_t>(index)};
	}
}

void SceneRenderer::updateBends() {
	auto& registry = m_scene.m_registry;
	const bool playing = m_scene.status != Scene::Status::Editing;
	std::erase_if(m_bentAssemblies, [&registry, playing](const auto& iEntry) -> bool {
		const auto* drawing =
				registry.valid(iEntry.first) ? registry.try_get<component::AssemblyDrawing>(iEntry.first) : nullptr;
		return !playing || drawing == nullptr || !isBending(*drawing);
	});
	std::ranges::fill(m_bentParts, BentPart{});
	for (auto& state: m_mergedAssemblies | std::views::values) state.bendReach = 0.f;
	m_scene.m_cullingStats.partBendUploads = 0;
	if (!playing)
		return;
	for (const auto [handle, drawing]: registry.view<component::AssemblyDrawing>().each()) {
		if (!isBending(drawing))
			continue;
		auto& state = m_bentAssemblies[handle];
		bendAssembly(handle, drawing, state);
		const auto merged = m_mergedAssemblies.find(handle);
		if (state.flex.getReach() <= 0.f || merged == m_mergedAssemblies.end() || !merged->second.ready ||
			merged->second.parts.empty())
			continue;
		auto& merge = merged->second;
		merge.bends.assign(merge.parts.size(), {});
		for (size_t index = 0; index < merge.parts.size(); ++index)
			if (const auto* part = getBentPart(merge.parts[index]); part != nullptr)
				merge.bends[index] = part->assembly->bends[part->assembly->nodes[part->node].link];
		merge.bendReach = state.flex.getReach();
		if (uploadPartBends(merge))
			++m_scene.m_cullingStats.partBendUploads;
	}
}

auto SceneRenderer::getBentPart(const entt::entity iHandle) const -> const BentPart* {
	const auto slot = static_cast<size_t>(entt::to_entity(iHandle));
	return slot < m_bentParts.size() && m_bentParts[slot].assembly != nullptr ? &m_bentParts[slot] : nullptr;
}

auto SceneRenderer::drawnMeshModel(const Entity& iEntity) const -> math::mat4 {
	const auto* part = getBentPart(static_cast<entt::entity>(iEntity));
	if (part == nullptr)
		return drawnWorld(iEntity)();
	const auto& assembly = *part->assembly;
	const auto& node = assembly.nodes[part->node];
	const Entity root{assembly.nodes.front().handle, &m_scene};
	return drawnWorld(root)() * renderer::toMatrix(assembly.bends[node.link]) * node.toRoot;
}

auto SceneRenderer::getBendReach(const entt::entity iRoot) const -> float {
	const auto found = m_bentAssemblies.find(iRoot);
	return found != m_bentAssemblies.end() ? found->second.flex.getReach() : 0.f;
}

void SceneRenderer::addBentCasters() {
	for (const auto& state: m_bentAssemblies | std::views::values) {
		if (!state.moved)
			continue;
		const float bend = state.flex.getReach();
		const math::vec3 reach{bend, bend, bend};
		for (const auto& node: state.nodes) {
			const auto index = static_cast<uint32_t>(entt::to_entity(node.handle));
			if (node.mesh == nullptr || !m_scene.m_meshIndex.contains(index))
				continue;
			const auto& box = m_scene.m_meshIndex.getBox(index);
			m_animatedCasterBoxes.push_back(
					{.box = math::box3f{box.min() - reach, box.max() + reach}, .caster = index});
		}
	}
}

}// namespace owl::scene::render
