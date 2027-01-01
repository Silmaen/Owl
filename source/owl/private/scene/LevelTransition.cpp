/**
 * @file LevelTransition.cpp
 * @author Silmaen
 * @date 08/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "math/elementaryFunctions.h"
#include "scene/LevelTransition.h"

#include "app/Application.h"
#include "physics/PhysicCommand.h"
#include "scene/Entity.h"
#include "scene/SaveManager.h"
#include "scene/SceneSerializer.h"
#include "scene/component/Hierarchy.h"
#include "scene/component/Persistent.h"
#include "scene/component/Tag.h"
#include "scene/component/Transform.h"
#include "scene/component/WorldPosition.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <optional>
#include <queue>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace owl::scene {

namespace {
auto readFile(const std::filesystem::path& iPath, std::vector<uint8_t>& oBytes) -> bool {
	std::ifstream file(iPath, std::ios::binary | std::ios::ate);
	if (!file.is_open())
		return false;
	const auto size = static_cast<size_t>(file.tellg());
	file.seekg(0);
	oBytes.resize(size);
	file.read(reinterpret_cast<char*>(oBytes.data()), static_cast<std::streamsize>(size));
	return static_cast<bool>(file);
}
// Whether an ancestor of an entity is carried too (its subtree carries the entity).
auto hasPersistentAncestor(const Scene& iScene, const Entity& iEntity) -> bool {
	auto parentId = iEntity.getComponent<component::Hierarchy>().parentId;
	// A corrupted hierarchy that loops stops at the number of entities.
	for (size_t depth = 0; parentId != core::UUID{0} && depth < iScene.getEntityCount(); ++depth) {
		const Entity parent = iScene.findEntityByUUID(parentId);
		if (!parent)
			return false;
		if (parent.hasComponent<component::Persistent>() && parent.getComponent<component::Persistent>().enabled)
			return true;
		parentId = parent.getComponent<component::Hierarchy>().parentId;
	}
	return false;
}

// The subtree of an entity, parents before children.
auto subtreeOf(const Scene& iScene, const Entity& iRoot) -> std::vector<Entity> {
	std::vector<Entity> result;
	std::queue<Entity> queue;
	queue.push(iRoot);
	while (!queue.empty()) {
		const auto current = queue.front();
		queue.pop();
		result.push_back(current);
		for (const auto& child: iScene.getChildren(current)) queue.push(child);
	}
	return result;
}

}// namespace

auto LevelTransition::carryPersistentEntities(const Scene& iFrom, const shared<Scene>& ioTo) -> size_t {
	std::vector<Entity> roots;
	if (iFrom.view<component::Persistent>().empty())
		return 0;
	for (const auto& entity: iFrom.getAllEntities()) {
		if (entity.hasComponent<component::Persistent>() && entity.getComponent<component::Persistent>().enabled &&
			!hasPersistentAncestor(iFrom, entity))
			roots.push_back(entity);
	}
	size_t copied = 0;
	const math::vec3d originShift = iFrom.getWorldOrigin() - ioTo->getWorldOrigin();
	for (const auto& root: roots) {
		const auto subtree = subtreeOf(iFrom, root);
		for (const auto& entity: subtree) {
			if (auto existing = ioTo->findEntityByUUID(entity.getUUID()); existing)
				ioTo->destroyEntityWithChildren(existing);
		}
		for (const auto& entity: subtree) {
			if (!SceneSerializer::deserializeEntityFromString(ioTo, SceneSerializer::serializeEntityToString(entity))) {
				OWL_CORE_WARN("LevelTransition: Persistent entity '{}' could not be copied to the next level.",
							  entity.getName())
				continue;
			}
			++copied;
		}
		// The root leaves its parent: it keeps its place in the world, the origin of the next level taken into account.
		auto copy = ioTo->findEntityByUUID(root.getUUID());
		if (!copy)
			continue;
		auto& hierarchy = copy.getComponent<component::Hierarchy>();
		if (hierarchy.parentId != core::UUID{0}) {
			if (const Entity parent = ioTo->findEntityByUUID(hierarchy.parentId); parent) {
				auto& siblings = parent.getComponent<component::Hierarchy>().childrenIds;
				std::erase(siblings, copy.getUUID());
			}
			hierarchy.parentId = core::UUID{0};
		}
		auto& transform = copy.getComponent<component::Transform>().transform;
		transform = iFrom.getWorldTransform(root);
		if (!copy.hasComponent<component::WorldPosition>())
			transform.translation() +=
					math::vec3{static_cast<float>(originShift.x()), static_cast<float>(originShift.y()),
							   static_cast<float>(originShift.z())};
		// A level resumed already plays: its runtime start does not come for the copies.
		if (ioTo->status == Scene::Status::Playing)
			ioTo->startSpawnedSubtree(copy);
	}
	if (copied > 0)
		OWL_CORE_INFO("LevelTransition: {} persistent entities carried to the next level.", copied)
	return copied;
}

auto LevelTransition::resolveLevelName(const std::string& iLevelName) -> std::string {
	if (std::filesystem::path(iLevelName).extension() == ".owl")
		return iLevelName;
	return iLevelName + ".owl";
}

auto LevelTransition::readLevel(const std::string& iLevelName, const std::vector<std::filesystem::path>& iRoots)
		-> std::optional<LevelSource> {
	const auto fileName = resolveLevelName(iLevelName);
	const std::array<std::string, 2> names{fileName, "scenes/" + fileName};
	if (app::Application::instanced() && app::Application::get().hasPackedAssets()) {
		for (const auto& name: names) {
			if (auto data = app::Application::get().loadFromPack(name); data)
				return LevelSource{.bytes = std::move(*data), .sourceName = name};
		}
	}
	for (const auto& root: iRoots) {
		for (const auto& name: names) {
			const auto path = root / name;
			if (std::error_code error; !exists(path, error))
				continue;
			if (LevelSource source{.bytes = {}, .sourceName = path.string()}; readFile(path, source.bytes))
				return source;
		}
	}
	OWL_CORE_WARN("LevelTransition: Level '{}' not found in the pack nor in {} asset folder(s).", fileName,
				  iRoots.size())
	return std::nullopt;
}

auto LevelTransition::getSearchRoots() -> std::vector<std::filesystem::path> {
	std::vector<std::filesystem::path> roots;
	if (!app::Application::instanced())
		return roots;
	for (const auto& [title, path]: app::Application::get().getAssetDirectories()) roots.push_back(path);
	return roots;
}

auto LevelTransition::loadLevel(const ParsedScene& iParsed, const Scene& iCurrent) -> shared<Scene> {
	if (!iParsed.valid) {
		OWL_CORE_ERROR("LevelTransition: Level '{}' is invalid: {}. Fix: {}.", iParsed.sourceName, iParsed.error,
					   fixHint(iParsed.failure))
		return nullptr;
	}
	auto level = mkShared<Scene>();
	const SceneSerializer serializer(level);
	if (const auto loaded = serializer.applyParsed(iParsed); !loaded) {
		OWL_CORE_ERROR("LevelTransition: Failed to load level '{}': {}. Fix: {}.", iParsed.sourceName,
					   describe(loaded.error()), fixHint(loaded.error()))
		return nullptr;
	}
	level->getGameState() = iCurrent.getGameState();
	std::ignore = carryPersistentEntities(iCurrent, level);
	return level;
}

void LevelTransition::placeArrival(Scene& ioScene, const std::string& iTargetName, const math::vec2f& iVelocity) {
	const Entity player = ioScene.getPrimaryPlayer();
	if (!player)
		return;
	for (const auto view = ioScene.view<component::Tag, component::Transform>(); const auto ent: view) {
		if (view.get<component::Tag>(ent).tag != iTargetName)
			continue;
		const auto& target = view.get<component::Transform>(ent).transform;
		const float rotation = target.rotation().z();
		const float cosR = math::cos(rotation);
		const float sinR = math::sin(rotation);
		const math::vec2f velocity = {iVelocity.x() * cosR - iVelocity.y() * sinR,
									  iVelocity.x() * sinR + iVelocity.y() * cosR};
		physics::PhysicCommand::setTransform(player, {target.translation().x(), target.translation().y()}, rotation);
		physics::PhysicCommand::setVelocity(player, velocity);
		auto& playerTransform = player.getComponent<component::Transform>().transform;
		playerTransform.translation().x() = target.translation().x();
		playerTransform.translation().y() = target.translation().y();
		playerTransform.rotation().z() = rotation;
		return;
	}
}

auto LevelTransition::loadSavedGame(const uint32_t iSlot, Scene& ioCurrent, const math::vec2ui& iViewportSize)
		-> shared<Scene> {
	auto loadedScene = mkShared<Scene>();
	const auto result = SaveManager::load(iSlot, loadedScene);
	if (!result.success) {
		OWL_CORE_WARN("LevelTransition: Save slot {} could not be loaded, the current level keeps running.", iSlot)
		return nullptr;
	}
	ioCurrent.onEndRuntime();
	loadedScene->onViewportResize(iViewportSize);
	loadedScene->onStartRuntime();
	for (const auto& [uuid, snapshot]: result.physicsSnapshots)
		if (auto entity = loadedScene->findEntityByUUID(core::UUID{uuid}); entity)
			physics::PhysicCommand::applySnapshot(entity, snapshot);
	return loadedScene;
}

}// namespace owl::scene
