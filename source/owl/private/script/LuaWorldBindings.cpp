/**
 * @file LuaWorldBindings.cpp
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
auto luaDoorActivate(lua_State* iState) -> int {
	const auto* activeScene = getBoundScene(iState);
	if (activeScene == nullptr)
		return 0;
	const auto entity = entityAt(iState, 1).value_or(scene::Entity{});
	if (!entity || !entity.hasComponent<scene::component::RaycastDoor>())
		return 0;
	auto& door = entity.getComponent<scene::component::RaycastDoor>();
	if (door.state == scene::component::RaycastDoor::State::Idle)
		door.state = scene::component::RaycastDoor::State::Opening;
	return 0;
}

auto luaDoorClose(lua_State* iState) -> int {
	const auto* activeScene = getBoundScene(iState);
	if (activeScene == nullptr)
		return 0;
	const auto entity = entityAt(iState, 1).value_or(scene::Entity{});
	if (!entity || !entity.hasComponent<scene::component::RaycastDoor>())
		return 0;
	auto& door = entity.getComponent<scene::component::RaycastDoor>();
	if (door.state == scene::component::RaycastDoor::State::Open ||
		door.state == scene::component::RaycastDoor::State::Opening) {
		door.state = scene::component::RaycastDoor::State::Closing;
		door.holdTimer = 0.f;
	}
	return 0;
}

auto luaDoorIsOpen(lua_State* iState) -> int {
	const auto* activeScene = getBoundScene(iState);
	if (activeScene == nullptr) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	const auto entity = entityAt(iState, 1).value_or(scene::Entity{});
	if (!entity || !entity.hasComponent<scene::component::RaycastDoor>()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	const auto& door = entity.getComponent<scene::component::RaycastDoor>();
	lua_pushboolean(iState, door.state == scene::component::RaycastDoor::State::Open ? 1 : 0);
	return 1;
}

auto luaDoorGetState(lua_State* iState) -> int {
	const auto* activeScene = getBoundScene(iState);
	const char* defaultState = "idle";
	if (activeScene == nullptr) {
		lua_pushstring(iState, defaultState);
		return 1;
	}
	const auto entity = entityAt(iState, 1).value_or(scene::Entity{});
	if (!entity || !entity.hasComponent<scene::component::RaycastDoor>()) {
		lua_pushstring(iState, defaultState);
		return 1;
	}
	const auto& door = entity.getComponent<scene::component::RaycastDoor>();
	switch (door.state) {
		case scene::component::RaycastDoor::State::Idle:
			lua_pushstring(iState, "idle");
			break;
		case scene::component::RaycastDoor::State::Opening:
			lua_pushstring(iState, "opening");
			break;
		case scene::component::RaycastDoor::State::Open:
			lua_pushstring(iState, "open");
			break;
		case scene::component::RaycastDoor::State::Closing:
			lua_pushstring(iState, "closing");
			break;
	}
	return 1;
}

auto luaPushwallActivate(lua_State* iState) -> int {
	const auto* activeScene = getBoundScene(iState);
	if (activeScene == nullptr)
		return 0;
	const auto entity = entityAt(iState, 1).value_or(scene::Entity{});
	if (!entity || !entity.hasComponent<scene::component::RaycastPushWall>())
		return 0;
	auto& push = entity.getComponent<scene::component::RaycastPushWall>();
	if (push.state == scene::component::RaycastPushWall::State::Idle)
		push.state = scene::component::RaycastPushWall::State::Moving;
	return 0;
}

auto luaPushwallHasMoved(lua_State* iState) -> int {
	const auto* activeScene = getBoundScene(iState);
	if (activeScene == nullptr) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	const auto entity = entityAt(iState, 1).value_or(scene::Entity{});
	if (!entity || !entity.hasComponent<scene::component::RaycastPushWall>()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	const auto& push = entity.getComponent<scene::component::RaycastPushWall>();
	lua_pushboolean(iState, push.state == scene::component::RaycastPushWall::State::Final ? 1 : 0);
	return 1;
}

auto luaPushwallGetState(lua_State* iState) -> int {
	const auto* activeScene = getBoundScene(iState);
	const char* defaultState = "idle";
	if (activeScene == nullptr) {
		lua_pushstring(iState, defaultState);
		return 1;
	}
	const auto entity = entityAt(iState, 1).value_or(scene::Entity{});
	if (!entity || !entity.hasComponent<scene::component::RaycastPushWall>()) {
		lua_pushstring(iState, defaultState);
		return 1;
	}
	const auto& push = entity.getComponent<scene::component::RaycastPushWall>();
	switch (push.state) {
		case scene::component::RaycastPushWall::State::Idle:
			lua_pushstring(iState, "idle");
			break;
		case scene::component::RaycastPushWall::State::Moving:
			lua_pushstring(iState, "moving");
			break;
		case scene::component::RaycastPushWall::State::Final:
			lua_pushstring(iState, "final");
			break;
	}
	return 1;
}

template<typename Action>
auto withTrigger(lua_State* iState, Action&& iAction) -> int {
	const auto* activeScene = getBoundScene(iState);
	if (activeScene == nullptr)
		return 0;
	if (const auto entity = entityAt(iState, 1).value_or(scene::Entity{});
		entity && entity.hasComponent<scene::component::Trigger>())
		std::forward<Action>(iAction)(entity.getComponent<scene::component::Trigger>().trigger);
	return 0;
}

auto luaTriggerStartTimer(lua_State* iState) -> int {
	return withTrigger(iState, [](scene::SceneTrigger& ioTrigger) -> void { ioTrigger.startTimer(); });
}

auto luaTriggerStopTimer(lua_State* iState) -> int {
	return withTrigger(iState, [](scene::SceneTrigger& ioTrigger) -> void { ioTrigger.stopTimer(); });
}

auto luaTriggerResetTimer(lua_State* iState) -> int {
	return withTrigger(iState, [](scene::SceneTrigger& ioTrigger) -> void { ioTrigger.resetTimer(); });
}

// The tilemap of an isometric map entity, with its world origin.
struct IsometricMap {
	scene::TilemapAsset* asset = nullptr;
	math::vec3 origin{0.f, 0.f, 0.f};
};

// The isometric map of the entity at argument 1, if it carries a loaded tilemap.
auto findIsometricMap(lua_State* iState) -> std::optional<IsometricMap> {
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::Tilemap>())
		return std::nullopt;
	auto* asset = entity->getComponent<scene::component::Tilemap>().asset.get();
	if (asset == nullptr)
		return std::nullopt;
	return IsometricMap{.asset = asset, .origin = getBoundScene(iState)->getWorldTransform(*entity).translation()};
}

auto luaIsometricPickCell(lua_State* iState) -> int {
	// The viewport mouse of the last HUD update: in Owl Nest the game is drawn inside a panel, not at the window origin.
	const auto& uiState = getBoundScene(iState)->getUiInputState();
	const auto mouse = uiState.hasMouse ? uiState.mousePosition : inputStateOf(iState).cursor;
	const auto windowX = static_cast<float>(luaL_optnumber(iState, 2, static_cast<lua_Number>(mouse.x())));
	const auto windowY = static_cast<float>(luaL_optnumber(iState, 3, static_cast<lua_Number>(mouse.y())));
	const auto map = findIsometricMap(iState);
	if (!map) {
		lua_pushnil(iState);
		return 1;
	}
	const auto camera = scene::makeRuntimeIsometricCamera(*getBoundScene(iState));
	if (const auto hit = scene::terrain::pickTerrain(*map->asset, camera, {windowX, windowY}, map->origin); hit) {
		pushInteger(iState, static_cast<int64_t>(hit->cell.x()));
		pushInteger(iState, static_cast<int64_t>(hit->cell.y()));
		return 2;
	}
	lua_pushnil(iState);
	return 1;
}

auto luaIsometricGetCell(lua_State* iState) -> int {
	const auto layer = checkInteger(iState, 2);
	const auto cellX = checkInteger(iState, 3);
	const auto cellY = checkInteger(iState, 4);
	const auto map = findIsometricMap(iState);
	if (!map || layer < 0 || cellX < 0 || cellY < 0 || static_cast<size_t>(layer) >= map->asset->layers.size()) {
		pushInteger(iState, scene::component::g_EmptyTileIndex);
		pushInteger(iState, scene::component::g_EmptyTileIndex);
		return 2;
	}
	const auto cell = map->asset->layers[static_cast<size_t>(layer)].getCell(static_cast<uint32_t>(cellX),
																			 static_cast<uint32_t>(cellY));
	pushInteger(iState, cell.terrain);
	pushInteger(iState, cell.overlay);
	return 2;
}

auto luaIsometricSetCell(lua_State* iState) -> int {
	const auto layer = checkInteger(iState, 2);
	const auto cellX = checkInteger(iState, 3);
	const auto cellY = checkInteger(iState, 4);
	const auto terrain = checkInteger(iState, 5);
	const auto overlay = checkInteger(iState, 6);
	const auto map = findIsometricMap(iState);
	bool done = false;
	if (map && layer >= 0 && cellX >= 0 && cellY >= 0 && static_cast<size_t>(layer) < map->asset->layers.size()) {
		auto& tiles = map->asset->layers[static_cast<size_t>(layer)];
		const auto x = static_cast<uint32_t>(cellX);
		const auto y = static_cast<uint32_t>(cellY);
		auto cell = tiles.getCell(x, y);
		cell.terrain = static_cast<int32_t>(terrain);
		cell.overlay = static_cast<int32_t>(overlay);
		done = tiles.setCell(x, y, cell);
	}
	lua_pushboolean(iState, done ? 1 : 0);
	return 1;
}

auto luaIsometricGetSize(lua_State* iState) -> int {
	const auto map = findIsometricMap(iState);
	if (!map) {
		lua_pushnil(iState);
		return 1;
	}
	pushInteger(iState, static_cast<int64_t>(map->asset->width));
	pushInteger(iState, static_cast<int64_t>(map->asset->height));
	lua_pushnumber(iState, static_cast<lua_Number>(map->asset->cellSize));
	return 3;
}

auto luaIsometricGetSlope(lua_State* iState) -> int {
	const auto cellX = checkInteger(iState, 2);
	const auto cellY = checkInteger(iState, 3);
	const auto map = findIsometricMap(iState);
	const bool inside = map && cellX >= 0 && cellY >= 0;
	pushInteger(iState, inside ? map->asset->getCellSlope(static_cast<uint32_t>(cellX), static_cast<uint32_t>(cellY))
							   : scene::terrain::flatSlope);
	return 1;
}

auto luaIsometricGetHeight(lua_State* iState) -> int {
	const auto worldX = static_cast<float>(luaL_checknumber(iState, 2));
	const auto worldY = static_cast<float>(luaL_checknumber(iState, 3));
	const auto map = findIsometricMap(iState);
	if (!map) {
		lua_pushnumber(iState, 0);
		return 1;
	}
	const float top =
			map->origin.z() + static_cast<float>(map->asset->getMaxCornerHeight()) * scene::terrain::heightStep + 1.f;
	const auto hit = scene::terrain::pickTerrain(*map->asset, map->origin, {worldX, worldY, top}, {0.f, 0.f, -1.f});
	lua_pushnumber(iState, static_cast<lua_Number>(hit ? hit->point.z() : map->origin.z()));
	return 1;
}

auto luaTilemapSetAsset(lua_State* iState) -> int {
	const std::string path = data::assets::toAssetPath(luaL_checkstring(iState, 2));
	const auto entity = findEntity(iState);
	lua_pushboolean(iState, entity && getBoundScene(iState)->setTilemapAsset(*entity, path) ? 1 : 0);
	return 1;
}

auto luaTilemapGetAsset(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::Tilemap>())
		return 0;
	lua_pushstring(iState, entity->getComponent<scene::component::Tilemap>().tilemapPath.generic_string().c_str());
	return 1;
}

auto luaTilemapGenerate(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::Tilemap>() ||
		entity->getComponent<scene::component::Tilemap>().asset == nullptr) {
		lua_pushnil(iState);
		lua_pushstring(iState, "the entity has no tilemap");
		return 2;
	}
	const std::string path = data::assets::toAssetPath(luaL_checkstring(iState, 2));
	const auto toCell = [iState](const int iIndex) -> uint32_t {
		return static_cast<uint32_t>(std::max<int64_t>(luaL_optinteger(iState, iIndex, 0), 0));
	};
	const scene::TilemapGenerator generator{.graphPath = path,
											.seed = static_cast<uint64_t>(checkInteger(iState, 3)),
											.layer = toCell(4),
											.origin = {toCell(5), toCell(6)},
											.size = {toCell(7), toCell(8)}};
	const auto graph = scene::pcg::loadGraphAsset(path);
	if (!graph) {
		lua_pushnil(iState);
		lua_pushstring(iState, std::format("the graph '{}' cannot be read", path).c_str());
		return 2;
	}
	auto& asset = *entity->getComponent<scene::component::Tilemap>().asset;
	const auto changed = scene::pcg::generateTilemap(*graph, asset, generator);
	if (!changed) {
		lua_pushnil(iState);
		lua_pushstring(iState, std::format("the graph '{}' generates nothing on this region", path).c_str());
		return 2;
	}
	if (*changed > 0)
		physics::PhysicCommand::rebuildTilemapBody(*entity);
	pushInteger(iState, *changed);
	return 1;
}

// The isometric layer of the render stack, if the game has one.
auto findIsometricLayer(lua_State* iState) -> renderer::RendererIsometricLayer* {
	auto* renderer = rendererOf(iState);
	if (renderer == nullptr)
		return nullptr;
	for (const auto& layer: renderer->getRenderStack().getLayers())
		if (auto* isometric = dynamic_cast<renderer::RendererIsometricLayer*>(layer.get()); isometric != nullptr)
			return isometric;
	return nullptr;
}

auto luaIsometricSetZoom(lua_State* iState) -> int {
	const auto level = checkInteger(iState, 1);
	auto* layer = findIsometricLayer(iState);
	if (layer == nullptr)
		return 0;
	layer->setZoomLevel(static_cast<int32_t>(std::clamp<int64_t>(level, renderer::IsometricCamera::minZoomLevel,
																 renderer::IsometricCamera::maxZoomLevel)));
	pushInteger(iState, layer->getZoomLevel());
	return 1;
}

auto luaIsometricGetZoom(lua_State* iState) -> int {
	const auto* layer = findIsometricLayer(iState);
	if (layer == nullptr)
		return 0;
	pushInteger(iState, layer->getZoomLevel());
	return 1;
}

// The voxel world of the entity at argument 1, if it carries one.
auto findVoxelWorld(lua_State* iState) -> scene::component::VoxelWorld* {
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::VoxelWorld>())
		return nullptr;
	return &entity->getComponent<scene::component::VoxelWorld>();
}

// The voxel player of the entity at argument 1, if it carries one.
auto findVoxelPlayer(lua_State* iState) -> scene::component::VoxelPlayer* {
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::VoxelPlayer>())
		return nullptr;
	return &entity->getComponent<scene::component::VoxelPlayer>();
}

// The block position at arguments `iIndex` to `iIndex + 2`.
auto checkBlockPosition(lua_State* iState, const int iIndex) -> math::vec3i {
	return {static_cast<int32_t>(checkInteger(iState, iIndex)), static_cast<int32_t>(checkInteger(iState, iIndex + 1)),
			static_cast<int32_t>(checkInteger(iState, iIndex + 2))};
}

auto luaVoxelGetBlock(lua_State* iState) -> int {
	const auto block = checkBlockPosition(iState, 2);
	const auto* voxels = findVoxelWorld(iState);
	pushInteger(iState, voxels != nullptr ? voxels->world.getBlock(block) : data::voxel::g_AirBlock);
	return 1;
}

auto luaVoxelSetBlock(lua_State* iState) -> int {
	const auto block = checkBlockPosition(iState, 2);
	const auto id = checkInteger(iState, 5);
	auto* voxels = findVoxelWorld(iState);
	const bool known = voxels != nullptr && id >= 0 && static_cast<size_t>(id) < voxels->registry.count();
	lua_pushboolean(iState, known && voxels->editBlock(block, static_cast<data::voxel::BlockId>(id)) ? 1 : 0);
	return 1;
}

auto luaVoxelGetBlockName(lua_State* iState) -> int {
	const auto id = checkInteger(iState, 2);
	const auto* voxels = findVoxelWorld(iState);
	if (voxels == nullptr || id <= 0 || static_cast<size_t>(id) >= voxels->registry.count())
		return 0;
	lua_pushstring(iState, voxels->registry.get(static_cast<data::voxel::BlockId>(id)).name.c_str());
	return 1;
}

auto luaVoxelFindBlock(lua_State* iState) -> int {
	const std::string_view name = luaL_checkstring(iState, 2);
	const auto* voxels = findVoxelWorld(iState);
	pushInteger(iState, voxels != nullptr ? voxels->registry.findByName(name).value_or(data::voxel::g_AirBlock)
										  : data::voxel::g_AirBlock);
	return 1;
}

auto luaVoxelGetTarget(lua_State* iState) -> int {
	const auto* player = findVoxelPlayer(iState);
	if (player == nullptr || !player->hasTarget)
		return 0;
	for (const auto& vector: {player->targetBlock, player->targetNormal})
		for (const auto value: {vector.x(), vector.y(), vector.z()}) pushInteger(iState, value);
	return 6;
}

auto luaVoxelGetPlaceBlock(lua_State* iState) -> int {
	const auto* player = findVoxelPlayer(iState);
	if (player == nullptr)
		return 0;
	pushInteger(iState, player->placeBlock);
	return 1;
}

auto luaVoxelSetPlaceBlock(lua_State* iState) -> int {
	const auto id = checkInteger(iState, 2);
	auto* player = findVoxelPlayer(iState);
	const bool valid = player != nullptr && id >= 0 && id <= 0xFFFF;
	if (valid)
		player->placeBlock = static_cast<data::voxel::BlockId>(id);
	lua_pushboolean(iState, valid ? 1 : 0);
	return 1;
}

using enum LuaType;

}// namespace

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wmissing-designated-field-initializers")
OWL_DIAG_DISABLE_GCC("-Wmissing-field-initializers")
void appendWorldBindings(std::vector<LuaBinding>& ioBindings) {
	const LuaValue entityId{.name = "entity_id", .type = Entity};
	// clang-format off
	std::vector<LuaBinding> bindings{
		{.table = "trigger", .name = "start_timer", .function = guarded<luaTriggerStartTimer>,
		 .description = "Start or restart a Timer trigger.", .params = {entityId}},
		{.table = "trigger", .name = "stop_timer", .function = guarded<luaTriggerStopTimer>,
		 .description = "Stop a Timer trigger.", .params = {entityId}},
		{.table = "trigger", .name = "reset_timer", .function = guarded<luaTriggerResetTimer>,
		 .description = "Reset the elapsed time of a Timer trigger to 0.", .params = {entityId}},
		{.table = "door", .name = "activate", .function = guarded<luaDoorActivate>,
		 .description = "Open a closed raycast door.", .params = {entityId}},
		{.table = "door", .name = "close", .function = guarded<luaDoorClose>,
		 .description = "Close an open or opening raycast door.", .params = {entityId}},
		{.table = "door", .name = "is_open", .function = guarded<luaDoorIsOpen>,
		 .description = "Whether the raycast door is fully open.", .params = {entityId}, .returns = {{"open", Boolean}}},
		{.table = "door", .name = "get_state", .function = guarded<luaDoorGetState>,
		 .description = "State of the raycast door: `idle`, `opening`, `open` or `closing`.",
		 .params = {entityId}, .returns = {{"state", String}}},
		{.table = "pushwall", .name = "activate", .function = guarded<luaPushwallActivate>,
		 .description = "Start pushing an idle raycast push-wall.", .params = {entityId}},
		{.table = "pushwall", .name = "has_moved", .function = guarded<luaPushwallHasMoved>,
		 .description = "Whether the push-wall reached its final position.",
		 .params = {entityId}, .returns = {{"moved", Boolean}}},
		{.table = "pushwall", .name = "get_state", .function = guarded<luaPushwallGetState>,
		 .description = "State of the push-wall: `idle`, `moving` or `final`.",
		 .params = {entityId}, .returns = {{"state", String}}},
		{.table = "isometric", .name = "pick_cell", .function = guarded<luaIsometricPickCell>,
		 .description = "Terrain cell under a viewport pixel (the mouse by default), slope-aware; nothing when it is off the map.",
		 .params = {entityId, {"x", Number, true}, {"y", Number, true}}, .returns = {{"cell_x", Integer}, {"cell_y", Integer}}},
		{.table = "isometric", .name = "get_cell", .function = guarded<luaIsometricGetCell>,
		 .description = "Deprecated, use `tilemap.get_cell`: terrain and overlay tile of a cell of a layer of the tilemap.",
		 .params = {entityId, {"layer", Integer}, {"cell_x", Integer}, {"cell_y", Integer}},
		 .returns = {{"terrain", Integer}, {"overlay", Integer}}},
		{.table = "isometric", .name = "set_cell", .function = guarded<luaIsometricSetCell>,
		 .description = "Deprecated, use `tilemap.set_cell`: set the terrain and overlay tile of a cell of a layer.",
		 .params = {entityId, {"layer", Integer}, {"cell_x", Integer}, {"cell_y", Integer}, {"terrain", Integer}, {"overlay", Integer}},
		 .returns = {{"done", Boolean}}},
		{.table = "isometric", .name = "get_size", .function = guarded<luaIsometricGetSize>,
		 .description = "Deprecated, use `tilemap.get_size`: grid size of the tilemap of an entity and world size of a cell.",
		 .params = {entityId}, .returns = {{"width", Integer}, {"height", Integer}, {"cell_size", Number}}},
		{.table = "isometric", .name = "get_slope", .function = guarded<luaIsometricGetSlope>,
		 .description = "Slope of a cell, from its corner heights (0 is flat, 1 to 18 are the other slopes of the tileset).",
		 .params = {entityId, {"cell_x", Integer}, {"cell_y", Integer}}, .returns = {{"slope", Integer}}},
		{.table = "isometric", .name = "get_height", .function = guarded<luaIsometricGetHeight>,
		 .description = "World height of the terrain surface at a world position (the map's own height outside the map).",
		 .params = {entityId, {"x", Number}, {"y", Number}}, .returns = {{"z", Number}}},
		{.table = "isometric", .name = "set_sprite_frame", .function = guarded<luaIsometricSetSpriteFrame>,
		 .description = "Deprecated, use `entity.set_sprite_frame`: show one frame of the sheet of an `AnimatedSpriteRenderer`.",
		 .params = {entityId, {"frame", Integer}}, .returns = {{"done", Boolean}}},
		{.table = "isometric", .name = "get_sprite_frame", .function = guarded<luaIsometricGetSpriteFrame>,
		 .description = "Deprecated, use `entity.get_sprite_frame`: frame an `AnimatedSpriteRenderer` shows now.",
		 .params = {entityId}, .returns = {{"frame", Integer}}},
		{.table = "isometric", .name = "set_zoom", .function = guarded<luaIsometricSetZoom>,
		 .description = "Set the zoom level of the isometric layer (0 is one texel per pixel, each level doubles the scale, negative levels zoom out), clamped to the range of the layer, until the level changes; the level applied, nothing when the game has no isometric layer.",
		 .params = {{"level", Integer}}, .returns = {{"level", Integer}}},
		{.table = "isometric", .name = "get_zoom", .function = guarded<luaIsometricGetZoom>,
		 .description = "Zoom level of the isometric layer (the `Zoom` of the scene until `isometric.set_zoom`); nothing when the game has no isometric layer.",
		 .returns = {{"level", Integer}}},
		{.table = "tilemap", .name = "get_cell", .function = guarded<luaIsometricGetCell>,
		 .description = "Terrain and overlay tile of a cell of a layer of the tilemap (layers from 0, -1 for none or outside).",
		 .params = {entityId, {"layer", Integer}, {"cell_x", Integer}, {"cell_y", Integer}},
		 .returns = {{"terrain", Integer}, {"overlay", Integer}}},
		{.table = "tilemap", .name = "set_cell", .function = guarded<luaIsometricSetCell>,
		 .description = "Set the terrain and overlay tile of a cell of a layer (-1 for none), without undo; false outside the grid or when the cell already held them.",
		 .params = {entityId, {"layer", Integer}, {"cell_x", Integer}, {"cell_y", Integer}, {"terrain", Integer}, {"overlay", Integer}},
		 .returns = {{"done", Boolean}}},
		{.table = "tilemap", .name = "get_size", .function = guarded<luaIsometricGetSize>,
		 .description = "Grid size of the tilemap of an entity, in cells, and the world size of a cell; nothing when the entity has no tilemap.",
		 .params = {entityId}, .returns = {{"width", Integer}, {"height", Integer}, {"cell_size", Number}}},
		{.table = "tilemap", .name = "set_asset", .function = guarded<luaTilemapSetAsset>,
		 .description = "Show another `.owltilemap` (a path relative to the project) in the `Tilemap` of an entity: its colliders and its navigation graph follow, so one scene plays every level; false, and the tilemap kept, when the entity has no tilemap or the file cannot be loaded.",
		 .params = {entityId, {"path", String}}, .returns = {{"done", Boolean}}},
		{.table = "tilemap", .name = "generate", .function = guarded<luaTilemapGenerate>,
		 .description = "Fill a region of a layer of the tilemap of an entity from a procedural generation graph (`.owlpcg`, a path relative to the project): the same seed always gives the same tiles, and the colliders and the navigation graph follow. The region starts at (x, y) and spans width by height cells, the whole grid by default, and a save keeps the tiles. The number of cells changed; nil and why when the entity has no tilemap, the graph cannot be read or the region is empty.",
		 .params = {entityId, {"graph", String}, {"seed", Integer}, {"layer", Integer, true}, {"x", Integer, true},
					{"y", Integer, true}, {"width", Integer, true}, {"height", Integer, true}},
		 .returns = {{"changed", Integer}}},
		{.table = "tilemap", .name = "get_asset", .function = guarded<luaTilemapGetAsset>,
		 .description = "Path of the `.owltilemap` the `Tilemap` of an entity shows (empty for a map stored in the scene); nothing when the entity has no tilemap.",
		 .params = {entityId}, .returns = {{"path", String}}},
		{.table = "voxel", .name = "get_block", .function = guarded<luaVoxelGetBlock>,
		 .description = "Block id at a block position of the `VoxelWorld` of an entity (0 is air, also where no chunk is loaded).",
		 .params = {entityId, {"x", Integer}, {"y", Integer}, {"z", Integer}}, .returns = {{"block", Integer}}},
		{.table = "voxel", .name = "set_block", .function = guarded<luaVoxelSetBlock>,
		 .description = "Write a block id (0 breaks the block) at a block position and re-mesh around it; false when the entity has no voxel world, the id is not one of its blocks or, in a procedural world, the chunk is not streamed in. The edit is kept by a save.",
		 .params = {entityId, {"x", Integer}, {"y", Integer}, {"z", Integer}, {"block", Integer}},
		 .returns = {{"done", Boolean}}},
		{.table = "voxel", .name = "get_block_name", .function = guarded<luaVoxelGetBlockName>,
		 .description = "Name of a block id of the palette of a voxel world; nothing for air or an unknown id.",
		 .params = {entityId, {"block", Integer}}, .returns = {{"name", String}}},
		{.table = "voxel", .name = "find_block", .function = guarded<luaVoxelFindBlock>,
		 .description = "Block id of a name of the palette of a voxel world (0 when it has none).",
		 .params = {entityId, {"name", String}}, .returns = {{"block", Integer}}},
		{.table = "voxel", .name = "get_target", .function = guarded<luaVoxelGetTarget>,
		 .description = "Block a `VoxelPlayer` aims at, within its reach, and the normal of the face it looks at (a block is placed at the position plus the normal); nothing when it aims at no block.",
		 .params = {entityId},
		 .returns = {{"x", Integer}, {"y", Integer}, {"z", Integer}, {"normal_x", Integer}, {"normal_y", Integer}, {"normal_z", Integer}}},
		{.table = "voxel", .name = "get_place_block", .function = guarded<luaVoxelGetPlaceBlock>,
		 .description = "Block id a `VoxelPlayer` places; nothing when the entity has no voxel player.",
		 .params = {entityId}, .returns = {{"block", Integer}}},
		{.table = "voxel", .name = "set_place_block", .function = guarded<luaVoxelSetPlaceBlock>,
		 .description = "Choose the block id a `VoxelPlayer` places (a hotbar slot), 0 for none (an empty slot); false when the entity has no voxel player or the id is not a block.",
		 .params = {entityId, {"block", Integer}}, .returns = {{"done", Boolean}}},
	};
	// clang-format on
	ioBindings.insert(ioBindings.end(), std::make_move_iterator(bindings.begin()),
					  std::make_move_iterator(bindings.end()));
}
OWL_DIAG_POP

}// namespace owl::script
