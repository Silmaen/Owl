/**
 * @file SceneWorld.cpp
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "scene/Scene.h"

#include "app/Application.h"
#include "app/EngineContext.h"
#include "core/task/Scheduler.h"
#include "core/task/Task.h"
#include "math/Frustum.h"
#include "physics/PhysicCommand.h"
#include "renderer/MeshCache.h"
#include "renderer/Renderer.h"
#include "scene/ComponentRegistry.h"
#include "scene/Entity.h"
#include "scene/HudLibrary.h"
#include "scene/HudTheme.h"
#include "scene/HudThemeLibrary.h"
#include "scene/ScreenTransition.h"
#include "scene/TilemapAsset.h"
#include "scene/Tileset.h"
#include "scene/WorldStreamer.h"
#include "scene/component/components.h"
#include "scene/nav/NavDebugDraw.h"
#include "scene/nav/NavWorld.h"
#include "scene/ui/HudPass.h"
#include "script/ScriptInstance.h"
#include "sound/SoundHelper.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <functional>
#include <iterator>
#include <limits>
#include <mutex>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

namespace owl::scene {

namespace {

// Entities of one chunk handed to a worker: below it the dispatch costs more than the work it spreads.
constexpr size_t g_ParallelChunkEntities = 1024;

// Roots below which the subtrees are too few to share between workers.
constexpr size_t g_ParallelMinRoots = 16;

// Mesh changes a spatial update hands to the shadow caches; beyond, every kept shadow is drawn again.
constexpr size_t g_maxTrackedMeshChanges = 8192;

// Exact comparison of two transforms (a NaN or a signed zero only costs a recomposition).
auto sameTransform(const math::Transform& iLeft, const math::Transform& iRight) -> bool {
	return iLeft.translation() == iRight.translation() && iLeft.rotation() == iRight.rotation() &&
		   iLeft.scale() == iRight.scale();
}

// Index of an entity in the dense per-entity caches.
auto denseIndex(const entt::entity iHandle) -> size_t { return static_cast<size_t>(entt::to_entity(iHandle)); }

// Own visibility of an entity in game (0) and editor (1) mode; no `Visibility` component means visible.
auto selfVisibility(const entt::storage_for_t<const component::Visibility>* iStorage, const entt::entity iHandle)
		-> std::array<bool, 2> {
	if (iStorage == nullptr || !iStorage->contains(iHandle))
		return {true, true};
	const auto& vis = iStorage->get(iHandle);
	return {vis.gameVisible, vis.editorVisible};
}

}// namespace

auto Scene::parentOf(const entt::entity iEntity, const core::UUID iParentId) const -> entt::entity {
	if (const size_t index = denseIndex(iEntity); index < m_worldNodes.size()) {
		// A live handle keeps its UUID (never rewritten) and its mandatory Transform / Hierarchy.
		if (const auto& node = m_worldNodes[index];
			node.handle == iEntity && node.parentId == iParentId && m_registry.valid(node.parent))
			return node.parent;
	}
	const Entity parent = findEntityByUUID(iParentId);
	if (!parent || !m_registry.all_of<component::Transform, component::Hierarchy>(static_cast<entt::entity>(parent)))
		return entt::null;
	return static_cast<entt::entity>(parent);
}

auto Scene::resolveWorldNode(const entt::entity iEntity, const core::UUID iForbiddenAncestor) const -> WorldNode* {
	struct Link {
		entt::entity handle;
		entt::entity parent;
		core::UUID parentId;
	};
	// An entry checked in the current pass is trusted only while nothing can move: inside prepare and the armed tail.
	const bool trustPass = (m_preparingWorlds || m_worldTransformCacheActive) && iForbiddenAncestor == core::UUID{0};
	// Storages fetched once: each m_registry.get<T>() pays a pool lookup by type.
	const auto* hierarchies = m_registry.storage<component::Hierarchy>();
	const auto* transforms = m_registry.storage<component::Transform>();
	if (hierarchies == nullptr || transforms == nullptr)
		return nullptr;
	const auto* visibilities = m_preparingWorlds ? m_registry.storage<component::Visibility>() : nullptr;
	thread_local std::vector<Link> chain;
	chain.clear();
	const size_t maxChain = m_registry.storage<entt::entity>()->size();
	entt::entity current = iEntity;
	while (true) {
		const size_t index = denseIndex(current);
		if (index >= m_worldNodes.size())
			m_worldNodes.resize(std::max(index + 1, m_worldNodes.size() * 2));
		if (trustPass) {
			if (const auto& node = m_worldNodes[index]; node.handle == current && node.checkedPass == m_worldPass)
				break;
		}
		if (chain.size() > maxChain) {
			OWL_CORE_WARN("Scene: Circular hierarchy detected above entity {}.",
						  static_cast<uint64_t>(m_registry.get<component::ID>(iEntity).id))
			return nullptr;
		}
		const core::UUID parentId = hierarchies->get(current).parentId;
		if (parentId == core::UUID{0}) {
			chain.push_back({.handle = current, .parent = entt::null, .parentId = parentId});
			break;
		}
		if (parentId == iForbiddenAncestor)
			return nullptr;
		const entt::entity parent = parentOf(current, parentId);
		chain.push_back({.handle = current, .parent = parent, .parentId = parentId});
		if (parent == entt::null)
			break;
		current = parent;
	}
	// Back down from the top: an entry is recomposed only if its local transform, parent or parent's world changed.
	for (const auto& [handle, parent, parentId]: chain | std::views::reverse) {
		auto& node = m_worldNodes[denseIndex(handle)];
		const WorldNode* parentNode = parent == entt::null ? nullptr : &m_worldNodes[denseIndex(parent)];
		refreshWorldNode(node, handle, parent, parentNode, transforms->get(handle).transform, parentId, visibilities);
		if (m_preparingWorlds && !m_deferWorldSlots && node.slotPass != m_worldPass) {
			node.slot = static_cast<uint32_t>(m_worldMatrices.size());
			node.slotPass = m_worldPass;
			m_worldMatrices.push_back(node.world);
		}
	}
	return &m_worldNodes[denseIndex(iEntity)];
}

auto Scene::composeWorldMatrix(const Entity& iEntity, const core::UUID iForbiddenAncestor) const
		-> std::optional<math::mat4> {
	if (const auto* node = resolveWorldNode(static_cast<entt::entity>(iEntity), iForbiddenAncestor); node != nullptr)
		return node->world;
	return std::nullopt;
}

auto Scene::getWorldTransform(const Entity& iEntity) const -> math::Transform {
	const auto& local = iEntity.getComponent<component::Transform>().transform;
	if (iEntity.getComponent<component::Hierarchy>().parentId == core::UUID{0})
		return local;
	auto* node = resolveWorldNode(static_cast<entt::entity>(iEntity), core::UUID{0});
	// A root's world is its local transform: hand it back as is rather than a decomposition of its matrix.
	if (node == nullptr || node->parent == entt::null)
		return local;
	if (node->decomposedStamp != node->stamp) {
		node->worldTransform = math::Transform{node->world};
		node->decomposedStamp = node->stamp;
	}
	return node->worldTransform;
}

void Scene::refreshWorldNode(WorldNode& ioNode, const entt::entity iHandle, const entt::entity iParent,
							 const WorldNode* iParentNode, const math::Transform& iLocal, const core::UUID iParentId,
							 const entt::storage_for_t<const component::Visibility>* iVisibilities) const {
	const uint64_t parentStamp = iParentNode == nullptr ? 0 : iParentNode->stamp;
	if (ioNode.stamp == 0 || ioNode.handle != iHandle || ioNode.parent != iParent ||
		ioNode.parentStamp != parentStamp || !sameTransform(ioNode.local, iLocal)) {
		if (ioNode.stamp == 0 || ioNode.handle != iHandle || ioNode.parent != iParent)
			std::atomic_ref<bool>{m_worldLayoutDirty}.store(true, std::memory_order_relaxed);
		ioNode.handle = iHandle;
		ioNode.parent = iParent;
		ioNode.local = iLocal;
		ioNode.world = iParentNode == nullptr ? iLocal() : iParentNode->world * iLocal();
		ioNode.parentStamp = parentStamp;
		ioNode.stamp = (static_cast<uint64_t>(denseIndex(iHandle)) << 32U) | ((ioNode.stamp & 0xFFFFFFFFU) + 1U);
		// Loaded first: once set the flag is only read, so the workers do not fight over its cache line.
		if (const std::atomic_ref<bool> moved{m_worldMoved}; !moved.load(std::memory_order_relaxed))
			moved.store(true, std::memory_order_relaxed);
	}
	ioNode.parentId = iParentId;
	ioNode.checkedPass = m_worldPass;
	if (m_preparingWorlds && ioNode.visibilityPass != m_worldPass) {
		// The parent was checked earlier in this prepare, so its visibility is current.
		ioNode.visible = selfVisibility(iVisibilities, iHandle);
		if (iParentNode != nullptr) {
			ioNode.visible[0] = ioNode.visible[0] && iParentNode->visible[0];
			ioNode.visible[1] = ioNode.visible[1] && iParentNode->visible[1];
		}
		ioNode.visibilityPass = m_worldPass;
	}
}

void Scene::prepareWorldTransforms() const {
	OWL_PROFILE_FUNCTION()

	++m_worldPass;
	m_preparingWorlds = true;
	m_preparedVisibilityGeneration = m_visibilityGeneration;
	// A scene of a few big subtrees (a wide hierarchy) gains nothing from one task per root.
	if (const auto* hierarchies = m_registry.storage<component::Hierarchy>();
		mp_taskScheduler != nullptr && hierarchies != nullptr && hierarchies->size() >= m_parallelMinEntities &&
		(m_worldRootCount == 0 || m_worldRootCount >= g_ParallelMinRoots))
		prepareWorldsParallel(*mp_taskScheduler);
	else
		prepareWorldsSerial();
	m_preparingWorlds = false;

	if (mp_engineContext != nullptr)
		rendering().get2D().setSceneWorlds(m_worldMatrices);
}

void Scene::prepareWorldsSerial() const {
	m_worldMatrices.clear();
	m_worldSlotsValid = false;
	// Each entity is checked once, after its ancestors: slots stay parents-before-children whatever the view order.
	const auto* visibilities = m_registry.storage<component::Visibility>();
	size_t roots = 0;
	for (const auto [entity, transform, hierarchy]:
		 m_registry.view<component::Transform, component::Hierarchy>().each()) {
		if (hierarchy.parentId != core::UUID{0}) {
			static_cast<void>(resolveWorldNode(entity, core::UUID{0}));
			continue;
		}
		++roots;
		const size_t index = denseIndex(entity);
		if (index >= m_worldNodes.size())
			m_worldNodes.resize(std::max(index + 1, m_worldNodes.size() * 2));
		auto& node = m_worldNodes[index];
		if (node.handle == entity && node.checkedPass == m_worldPass)
			continue;
		if (node.stamp != 0 && node.handle == entity && node.parent == entt::null &&
			sameTransform(node.local, transform.transform)) {
			// Unchanged root: the common case of a static scene stays free of the general check.
			node.parentId = core::UUID{0};
			node.checkedPass = m_worldPass;
			node.visible = selfVisibility(visibilities, entity);
			node.visibilityPass = m_worldPass;
		} else {
			refreshWorldNode(node, entity, entt::null, nullptr, transform.transform, core::UUID{0}, visibilities);
		}
		node.slot = static_cast<uint32_t>(m_worldMatrices.size());
		node.slotPass = m_worldPass;
		m_worldMatrices.push_back(node.world);
	}
	m_worldRootCount = roots;
}

struct Scene::WorldStorages {
	const entt::storage_for_t<const component::Hierarchy>* hierarchies = nullptr;
	const entt::storage_for_t<const component::Transform>* transforms = nullptr;
	const entt::storage_for_t<const component::ID>* ids = nullptr;
	const entt::storage_for_t<const component::Visibility>* visibilities = nullptr;
};

auto Scene::refreshWorldSubtree(const WorldStorages& iStorages, const entt::entity iRoot,
								std::vector<entt::entity>& ioStack) const -> size_t {
	const auto& [hierarchies, transforms, ids, visibilities] = iStorages;
	refreshWorldNode(m_worldNodes[denseIndex(iRoot)], iRoot, entt::null, nullptr, transforms->get(iRoot).transform,
					 core::UUID{0}, visibilities);
	size_t refreshed = 1;
	const auto& rootChildren = hierarchies->get(iRoot).childrenIds;
	if (rootChildren.empty())
		return refreshed;
	ioStack.clear();
	ioStack.push_back(iRoot);
	while (!ioStack.empty()) {
		const entt::entity parent = ioStack.back();
		ioStack.pop_back();
		const core::UUID parentId = ids->get(parent).id;
		const WorldNode& parentNode = m_worldNodes[denseIndex(parent)];
		for (const core::UUID childId: hierarchies->get(parent).childrenIds) {
			// Read-only lookup: a child the index does not know is left to the serial pass.
			const auto found = m_uuidIndex.find(childId);
			if (found == m_uuidIndex.end())
				continue;
			const entt::entity child = found->second;
			if (!m_registry.valid(child) || !transforms->contains(child) || !hierarchies->contains(child) ||
				!ids->contains(child) || ids->get(child).id != childId || hierarchies->get(child).parentId != parentId)
				continue;
			auto& node = m_worldNodes[denseIndex(child)];
			if (node.handle == child && node.checkedPass == m_worldPass)
				continue;
			refreshWorldNode(node, child, parent, &parentNode, transforms->get(child).transform, parentId,
							 visibilities);
			ioStack.push_back(child);
			++refreshed;
		}
	}
	return refreshed;
}

void Scene::assignWorldSlots() const {
	thread_local std::vector<entt::entity> chain;
	m_worldSlotOwners.clear();
	for (const auto entity: m_registry.view<component::Transform, component::Hierarchy>()) {
		if (const auto& first = m_worldNodes[denseIndex(entity)];
			first.handle != entity || first.checkedPass != m_worldPass || first.slotPass == m_worldPass)
			continue;
		chain.clear();
		for (entt::entity current = entity;;) {
			const auto& node = m_worldNodes[denseIndex(current)];
			if (node.slotPass == m_worldPass)
				break;
			chain.push_back(current);
			if (node.parent == entt::null)
				break;
			current = node.parent;
		}
		for (const auto current: chain | std::views::reverse) {
			auto& node = m_worldNodes[denseIndex(current)];
			node.slot = static_cast<uint32_t>(m_worldSlotOwners.size());
			node.slotPass = m_worldPass;
			m_worldSlotOwners.push_back(static_cast<uint32_t>(denseIndex(current)));
		}
	}
}

void Scene::prepareWorldsParallel(core::task::Scheduler& ioScheduler) const {
	const auto view = m_registry.view<component::Transform, component::Hierarchy>();
	const WorldStorages storages{.hierarchies = m_registry.storage<component::Hierarchy>(),
								 .transforms = m_registry.storage<component::Transform>(),
								 .ids = m_registry.storage<component::ID>(),
								 .visibilities = m_registry.storage<component::Visibility>()};
	if (const size_t capacity = m_registry.storage<entt::entity>()->size(); m_worldNodes.size() < capacity)
		m_worldNodes.resize(capacity);
	// A pool reordered without a signal (no construct nor destroy) changes the view order: its ends tell.
	const auto poolSignature = [&storages]() -> std::array<size_t, 8> {
		const auto ends = [](const auto* iStorage) -> std::array<size_t, 4> {
			const size_t size = iStorage->size();
			if (size == 0)
				return {0, 0, 0, 0};
			return {size, static_cast<size_t>(iStorage->data()[0]), static_cast<size_t>(iStorage->data()[size / 2]),
					static_cast<size_t>(iStorage->data()[size - 1])};
		};
		const auto transformEnds = ends(storages.transforms);
		const auto hierarchyEnds = ends(storages.hierarchies);
		return {transformEnds[0], transformEnds[1], transformEnds[2], transformEnds[3],
				hierarchyEnds[0], hierarchyEnds[1], hierarchyEnds[2], hierarchyEnds[3]};
	}();
	if (poolSignature != m_worldPoolSignature) {
		m_worldPoolSignature = poolSignature;
		m_worldLayoutDirty = true;
	}
	const bool slotsKept = m_worldSlotsValid && !m_worldLayoutDirty;
	m_worldLayoutDirty = false;
	m_deferWorldSlots = true;
	// Every entity of the view is counted, and counted again when a root's walk reaches it.
	std::atomic<size_t> expected{0};
	std::atomic<size_t> reached{0};
	std::atomic<size_t> roots{0};
	// One walk stack per chunk, kept by the scene: chunk starts are at least one minimum chunk apart.
	if (const size_t chunks = storages.hierarchies->size() / g_ParallelChunkEntities + 1;
		m_worldWalkStacks.size() < chunks)
		m_worldWalkStacks.resize(chunks);
	ioScheduler.parallelFor(storages.hierarchies->size(), g_ParallelChunkEntities,
							[&](const size_t iBegin, const size_t iEnd) -> void {
								auto& stack = m_worldWalkStacks[iBegin / g_ParallelChunkEntities];
								size_t chunkExpected = 0;
								size_t chunkReached = 0;
								size_t chunkRoots = 0;
								for (const entt::entity* entity = storages.hierarchies->data() + iBegin;
									 entity != storages.hierarchies->data() + iEnd; ++entity) {
									if (!storages.transforms->contains(*entity))
										continue;
									++chunkExpected;
									if (storages.hierarchies->get(*entity).parentId != core::UUID{0})
										continue;
									++chunkRoots;
									chunkReached += refreshWorldSubtree(storages, *entity, stack);
								}
								roots.fetch_add(chunkRoots, std::memory_order_relaxed);
								expected.fetch_add(chunkExpected, std::memory_order_relaxed);
								reached.fetch_add(chunkReached, std::memory_order_relaxed);
							});
	m_worldRootCount = roots.load(std::memory_order_relaxed);
	// Entities no root reached through `childrenIds` (stale child lists, missing parent, loops) take the serial walk.
	const bool complete = reached.load(std::memory_order_relaxed) == expected.load(std::memory_order_relaxed);
	if (!complete) {
		for (const auto entity: view) {
			if (const auto& node = m_worldNodes[denseIndex(entity)];
				node.handle != entity || node.checkedPass != m_worldPass)
				static_cast<void>(resolveWorldNode(entity, core::UUID{0}));
		}
	}
	m_deferWorldSlots = false;
	if (!slotsKept || m_worldLayoutDirty || !complete) {
		assignWorldSlots();
		m_worldSlotsValid = complete;
		m_worldLayoutDirty = false;
	}
	m_worldMatrices.resize(m_worldSlotOwners.size());
	ioScheduler.parallelFor(m_worldSlotOwners.size(), g_ParallelChunkEntities * 4,
							[this](const size_t iBegin, const size_t iEnd) -> void {
								for (size_t slot = iBegin; slot < iEnd; ++slot) {
									auto& node = m_worldNodes[m_worldSlotOwners[slot]];
									node.slotPass = m_worldPass;
									m_worldMatrices[slot] = node.world;
								}
							});
}

auto Scene::getWorldIndex(const Entity& iEntity) const -> uint32_t {
	const auto handle = static_cast<entt::entity>(iEntity);
	if (const size_t index = denseIndex(handle); index < m_worldNodes.size()) {
		if (const auto& node = m_worldNodes[index]; node.handle == handle && node.slotPass == m_worldPass)
			return node.slot;
	}
	return std::numeric_limits<uint32_t>::max();
}

auto Scene::getWorldMatrices() const -> std::span<const math::mat4> { return m_worldMatrices; }

auto Scene::isEffectivelyVisible(const Entity& iEntity, const bool iEditorMode) const -> bool {
	const size_t mode = iEditorMode ? 1 : 0;
	const auto handle = static_cast<entt::entity>(iEntity);
	// The last prepareWorldTransforms() computed the inherited visibility of every entity: valid while nothing changed.
	if (m_preparedVisibilityGeneration == m_visibilityGeneration) {
		if (const size_t index = denseIndex(handle); index < m_worldNodes.size()) {
			if (const auto& node = m_worldNodes[index]; node.handle == handle && node.visibilityPass == m_worldPass)
				return node.visible[mode];
		}
	}
	const auto* visibilities = m_registry.storage<component::Visibility>();
	const auto* hierarchies = m_registry.storage<component::Hierarchy>();
	const size_t maxChain = m_registry.storage<entt::entity>()->size();
	size_t visited = 0;
	auto current = handle;
	while (true) {
		if (!selfVisibility(visibilities, current)[mode])
			return false;
		if (hierarchies == nullptr || !hierarchies->contains(current))
			return true;
		if (++visited > maxChain) {
			OWL_CORE_WARN("Scene: Circular hierarchy detected above entity {}.",
						  static_cast<uint64_t>(iEntity.getUUID()))
			return true;
		}
		const core::UUID parentId = hierarchies->get(current).parentId;
		if (parentId == core::UUID{0})
			return true;
		const entt::entity parent = parentOf(current, parentId);
		if (parent == entt::null)
			return true;
		current = parent;
	}
}

void Scene::setVisible(const Entity& iEntity, const bool iVisible, const bool iEditorMode) const {
	if (!iEntity || !iEntity.hasComponent<component::Visibility>())
		return;
	auto& visibility = iEntity.getComponent<component::Visibility>();
	bool& flag = iEditorMode ? visibility.editorVisible : visibility.gameVisible;
	if (flag == iVisible)
		return;
	flag = iVisible;
	markVisibilityChanged();
}

void Scene::onVisibilityChanged([[maybe_unused]] entt::registry& ioRegistry,
								[[maybe_unused]] const entt::entity iEntity) const {
	markVisibilityChanged();
}

namespace {

// Local box of a sprite quad: the unit square centred on its origin, flat.
const math::box3f g_spriteLocalBox{math::vec3{-0.5f, -0.5f, 0.f}, math::vec3{0.5f, 0.5f, 0.f}};

}// namespace

void Scene::onSpatialComponentChanged([[maybe_unused]] entt::registry& ioRegistry,
									  [[maybe_unused]] const entt::entity iEntity) {
	m_spatialDirty = true;
	// The sprite pass owns the `Transform` pool through a group: it reorders the pool when a sprite comes or goes.
	m_worldLayoutDirty = true;
}

void Scene::onWorldLayoutChanged([[maybe_unused]] entt::registry& ioRegistry,
								 [[maybe_unused]] const entt::entity iEntity) {
	m_worldLayoutDirty = true;
}

void Scene::trackMeshChange(const renderer::ShadowMove& iMove) {
	if (m_meshChangesOverflow)
		return;
	if (m_meshChanges.size() >= g_maxTrackedMeshChanges) {
		m_meshChangesOverflow = true;
		m_meshChanges.clear();
		return;
	}
	m_meshChanges.push_back(iMove);
}

void Scene::trackFiledMesh(const SpatialJob& iJob, const math::box3f& iBox) {
	if (iJob.index >= m_meshFiledPass.size()) {
		m_meshFiledPass.resize(std::max<size_t>(iJob.index + 1, m_meshFiledPass.size() * 2), 0);
		m_meshWorlds.resize(m_meshFiledPass.size(), math::identity<float, 4>());
	}
	const auto& world = m_worldNodes[iJob.index].world;
	if (iJob.moved && iJob.previous.has_value() && m_meshFiledPass[iJob.index] != 0) {
		trackMeshChange({.before = m_meshWorlds[iJob.index],
						 .after = world,
						 .local = iJob.localBox,
						 .moved = true,
						 .caster = iJob.index});
	} else {
		if (iJob.previous.has_value())
			trackMeshChange({.local = *iJob.previous, .caster = iJob.index});
		trackMeshChange({.local = iBox, .caster = iJob.index, .kind = renderer::ShadowChangeKind::Arrived});
	}
	m_meshWorlds[iJob.index] = world;
	m_meshFiledPass[iJob.index] = m_spatialPass;
}

void Scene::sweepSpatialEntries(std::vector<SpatialEntry>& ioEntries, data::geometry::LooseOctree& ioIndex) {
	for (size_t index = 0; index < ioEntries.size(); ++index) {
		auto& entry = ioEntries[index];
		if (entry.handle == entt::null || entry.pass == m_spatialPass)
			continue;
		const auto id = static_cast<uint32_t>(index);
		if (&ioIndex == &m_meshIndex && ioIndex.contains(id))
			trackMeshChange({.local = ioIndex.getBox(id), .caster = id, .kind = renderer::ShadowChangeKind::Left});
		ioIndex.remove(id);
		entry = {};
	}
}

void Scene::updateSpatialIndex() {
	OWL_PROFILE_FUNCTION()

	// Nothing added, removed, replaced nor moved since the last update: the indexes are current.
	if (!m_spatialDirty && !m_worldMoved)
		return;
	m_spatialDirty = false;
	m_worldMoved = false;
	++m_spatialPass;
	m_spatialJobs.clear();
	m_spatialOriginBefore = m_spatialOrigin;
	m_spatialOrigin = m_worldOrigin;
	m_meshChanges.clear();
	m_meshChangesOverflow = !m_trackMeshChanges;
	if (!m_trackMeshChanges)
		m_meshFiledPass.clear();
	const auto refile = [this](std::vector<SpatialEntry>& ioEntries, data::geometry::LooseOctree& ioIndex,
							   const entt::entity iEntity, const void* iSource, const math::box3f& iLocalBox) -> void {
		const auto index = static_cast<uint32_t>(entt::to_entity(iEntity));
		// The nodes `prepareWorldTransforms` checked this pass are current: no walk up the hierarchy again.
		const WorldNode* node = index < m_worldNodes.size() && m_worldNodes[index].handle == iEntity &&
												m_worldNodes[index].checkedPass == m_worldPass
										? &m_worldNodes[index]
										: resolveWorldNode(iEntity, core::UUID{0});
		if (node == nullptr)
			return;
		if (index >= ioEntries.size())
			ioEntries.resize(std::max<size_t>(index + 1, ioEntries.size() * 2));
		auto& entry = ioEntries[index];
		if (entry.handle != iEntity || entry.stamp != node->stamp || entry.source != iSource) {
			m_spatialJobs.push_back(
					{.tree = &ioIndex,
					 .index = index,
					 .localBox = iLocalBox,
					 .previous = ioIndex.contains(index) ? std::optional{ioIndex.getBox(index)} : std::nullopt,
					 .moved = entry.handle == iEntity && entry.source == iSource});
			entry.handle = iEntity;
			entry.stamp = node->stamp;
			entry.source = iSource;
		}
		entry.pass = m_spatialPass;
	};
	for (const auto view = m_registry.view<component::Transform, component::MeshRenderer>(); const auto entity: view) {
		const auto& meshRenderer = view.get<component::MeshRenderer>(entity);
		if (!meshRenderer.mesh)
			continue;
		const auto& geometry = meshRenderer.mesh->getGeometry();
		refile(m_meshEntries, m_meshIndex, entity, meshRenderer.mesh.get(),
			   math::box3f{geometry.boundsMin, geometry.boundsMax});
	}
	for (const auto entity: m_registry.view<component::Transform, component::SpriteRenderer>())
		refile(m_spriteEntries, m_spriteIndex, entity, nullptr, g_spriteLocalBox);
	for (const auto entity: m_registry.view<component::Transform, component::AnimatedSpriteRenderer>())
		refile(m_spriteEntries, m_spriteIndex, entity, nullptr, g_spriteLocalBox);
	// The boxes are independent of one another; the octree is filed serially, in the walk order.
	m_spatialBoxes.resize(m_spatialJobs.size());
	const auto computeBoxes = [this](const size_t iBegin, const size_t iEnd) -> void {
		for (size_t i = iBegin; i < iEnd; ++i)
			m_spatialBoxes[i] =
					math::transformBox(m_worldNodes[m_spatialJobs[i].index].world, m_spatialJobs[i].localBox);
	};
	if (mp_taskScheduler != nullptr && m_spatialJobs.size() >= m_parallelMinEntities)
		mp_taskScheduler->parallelFor(m_spatialJobs.size(), g_ParallelChunkEntities, computeBoxes);
	else
		computeBoxes(0, m_spatialJobs.size());
	for (size_t i = 0; i < m_spatialJobs.size(); ++i) {
		const auto& job = m_spatialJobs[i];
		const auto& box = m_spatialBoxes[i];
		job.tree->insert(job.index, box);
		if (m_trackMeshChanges && job.tree == &m_meshIndex)
			trackFiledMesh(job, box);
	}
	sweepSpatialEntries(m_meshEntries, m_meshIndex);
	sweepSpatialEntries(m_spriteEntries, m_spriteIndex);
	m_cullingStats.meshesIndexed = static_cast<uint32_t>(m_meshIndex.size());
	m_cullingStats.spritesIndexed = static_cast<uint32_t>(m_spriteIndex.size());
}

auto Scene::markVisible(const data::geometry::LooseOctree& iIndex, const math::mat4& iViewProjection, VisibleSet& ioSet)
		-> uint32_t {
	OWL_PROFILE_FUNCTION()

	if (ioSet.valid && ioSet.generation == iIndex.getGeneration() && ioSet.viewProjection == iViewProjection)
		return ioSet.all ? static_cast<uint32_t>(iIndex.size()) : static_cast<uint32_t>(ioSet.ids.size());
	if (!ioSet.all) {
		for (const uint32_t id: ioSet.ids) ioSet.marks[id] = 0;
	}
	ioSet.ids.clear();
	ioSet.valid = true;
	ioSet.generation = iIndex.getGeneration();
	ioSet.viewProjection = iViewProjection;
	const auto frustum = math::Frustum::fromViewProjection(iViewProjection);
	// Everything filed is in view (a 2D scene on one screen): no box to test, no mark to set.
	ioSet.all = iIndex.size() == 0 || frustum.classify(iIndex.getContentBounds()) == math::Containment::Inside;
	if (ioSet.all)
		return static_cast<uint32_t>(iIndex.size());
	iIndex.query(frustum, ioSet.ids);
	ioSet.all = ioSet.ids.size() == iIndex.size();
	if (ioSet.all)
		return static_cast<uint32_t>(ioSet.ids.size());
	for (const uint32_t id: ioSet.ids) {
		if (id >= ioSet.marks.size())
			ioSet.marks.resize(std::max<size_t>(id + 1, ioSet.marks.size() * 2), 0);
		ioSet.marks[id] = 1;
	}
	return static_cast<uint32_t>(ioSet.ids.size());
}

auto Scene::isMarkedVisible(const VisibleSet& iSet, const entt::entity iEntity) -> bool {
	if (iSet.all)
		return true;
	const auto index = static_cast<size_t>(entt::to_entity(iEntity));
	return index < iSet.marks.size() && iSet.marks[index] != 0;
}

}// namespace owl::scene
