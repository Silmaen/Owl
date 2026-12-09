/**
 * @file LuaNavigationBindings.cpp
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "LuaBindingGroups.h"

#include "EntityHandle.h"
#include "LuaBindingHelpers.h"
#include "LuaNetBindings.h"
#include "app/Application.h"
#include "app/EngineContext.h"
#include "core/Core.h"
#include "core/Macros.h"
#include "core/external/lua.h"
#include "core/utils/LookupTable.h"
#include "data/assets/AssetReference.h"
#include "data/assets/AssetSearchPaths.h"
#include "data/assets/pack/ExtensionRegistry.h"
#include "data/assets/pack/ModManager.h"
#include "data/dialogue/DialogueLibrary.h"
#include "data/table/DataTableLibrary.h"
#include "input/ActionFrame.h"
#include "input/Gamepad.h"
#include "input/Input.h"
#include "input/InputFrame.h"
#include "math/RandomStream.h"
#include "math/elementaryFunctions.h"
#include "physics/PhysicCommand.h"
#include "renderer/MeshCache.h"
#include "renderer/Renderer.h"
#include "renderer/RendererIsometricLayer.h"
#include "renderer/RendererParticles.h"
#include "scene/ComponentRegistry.h"
#include "scene/Entity.h"
#include "scene/PrefabSerializer.h"
#include "scene/SaveManager.h"
#include "scene/Scene.h"
#include "scene/ScenePicking.h"
#include "scene/ScreenTransition.h"
#include "scene/ScriptedComponents.h"
#include "scene/SequencePlayback.h"
#include "scene/SettingsManager.h"
#include "scene/TilemapTerrain.h"
#include "scene/UiInputSystem.h"
#include "scene/WorldStreamer.h"
#include "scene/ai/BehaviourTreeInstance.h"
#include "scene/component/components.h"
#include "scene/nav/NavBake.h"
#include "scene/nav/NavWorld.h"
#include "scene/nav/Pathfinder.h"
#include "scene/nav/WalkQueries.h"
#include "scene/pcg/PcgTilemap.h"
#include "scene/ui/HudLayout.h"
#include "script/LuaEngine.h"
#include "script/LuaValues.h"
#include "script/ScriptEngine.h"
#include "sound/Bus.h"
#include "sound/SoundHelper.h"
#include "sound/SoundSystem.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <format>
#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace owl::script {

using namespace detail;

namespace {
// The navigation entry of the tilemap entity at argument 1: its graph, synchronised, and its request queue.
auto findNavigation(lua_State* iState) -> scene::nav::NavWorld::Entry* {
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::Tilemap>())
		return nullptr;
	const auto& tilemap = entity->getComponent<scene::component::Tilemap>();
	if (!tilemap.asset || tilemap.navigation.isEmpty())
		return nullptr;
	return &getBoundScene(iState)->getNavigation().acquire(static_cast<uint64_t>(entity->getUUID()), *tilemap.asset,
														   tilemap.navigation);
}

auto readNavMode(lua_State* iState, const int iIndex) -> scene::nav::PathMode {
	if (lua_istable(iState, iIndex))
		return scene::nav::PathMode::Auto;
	const std::string_view mode = luaL_optstring(iState, iIndex, "auto");
	if (mode == "flat")
		return scene::nav::PathMode::Flat;
	if (mode == "hierarchical")
		return scene::nav::PathMode::Hierarchical;
	return scene::nav::PathMode::Auto;
}

// Options table at `iIndex` (or in place of the mode): `{heading_x = dx, heading_y = dy, no_reverse = true}`.
auto readNavOptions(lua_State* iState, const int iIndex) -> scene::nav::PathOptions {
	scene::nav::PathOptions options;
	if (!lua_istable(iState, iIndex))
		return options;
	lua_getfield(iState, iIndex, "no_reverse");
	options.noReverse = lua_toboolean(iState, -1) != 0;
	lua_getfield(iState, iIndex, "heading_x");
	lua_getfield(iState, iIndex, "heading_y");
	const auto headingX = toInteger(iState, -2);
	const auto headingY = toInteger(iState, -1);
	lua_pop(iState, 3);
	if (headingX > 0 && headingY == 0)
		options.heading = scene::nav::Direction::East;
	else if (headingX < 0 && headingY == 0)
		options.heading = scene::nav::Direction::West;
	else if (headingX == 0 && headingY > 0)
		options.heading = scene::nav::Direction::South;
	else if (headingX == 0 && headingY < 0)
		options.heading = scene::nav::Direction::North;
	return options;
}

// A cell from two Lua integers; false when one is negative.
auto readNavCell(lua_State* iState, const int iIndex) -> std::optional<math::vec2ui> {
	const auto x = checkInteger(iState, iIndex);
	const auto y = checkInteger(iState, iIndex + 1);
	if (x < 0 || y < 0)
		return std::nullopt;
	return math::vec2ui{static_cast<uint32_t>(x), static_cast<uint32_t>(y)};
}

// The cells as a flat table `{x1, y1, x2, y2, ...}` then the cost in cells.
auto pushNavPath(lua_State* iState, const scene::nav::PathResult& iPath) -> int {
	lua_createtable(iState, static_cast<int>(iPath.cells.size() * 2), 0);
	int64_t index = 1;
	for (const auto& cell: iPath.cells) {
		pushInteger(iState, static_cast<int64_t>(cell.x()));
		lua_rawseti(iState, -2, static_cast<int>(index++));
		pushInteger(iState, static_cast<int64_t>(cell.y()));
		lua_rawseti(iState, -2, static_cast<int>(index++));
	}
	lua_pushnumber(iState, static_cast<lua_Number>(iPath.getCostInCells()));
	return 2;
}

auto luaPathFind(lua_State* iState) -> int {
	const auto from = readNavCell(iState, 2);
	const auto to = readNavCell(iState, 4);
	const auto mode = readNavMode(iState, 6);
	const auto options = readNavOptions(iState, lua_istable(iState, 6) ? 6 : 7);
	auto* navigation = findNavigation(iState);
	pushInteger(iState, navigation != nullptr && from && to ? navigation->queue.request(*from, *to, mode, options) : 0);
	return 1;
}

auto luaPathFindNow(lua_State* iState) -> int {
	const auto from = readNavCell(iState, 2);
	const auto to = readNavCell(iState, 4);
	const auto mode = readNavMode(iState, 6);
	const auto options = readNavOptions(iState, lua_istable(iState, 6) ? 6 : 7);
	auto* navigation = findNavigation(iState);
	if (navigation == nullptr || !from || !to) {
		lua_pushnil(iState);
		return 1;
	}
	scene::nav::Pathfinder finder;
	scene::nav::PathResult path;
	if (!finder.find(navigation->map, *from, *to, mode, path, options)) {
		lua_pushnil(iState);
		return 1;
	}
	return pushNavPath(iState, path);
}

auto luaPathPoll(lua_State* iState) -> int {
	const auto request = static_cast<scene::nav::PathRequestId>(checkInteger(iState, 2));
	const auto* navigation = findNavigation(iState);
	auto status = scene::nav::PathStatus::Unknown;
	if (navigation != nullptr)
		status = navigation->queue.getStatus(request);
	switch (status) {
		case scene::nav::PathStatus::Pending:
			lua_pushstring(iState, "pending");
			break;
		case scene::nav::PathStatus::Found:
			lua_pushstring(iState, "found");
			break;
		case scene::nav::PathStatus::NotFound:
			lua_pushstring(iState, "not_found");
			break;
		case scene::nav::PathStatus::Unknown:
			lua_pushstring(iState, "unknown");
			break;
	}
	return 1;
}

auto luaPathGet(lua_State* iState) -> int {
	const auto request = static_cast<scene::nav::PathRequestId>(checkInteger(iState, 2));
	const auto* navigation = findNavigation(iState);
	const auto* path = navigation != nullptr ? navigation->queue.getResult(request) : nullptr;
	if (path == nullptr) {
		lua_pushnil(iState);
		return 1;
	}
	return pushNavPath(iState, *path);
}

auto luaPathRelease(lua_State* iState) -> int {
	const auto request = static_cast<scene::nav::PathRequestId>(checkInteger(iState, 2));
	if (auto* navigation = findNavigation(iState); navigation != nullptr)
		navigation->queue.release(request);
	return 0;
}

auto luaPathIsValid(lua_State* iState) -> int {
	const auto request = static_cast<scene::nav::PathRequestId>(checkInteger(iState, 2));
	const auto first = std::max<int64_t>(optInteger(iState, 3, 1), 1);
	const auto* navigation = findNavigation(iState);
	const auto* path = navigation != nullptr ? navigation->queue.getResult(request) : nullptr;
	bool valid = false;
	if (path != nullptr && static_cast<size_t>(first) <= path->cells.size()) {
		const std::span<const math::vec2ui> remaining{path->cells.begin() + static_cast<std::ptrdiff_t>(first - 1),
													  path->cells.end()};
		valid = scene::nav::isPathValid(navigation->map, remaining);
	}
	lua_pushboolean(iState, valid ? 1 : 0);
	return 1;
}

auto luaPathGetEdgeCost(lua_State* iState) -> int {
	const auto from = readNavCell(iState, 2);
	const auto to = readNavCell(iState, 4);
	const auto* navigation = findNavigation(iState);
	if (navigation == nullptr || !from || !to) {
		lua_pushnil(iState);
		return 1;
	}
	for (const auto direction: scene::nav::directions) {
		if (static_cast<int64_t>(from->x()) + scene::nav::offsetX(direction) != static_cast<int64_t>(to->x()) ||
			static_cast<int64_t>(from->y()) + scene::nav::offsetY(direction) != static_cast<int64_t>(to->y()))
			continue;
		if (const auto cost = navigation->map.getEdgeCost(from->x(), from->y(), direction); cost != 0) {
			lua_pushnumber(iState, static_cast<lua_Number>(scene::nav::NavMap::unitsToCells(cost)));
			return 1;
		}
	}
	lua_pushnil(iState);
	return 1;
}

auto luaPathIsWalkable(lua_State* iState) -> int {
	const auto cell = readNavCell(iState, 2);
	const auto* navigation = findNavigation(iState);
	lua_pushboolean(iState, navigation != nullptr && cell && navigation->map.isWalkable(cell->x(), cell->y()) ? 1 : 0);
	return 1;
}

auto luaPathGetVersion(lua_State* iState) -> int {
	const auto* navigation = findNavigation(iState);
	pushInteger(iState, navigation != nullptr ? static_cast<int64_t>(navigation->map.getVersion()) : 0);
	return 1;
}

auto luaPathSetBudget(lua_State* iState) -> int {
	const auto budget = checkInteger(iState, 1);
	getBoundScene(iState)->getNavigation().setBudget(static_cast<uint32_t>(std::clamp<int64_t>(budget, 1, 1000000)));
	return 0;
}

// Draw (or stop drawing, with no cells) a route of the map in the debug overlay: `path.show_route(map, id, cells, r, g, b)`.
auto luaPathShowRoute(lua_State* iState) -> int {
	std::ignore = checkInteger(iState, 1);
	const auto routeId = static_cast<uint64_t>(checkInteger(iState, 2));
	const bool hasCells = lua_istable(iState, 3);
	const auto red = static_cast<float>(luaL_optnumber(iState, 4, 1.));
	const auto green = static_cast<float>(luaL_optnumber(iState, 5, 1.));
	const auto blue = static_cast<float>(luaL_optnumber(iState, 6, 1.));
	std::vector<math::vec2ui> cells;
	if (hasCells) {
		const auto count = static_cast<int64_t>(lua_objlen(iState, 3)) / 2;
		cells.reserve(static_cast<size_t>(count));
		for (int64_t i = 1; i <= count; ++i) {
			lua_rawgeti(iState, 3, static_cast<int>(i * 2 - 1));
			lua_rawgeti(iState, 3, static_cast<int>(i * 2));
			cells.emplace_back(static_cast<uint32_t>(std::max<int64_t>(toInteger(iState, -2), 0)),
							   static_cast<uint32_t>(std::max<int64_t>(toInteger(iState, -1), 0)));
			lua_pop(iState, 2);
		}
	}
	if (const auto entity = findEntity(iState); entity && findNavigation(iState) != nullptr)
		getBoundScene(iState)->getNavigation().setDebugRoute(static_cast<uint64_t>(entity->getUUID()), routeId, cells,
															 math::vec3{red, green, blue});
	return 0;
}

auto luaPathClearRoutes(lua_State* iState) -> int {
	std::ignore = checkInteger(iState, 1);
	if (const auto entity = findEntity(iState); entity && findNavigation(iState) != nullptr)
		getBoundScene(iState)->getNavigation().clearDebugRoutes(static_cast<uint64_t>(entity->getUUID()));
	return 0;
}

auto luaPathSetDebug(lua_State* iState) -> int {
	luaL_checkany(iState, 1);
	getBoundScene(iState)->getNavigation().setDebugVisible(scene::nav::NavWorld::DebugSource::Script,
														   lua_toboolean(iState, 1) != 0);
	return 0;
}

auto luaPathGetDebug(lua_State* iState) -> int {
	lua_pushboolean(iState, getBoundScene(iState)->getNavigation().isDebugVisible() ? 1 : 0);
	return 1;
}

// The entity of the first argument when it holds a component.
template<typename Component>
auto entityWith(lua_State* iState) -> std::optional<scene::Entity> {
	if (auto entity = findEntity(iState); entity && entity->hasComponent<Component>())
		return entity;
	return std::nullopt;
}

auto readPoint(lua_State* iState, const int iIndex) -> math::vec2 {
	return {static_cast<float>(luaL_checknumber(iState, iIndex)),
			static_cast<float>(luaL_checknumber(iState, iIndex + 1))};
}

auto luaWalkFindPath(lua_State* iState) -> int {
	const auto from = readPoint(iState, 2);
	const auto to = readPoint(iState, 4);
	const auto area = entityWith<scene::component::WalkArea>(iState);
	std::vector<math::vec2> path;
	if (!area || !scene::nav::findWalkPath(*getBoundScene(iState), *area, from, to, path)) {
		lua_pushnil(iState);
		return 1;
	}
	lua_createtable(iState, static_cast<int>(path.size() * 2), 0);
	int64_t index = 1;
	for (const auto& point: path) {
		lua_pushnumber(iState, static_cast<lua_Number>(point.x()));
		lua_rawseti(iState, -2, static_cast<int>(index++));
		lua_pushnumber(iState, static_cast<lua_Number>(point.y()));
		lua_rawseti(iState, -2, static_cast<int>(index++));
	}
	return 1;
}

auto luaWalkIsInside(lua_State* iState) -> int {
	const auto point = readPoint(iState, 2);
	const auto area = entityWith<scene::component::WalkArea>(iState);
	lua_pushboolean(iState, area && scene::nav::isOnWalkArea(*getBoundScene(iState), *area, point) ? 1 : 0);
	return 1;
}

auto luaWalkGetClosestPoint(lua_State* iState) -> int {
	const auto point = readPoint(iState, 2);
	const auto area = entityWith<scene::component::WalkArea>(iState);
	if (!area)
		return 0;
	const auto closest = scene::nav::getWalkClosestPoint(*getBoundScene(iState), *area, point);
	if (!closest)
		return 0;
	lua_pushnumber(iState, static_cast<lua_Number>(closest->x()));
	lua_pushnumber(iState, static_cast<lua_Number>(closest->y()));
	return 2;
}

auto luaWalkGetScaleAt(lua_State* iState) -> int {
	const auto point = readPoint(iState, 2);
	const auto area = entityWith<scene::component::WalkArea>(iState);
	lua_pushnumber(iState, static_cast<lua_Number>(
								   area ? scene::nav::getWalkScaleAt(*getBoundScene(iState), *area, point) : 1.f));
	return 1;
}

auto luaWalkGoTo(lua_State* iState) -> int {
	const auto target = readPoint(iState, 2);
	const auto agent = entityWith<scene::component::WalkAgent>(iState);
	lua_pushboolean(iState, agent && scene::nav::walkAgentTo(*getBoundScene(iState), *agent, target) ? 1 : 0);
	return 1;
}

auto luaWalkStop(lua_State* iState) -> int {
	if (const auto agent = entityWith<scene::component::WalkAgent>(iState); agent)
		agent->getComponent<scene::component::WalkAgent>().stop();
	return 0;
}

auto luaWalkIsMoving(lua_State* iState) -> int {
	const auto agent = entityWith<scene::component::WalkAgent>(iState);
	lua_pushboolean(iState, agent && agent->getComponent<scene::component::WalkAgent>().isMoving() ? 1 : 0);
	return 1;
}

auto luaWalkGetTarget(lua_State* iState) -> int {
	const auto agent = entityWith<scene::component::WalkAgent>(iState);
	if (!agent)
		return 0;
	const auto& walker = agent->getComponent<scene::component::WalkAgent>();
	if (!walker.isMoving())
		return 0;
	lua_pushnumber(iState, static_cast<lua_Number>(walker.m_path.back().x()));
	lua_pushnumber(iState, static_cast<lua_Number>(walker.m_path.back().y()));
	return 2;
}

auto luaWalkSetSpeed(lua_State* iState) -> int {
	const auto speed = static_cast<float>(luaL_checknumber(iState, 2));
	if (const auto agent = entityWith<scene::component::WalkAgent>(iState); agent)
		agent->getComponent<scene::component::WalkAgent>().speed = std::max(0.f, speed);
	return 0;
}

auto luaWalkSetArea(lua_State* iState) -> int {
	const auto area = entityAt(iState, 2).value_or(scene::Entity{});
	const auto agent = entityWith<scene::component::WalkAgent>(iState);
	if (!agent || !area || !area.hasComponent<scene::component::WalkArea>()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	auto& walker = agent->getComponent<scene::component::WalkAgent>();
	walker.area = area.getUUID();
	walker.stop();
	lua_pushboolean(iState, 1);
	return 1;
}

auto readPoint3(lua_State* iState, const int iIndex) -> math::vec3 {
	return {static_cast<float>(luaL_checknumber(iState, iIndex)),
			static_cast<float>(luaL_checknumber(iState, iIndex + 1)),
			static_cast<float>(luaL_checknumber(iState, iIndex + 2))};
}

auto pushPoint3(lua_State* iState, const math::vec3& iPoint) -> int {
	lua_pushnumber(iState, static_cast<lua_Number>(iPoint.x()));
	lua_pushnumber(iState, static_cast<lua_Number>(iPoint.y()));
	lua_pushnumber(iState, static_cast<lua_Number>(iPoint.z()));
	return 3;
}

auto luaNavFindPath(lua_State* iState) -> int {
	const auto from = readPoint3(iState, 2);
	const auto to = readPoint3(iState, 5);
	const auto volume = entityWith<scene::component::NavMeshVolume>(iState);
	std::vector<scene::nav::NavPathPoint> path;
	if (!volume) {
		lua_pushnil(iState);
		return 1;
	}
	const auto& component = volume->getComponent<scene::component::NavMeshVolume>();
	if (!component.getMesh().findPath(component.toMeshSpace(from), component.toMeshSpace(to), path)) {
		lua_pushnil(iState);
		return 1;
	}
	lua_createtable(iState, static_cast<int>(path.size() * 3), 0);
	lua_Integer index = 1;
	for (const auto& point: path) {
		const auto position = component.toWorldSpace(point.position);
		for (size_t axis = 0; axis < 3; ++axis) {
			lua_pushnumber(iState, static_cast<lua_Number>(position[axis]));
			lua_rawseti(iState, -2, index++);
		}
	}
	return 1;
}

auto luaNavGetClosestPoint(lua_State* iState) -> int {
	const auto point = readPoint3(iState, 2);
	const auto volume = entityWith<scene::component::NavMeshVolume>(iState);
	if (!volume)
		return 0;
	const auto& component = volume->getComponent<scene::component::NavMeshVolume>();
	const auto nearest = component.getMesh().findNearest(component.toMeshSpace(point));
	return nearest.has_value() ? pushPoint3(iState, component.toWorldSpace(nearest->position)) : 0;
}

auto luaNavBake(lua_State* iState) -> int {
	const auto volume = entityWith<scene::component::NavMeshVolume>(iState);
	lua_pushboolean(iState, volume && scene::nav::bakeNavMesh(*getBoundScene(iState), *volume).has_value() ? 1 : 0);
	return 1;
}

auto luaNavGoTo(lua_State* iState) -> int {
	const auto target = readPoint3(iState, 2);
	const auto agent = entityWith<scene::component::NavAgent>(iState);
	if (agent)
		agent->getComponent<scene::component::NavAgent>().goTo(target);
	lua_pushboolean(iState, agent ? 1 : 0);
	return 1;
}

auto luaNavStop(lua_State* iState) -> int {
	if (const auto agent = entityWith<scene::component::NavAgent>(iState); agent)
		agent->getComponent<scene::component::NavAgent>().stop();
	return 0;
}

auto luaNavIsMoving(lua_State* iState) -> int {
	const auto agent = entityWith<scene::component::NavAgent>(iState);
	lua_pushboolean(iState, agent && agent->getComponent<scene::component::NavAgent>().isMoving() ? 1 : 0);
	return 1;
}

auto luaNavGetTarget(lua_State* iState) -> int {
	const auto agent = entityWith<scene::component::NavAgent>(iState);
	if (!agent)
		return 0;
	const auto& walker = agent->getComponent<scene::component::NavAgent>();
	if (walker.m_pendingTarget)
		return pushPoint3(iState, walker.m_target);
	return walker.isMoving() ? pushPoint3(iState, walker.m_path.back().position) : 0;
}

auto luaSteerSetTarget(lua_State* iState) -> int {
	const auto target = entityAt(iState, 2);
	const auto agent = entityWith<scene::component::SteeringAgent>(iState);
	if (agent)
		agent->getComponent<scene::component::SteeringAgent>().target = target ? target->getUUID() : core::UUID{0};
	lua_pushboolean(iState, agent && target ? 1 : 0);
	return 1;
}

auto luaSteerSetTargetPoint(lua_State* iState) -> int {
	const auto point = readPoint3(iState, 2);
	const auto agent = entityWith<scene::component::SteeringAgent>(iState);
	if (agent) {
		auto& steering = agent->getComponent<scene::component::SteeringAgent>();
		steering.target = core::UUID{0};
		steering.targetPoint = point;
	}
	lua_pushboolean(iState, agent ? 1 : 0);
	return 1;
}

auto luaSteerSetWeight(lua_State* iState) -> int {
	const std::string_view name = luaL_checkstring(iState, 2);
	const auto weight = static_cast<float>(luaL_checknumber(iState, 3));
	const auto agent = entityWith<scene::component::SteeringAgent>(iState);
	float* slot = agent ? agent->getComponent<scene::component::SteeringAgent>().weights.find(name) : nullptr;
	if (slot != nullptr)
		*slot = std::max(0.f, weight);
	lua_pushboolean(iState, slot != nullptr ? 1 : 0);
	return 1;
}

auto luaSteerGetWeight(lua_State* iState) -> int {
	const std::string_view name = luaL_checkstring(iState, 2);
	const auto agent = entityWith<scene::component::SteeringAgent>(iState);
	const float* slot = agent ? agent->getComponent<scene::component::SteeringAgent>().weights.find(name) : nullptr;
	if (slot == nullptr)
		return 0;
	lua_pushnumber(iState, static_cast<lua_Number>(*slot));
	return 1;
}

auto luaSteerGetVelocity(lua_State* iState) -> int {
	const auto agent = entityWith<scene::component::SteeringAgent>(iState);
	if (!agent)
		return 0;
	return pushPoint3(iState, agent->getComponent<scene::component::SteeringAgent>().m_velocity);
}

auto luaSteerSetMaxSpeed(lua_State* iState) -> int {
	const auto speed = static_cast<float>(luaL_checknumber(iState, 2));
	if (const auto agent = entityWith<scene::component::SteeringAgent>(iState); agent)
		agent->getComponent<scene::component::SteeringAgent>().maxSpeed = std::max(0.f, speed);
	return 0;
}

auto luaSteerSetLeader(lua_State* iState) -> int {
	const auto slot = readPoint3(iState, 3);
	const auto leader = entityAt(iState, 2);
	const auto agent = entityWith<scene::component::SteeringAgent>(iState);
	if (agent) {
		auto& steering = agent->getComponent<scene::component::SteeringAgent>();
		steering.leader = leader ? leader->getUUID() : core::UUID{0};
		steering.slot = slot;
	}
	lua_pushboolean(iState, agent && leader ? 1 : 0);
	return 1;
}

// The value a Lua argument holds for a key of the blackboard.
struct BlackboardArgument {
	int type = LUA_TNIL;
	bool flag = false;
	double number = 0.0;
	std::string_view text;
	math::vec3 point;
};

auto readBlackboardArgument(lua_State* iState, const int iIndex) -> BlackboardArgument {
	BlackboardArgument argument;
	argument.type = lua_type(iState, iIndex);
	switch (argument.type) {
		case LUA_TBOOLEAN:
			argument.flag = lua_toboolean(iState, iIndex) != 0;
			break;
		case LUA_TNUMBER:
			argument.number = lua_tonumber(iState, iIndex);
			break;
		case LUA_TSTRING:
			{
				size_t size = 0;
				const char* text = lua_tolstring(iState, iIndex, &size);
				argument.text = {text, size};
				break;
			}
		case LUA_TTABLE:
			for (int axis = 0; axis < 3; ++axis) {
				lua_rawgeti(iState, iIndex, axis + 1);
				argument.point[static_cast<size_t>(axis)] = static_cast<float>(luaL_checknumber(iState, -1));
				lua_pop(iState, 1);
			}
			break;
		default:
			luaL_argerror(iState, iIndex, "a boolean, a number, a string or a table {x, y, z}");
	}
	return argument;
}

// The blackboard value of an argument: a number becomes an entity when the key holds one.
auto toBlackboardValue(lua_State* iState, const BlackboardArgument& iArgument,
					   const std::optional<scene::ai::BlackboardType> iKeyType)
		-> std::optional<scene::ai::BlackboardValue> {
	switch (iArgument.type) {
		case LUA_TBOOLEAN:
			return iArgument.flag;
		case LUA_TNUMBER:
			if (iKeyType == scene::ai::BlackboardType::Entity) {
				auto* activeScene = getBoundScene(iState);
				if (activeScene == nullptr || iArgument.number < 0.0)
					return std::nullopt;
				const auto entity = resolveEntityHandle(*activeScene, static_cast<uint64_t>(iArgument.number));
				return entity ? entity->getUUID() : core::UUID{0};
			}
			return iArgument.number;
		case LUA_TSTRING:
			return std::string{iArgument.text};
		case LUA_TTABLE:
			return iArgument.point;
		default:
			break;
	}
	return std::nullopt;
}

auto luaBtSetValue(lua_State* iState) -> int {
	const std::string_view key = luaL_checkstring(iState, 2);
	luaL_checkany(iState, 3);
	const auto argument = readBlackboardArgument(iState, 3);
	const auto agent = entityWith<scene::component::BehaviourTreeAgent>(iState);
	if (!agent) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	auto& component = agent->getComponent<scene::component::BehaviourTreeAgent>();
	std::optional<scene::ai::BlackboardType> keyType;
	if (component.m_instance) {
		if (const auto* held = component.m_instance->getValue(key); held != nullptr)
			keyType = scene::ai::getBlackboardType(*held);
	} else if (const auto found = std::ranges::find(component.overrides, key, &scene::ai::BlackboardKey::name);
			   found != component.overrides.end())
		keyType = scene::ai::getBlackboardType(found->value);
	auto value = toBlackboardValue(iState, argument, keyType);
	if (!value.has_value() || (keyType.has_value() && scene::ai::getBlackboardType(*value) != *keyType)) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	if (component.m_instance) {
		component.m_instance->setValue(key, std::move(*value));
	} else if (const auto found = std::ranges::find(component.overrides, key, &scene::ai::BlackboardKey::name);
			   found != component.overrides.end()) {
		found->value = std::move(*value);
	} else {
		component.overrides.push_back({.name = std::string{key}, .value = std::move(*value), .description = {}});
	}
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaBtGetValue(lua_State* iState) -> int {
	const std::string_view key = luaL_checkstring(iState, 2);
	const auto agent = entityWith<scene::component::BehaviourTreeAgent>(iState);
	if (!agent)
		return 0;
	const auto& component = agent->getComponent<scene::component::BehaviourTreeAgent>();
	const scene::ai::BlackboardValue* value = nullptr;
	if (component.m_instance)
		value = component.m_instance->getValue(key);
	else if (const auto found = std::ranges::find(component.overrides, key, &scene::ai::BlackboardKey::name);
			 found != component.overrides.end())
		value = &found->value;
	if (value == nullptr)
		return 0;
	std::visit(
			[iState]<typename T>(const T& iHeld) -> void {
				if constexpr (std::is_same_v<T, bool>)
					lua_pushboolean(iState, iHeld ? 1 : 0);
				else if constexpr (std::is_same_v<T, double>)
					lua_pushnumber(iState, iHeld);
				else if constexpr (std::is_same_v<T, std::string>)
					lua_pushlstring(iState, iHeld.data(), iHeld.size());
				else if constexpr (std::is_same_v<T, core::UUID>)
					pushEntity(iState, iHeld);
				else {
					lua_createtable(iState, 3, 0);
					for (int axis = 0; axis < 3; ++axis) {
						lua_pushnumber(iState, static_cast<lua_Number>(iHeld[static_cast<size_t>(axis)]));
						lua_rawseti(iState, -2, axis + 1);
					}
				}
			},
			*value);
	return 1;
}

auto luaBtGetStatus(lua_State* iState) -> int {
	const auto agent = entityWith<scene::component::BehaviourTreeAgent>(iState);
	if (!agent)
		return 0;
	const auto& instance = agent->getComponent<scene::component::BehaviourTreeAgent>().m_instance;
	const auto status = instance ? instance->getStatus() : scene::ai::NodeStatus::Idle;
	static constexpr std::array<const char*, 4> s_names{"idle", "running", "success", "failure"};
	lua_pushstring(iState, s_names[static_cast<size_t>(status)]);
	return 1;
}

auto luaBtRestart(lua_State* iState) -> int {
	const auto agent = entityWith<scene::component::BehaviourTreeAgent>(iState);
	if (!agent)
		return 0;
	auto& component = agent->getComponent<scene::component::BehaviourTreeAgent>();
	if (component.m_instance)
		component.m_instance->halt(*agent);
	component.m_instance.reset();
	return 0;
}

auto luaBtSetTree(lua_State* iState) -> int {
	const std::string_view tree = luaL_checkstring(iState, 2);
	const auto agent = entityWith<scene::component::BehaviourTreeAgent>(iState);
	if (!agent) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	auto& component = agent->getComponent<scene::component::BehaviourTreeAgent>();
	if (component.m_instance)
		component.m_instance->halt(*agent);
	component.m_instance.reset();
	component.tree = std::string{tree};
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaNavSetSpeed(lua_State* iState) -> int {
	const auto speed = static_cast<float>(luaL_checknumber(iState, 2));
	if (const auto agent = entityWith<scene::component::NavAgent>(iState); agent)
		agent->getComponent<scene::component::NavAgent>().speed = std::max(0.f, speed);
	return 0;
}

using enum LuaType;

}// namespace

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wmissing-designated-field-initializers")
OWL_DIAG_DISABLE_GCC("-Wmissing-field-initializers")
void appendNavigationBindings(std::vector<LuaBinding>& ioBindings) {
	const LuaValue entityId{.name = "entity_id", .type = Entity};
	// clang-format off
	std::vector<LuaBinding> bindings{
		{.table = "path", .name = "find", .function = guarded<luaPathFind>,
		 .description = "Queue a shortest-path query between two cells of the tilemap's graph (its `navigation` rules); 0 when the entity has no graph. The path is searched over the next frames, `mode` is `auto`, `flat` or `hierarchical`. `options` (a table, which may replace `mode`) is `{no_reverse = true, heading_x = dx, heading_y = dy}`: the route never goes back to the cell it just left, except from a dead end (a cell with a single exit), and its first move goes on in the heading (an axis direction) when there is one; the search is then always flat.",
		 .params = {entityId, {"from_x", Integer}, {"from_y", Integer}, {"to_x", Integer}, {"to_y", Integer}, {"mode", Any, true}, {"options", Table, true}},
		 .returns = {{"request", Integer}}},
		{.table = "path", .name = "find_now", .function = guarded<luaPathFindNow>,
		 .description = "Search a shortest path at once (a long query on a big map costs frame time, prefer `path.find`): the cells as `{x1, y1, x2, y2, ...}` and the cost in cells, nothing when no path joins the cells. `options` as in `path.find`.",
		 .params = {entityId, {"from_x", Integer}, {"from_y", Integer}, {"to_x", Integer}, {"to_y", Integer}, {"mode", Any, true}, {"options", Table, true}},
		 .returns = {{"cells", Table}, {"cost", Number}}},
		{.table = "path", .name = "poll", .function = guarded<luaPathPoll>,
		 .description = "State of a request: `pending`, `found`, `not_found` or `unknown` (released or never made).",
		 .params = {entityId, {"request", Integer}}, .returns = {{"status", String}}},
		{.table = "path", .name = "get", .function = guarded<luaPathGet>,
		 .description = "Path of a found request: the cells as `{x1, y1, x2, y2, ...}` (start and goal included) and the cost in cells; nothing otherwise.",
		 .params = {entityId, {"request", Integer}}, .returns = {{"cells", Table}, {"cost", Number}}},
		{.table = "path", .name = "release", .function = guarded<luaPathRelease>,
		 .description = "Forget a request, pending or finished.", .params = {entityId, {"request", Integer}}},
		{.table = "path", .name = "is_valid", .function = guarded<luaPathIsValid>,
		 .description = "Whether every step of a found path still exists (false after a road of the path was bulldozed), from its `from_cell`-th cell (1 for the whole path).",
		 .params = {entityId, {"request", Integer}, {"from_cell", Integer, true}}, .returns = {{"valid", Boolean}}},
		{.table = "path", .name = "get_edge_cost", .function = guarded<luaPathGetEdgeCost>,
		 .description = "Cost, in cells, of the move between two neighbouring cells; nothing when the move does not exist.",
		 .params = {entityId, {"from_x", Integer}, {"from_y", Integer}, {"to_x", Integer}, {"to_y", Integer}},
		 .returns = {{"cost", Number}}},
		{.table = "path", .name = "is_walkable", .function = guarded<luaPathIsWalkable>,
		 .description = "Whether a cell is a node of the graph.",
		 .params = {entityId, {"cell_x", Integer}, {"cell_y", Integer}}, .returns = {{"walkable", Boolean}}},
		{.table = "path", .name = "get_version", .function = guarded<luaPathGetVersion>,
		 .description = "Counter that grows each time the graph changes (a road built or bulldozed): compare it to know when to search again.",
		 .params = {entityId}, .returns = {{"version", Integer}}},
		{.table = "path", .name = "set_budget", .function = guarded<luaPathSetBudget>,
		 .description = "Node expansions the scene spends on path requests each frame (4000 by default).",
		 .params = {{"nodes", Integer}}},
		{.table = "path", .name = "set_debug", .function = guarded<luaPathSetDebug>,
		 .description = "Show or hide the navigation overlay over the scene: the graph of every tilemap (green two-way moves, orange one-way moves with an arrow) and the routes given to `path.show_route`. Drawn in the editor's Play view and in the game.",
		 .params = {{"visible", Boolean}}},
		{.table = "path", .name = "get_debug", .function = guarded<luaPathGetDebug>,
		 .description = "Whether the navigation overlay is shown, by a script or by the editor.",
		 .returns = {{"visible", Boolean}}},
		{.table = "path", .name = "show_route", .function = guarded<luaPathShowRoute>,
		 .description = "Give the overlay a route to draw over the tilemap, from its first cell to its last, in a colour (components 0 to 1, white by default): `route_id` names it (a vehicle), a new route with the same id replaces the old one and no cells removes it. Cells are `{x1, y1, x2, y2, ...}` as `path.get` returns them.",
		 .params = {entityId, {"route_id", Integer}, {"cells", Table, true}, {"r", Number, true}, {"g", Number, true}, {"b", Number, true}}},
		{.table = "path", .name = "clear_routes", .function = guarded<luaPathClearRoutes>,
		 .description = "Remove every route given to `path.show_route` for the tilemap.",
		 .params = {entityId}},
		{.table = "walk", .name = "find_path", .function = guarded<luaWalkFindPath>,
		 .description = "Shortest path across the `WalkArea` of an entity between two world points (each moved onto the floor when outside): the corners as `{x1, y1, x2, y2, ...}`, start and goal included; nothing when they lie on floors that do not touch.",
		 .params = {entityId, {"from_x", Number}, {"from_y", Number}, {"to_x", Number}, {"to_y", Number}},
		 .returns = {{"points", Table}}},
		{.table = "walk", .name = "is_inside", .function = guarded<luaWalkIsInside>,
		 .description = "Whether a world point is on the floor of the `WalkArea` of an entity (outside its holes).",
		 .params = {entityId, {"x", Number}, {"y", Number}}, .returns = {{"inside", Boolean}}},
		{.table = "walk", .name = "get_closest_point", .function = guarded<luaWalkGetClosestPoint>,
		 .description = "Point of the floor of the `WalkArea` nearest to a world point (the point itself when on the floor); nothing when the area has no floor.",
		 .params = {entityId, {"x", Number}, {"y", Number}}, .returns = {{"x", Number}, {"y", Number}}},
		{.table = "walk", .name = "get_scale_at", .function = guarded<luaWalkGetScaleAt>,
		 .description = "Scale by depth the `WalkArea` gives to an actor standing at a world point (1 when the area does not scale).",
		 .params = {entityId, {"x", Number}, {"y", Number}}, .returns = {{"scale", Number}}},
		{.table = "walk", .name = "go_to", .function = guarded<luaWalkGoTo>,
		 .description = "Send a `WalkAgent` to a world point of its area (moved onto the floor when outside): the path is found at once and walked over the next frames; false when no path joins them, the agent then stands still.",
		 .params = {entityId, {"x", Number}, {"y", Number}}, .returns = {{"found", Boolean}}},
		{.table = "walk", .name = "stop", .function = guarded<luaWalkStop>,
		 .description = "Stop a `WalkAgent` where it stands.", .params = {entityId}},
		{.table = "walk", .name = "is_moving", .function = guarded<luaWalkIsMoving>,
		 .description = "Whether a `WalkAgent` still has a path to walk.",
		 .params = {entityId}, .returns = {{"moving", Boolean}}},
		{.table = "walk", .name = "get_target", .function = guarded<luaWalkGetTarget>,
		 .description = "World point a walking `WalkAgent` goes to; nothing when it stands.",
		 .params = {entityId}, .returns = {{"x", Number}, {"y", Number}}},
		{.table = "walk", .name = "set_speed", .function = guarded<luaWalkSetSpeed>,
		 .description = "Walking speed of a `WalkAgent`, in world units per second at a scale of 1.",
		 .params = {entityId, {"speed", Number}}},
		{.table = "walk", .name = "set_area", .function = guarded<luaWalkSetArea>,
		 .description = "Put a `WalkAgent` on the `WalkArea` of another entity (it stops); false when that entity has no area.",
		 .params = {entityId, {"area", Integer}}, .returns = {{"done", Boolean}}},
		{.table = "nav", .name = "find_path", .function = guarded<luaNavFindPath>,
		 .description = "Shortest path on the `NavMeshVolume` of an entity between two world points (each moved onto the mesh), links included: the corners as `{x1, y1, z1, x2, y2, z2, ...}`, start and goal included; nothing when a point is off the mesh or no path joins them. On a mesh of walk areas the points are (x, y) of the plane, z 0.",
		 .params = {entityId, {"from_x", Number}, {"from_y", Number}, {"from_z", Number}, {"to_x", Number}, {"to_y", Number}, {"to_z", Number}},
		 .returns = {{"points", Table}}},
		{.table = "nav", .name = "get_closest_point", .function = guarded<luaNavGetClosestPoint>,
		 .description = "Point of the navigation mesh of a `NavMeshVolume` nearest to a world point, within 2 units; nothing when the mesh is farther.",
		 .params = {entityId, {"x", Number}, {"y", Number}, {"z", Number}},
		 .returns = {{"x", Number}, {"y", Number}, {"z", Number}}},
		{.table = "nav", .name = "bake", .function = guarded<luaNavBake>,
		 .description = "Bake the navigation mesh of a `NavMeshVolume` again from the static geometry inside its box (a level built at run time); false when no floor was found, the previous mesh is then kept.",
		 .params = {entityId}, .returns = {{"done", Boolean}}},
		{.table = "nav", .name = "go_to", .function = guarded<luaNavGoTo>,
		 .description = "Send a `NavAgent` to a world point: the path is found at the next tick and walked around the walls and the other agents; false when the entity has no agent.",
		 .params = {entityId, {"x", Number}, {"y", Number}, {"z", Number}}, .returns = {{"sent", Boolean}}},
		{.table = "nav", .name = "stop", .function = guarded<luaNavStop>,
		 .description = "Stop a `NavAgent` where it stands.", .params = {entityId}},
		{.table = "nav", .name = "is_moving", .function = guarded<luaNavIsMoving>,
		 .description = "Whether a `NavAgent` still has a path to walk, or a goal waiting for its path.",
		 .params = {entityId}, .returns = {{"moving", Boolean}}},
		{.table = "nav", .name = "get_target", .function = guarded<luaNavGetTarget>,
		 .description = "World point a walking `NavAgent` goes to; nothing when it stands.",
		 .params = {entityId}, .returns = {{"x", Number}, {"y", Number}, {"z", Number}}},
		{.table = "nav", .name = "set_speed", .function = guarded<luaNavSetSpeed>,
		 .description = "Highest speed of a `NavAgent`, in world units per second.",
		 .params = {entityId, {"speed", Number}}},
		{.table = "steer", .name = "set_target", .function = guarded<luaSteerSetTarget>,
		 .description = "Entity a `SteeringAgent` seeks, flees, reaches, pursues or evades; false when the entity has no agent or the target does not exist.",
		 .params = {entityId, {"target", Entity}}, .returns = {{"done", Boolean}}},
		{.table = "steer", .name = "set_target_point", .function = guarded<luaSteerSetTargetPoint>,
		 .description = "World point a `SteeringAgent` seeks, flees or reaches, in place of a target entity; false when the entity has no agent.",
		 .params = {entityId, {"x", Number}, {"y", Number}, {"z", Number}}, .returns = {{"done", Boolean}}},
		{.table = "steer", .name = "set_weight", .function = guarded<luaSteerSetWeight>,
		 .description = "Weight of a behaviour of a `SteeringAgent` (`seek`, `flee`, `arrive`, `pursue`, `evade`, `wander`, `separation`, `alignment`, `cohesion`, `avoidance`, `formation`), 0 to leave it out; false for an unknown behaviour or an entity without agent.",
		 .params = {entityId, {"behaviour", String}, {"weight", Number}}, .returns = {{"done", Boolean}}},
		{.table = "steer", .name = "get_weight", .function = guarded<luaSteerGetWeight>,
		 .description = "Weight of a behaviour of a `SteeringAgent`; nothing for an unknown behaviour or an entity without agent.",
		 .params = {entityId, {"behaviour", String}}, .returns = {{"weight", Number}}},
		{.table = "steer", .name = "get_velocity", .function = guarded<luaSteerGetVelocity>,
		 .description = "Velocity of a `SteeringAgent` at the last tick, in world units per second; nothing without agent.",
		 .params = {entityId}, .returns = {{"x", Number}, {"y", Number}, {"z", Number}}},
		{.table = "steer", .name = "set_max_speed", .function = guarded<luaSteerSetMaxSpeed>,
		 .description = "Highest speed of a `SteeringAgent`, in world units per second.",
		 .params = {entityId, {"speed", Number}}},
		{.table = "steer", .name = "set_leader", .function = guarded<luaSteerSetLeader>,
		 .description = "Put a `SteeringAgent` in the formation of a leader, at a slot in the frame of the leader (its weight `formation` must be above 0); false when the leader does not exist.",
		 .params = {entityId, {"leader", Entity}, {"x", Number}, {"y", Number}, {"z", Number}}, .returns = {{"done", Boolean}}},
		{.table = "bt", .name = "set_value", .function = guarded<luaBtSetValue>,
		 .description = "Write a value on the blackboard of a `BehaviourTreeAgent` (a boolean, a number, a string, a table `{x, y, z}`; an entity for a key holding one); false when the key holds another kind or the entity has no agent.",
		 .params = {entityId, {"key", String}, {"value", Any}}, .returns = {{"done", Boolean}}},
		{.table = "bt", .name = "get_value", .function = guarded<luaBtGetValue>,
		 .description = "A value of the blackboard of a `BehaviourTreeAgent`, a vector as a table `{x, y, z}`; nothing when the key holds nothing.",
		 .params = {entityId, {"key", String}}, .returns = {{"value", Any}}},
		{.table = "bt", .name = "get_status", .function = guarded<luaBtGetStatus>,
		 .description = "What the tree of a `BehaviourTreeAgent` returned at the last tick: `idle`, `running`, `success` or `failure`.",
		 .params = {entityId}, .returns = {{"status", String}}},
		{.table = "bt", .name = "restart", .function = guarded<luaBtRestart>,
		 .description = "Stop the tree of a `BehaviourTreeAgent` and start it again from the root at the next tick, its blackboard back to its first values.",
		 .params = {entityId}},
		{.table = "bt", .name = "set_tree", .function = guarded<luaBtSetTree>,
		 .description = "Run another `.owlbt` tree on a `BehaviourTreeAgent` from the next tick; false when the entity has no agent.",
		 .params = {entityId, {"tree", String}}, .returns = {{"done", Boolean}}},
	};
	// clang-format on
	ioBindings.insert(ioBindings.end(), std::make_move_iterator(bindings.begin()),
					  std::make_move_iterator(bindings.end()));
}
OWL_DIAG_POP

}// namespace owl::script
