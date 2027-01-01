/**
 * @file LuaBindings.cpp
 * @author Silmaen
 * @date 09/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "LuaBindings.h"

#include "BoundFields.h"
#include "EntityHandle.h"
#include "LuaBindingGroups.h"
#include "LuaBindingHelpers.h"
#include "LuaModAccess.h"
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
#include "script/LuaHostFunctions.h"
#include "script/LuaValues.h"
#include "script/ScriptEngine.h"
#include "sound/Bus.h"
#include "sound/SoundHelper.h"
#include "sound/SoundSystem.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <format>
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
using enum LuaType;

auto declareBindings() -> std::vector<LuaBinding> {
	std::vector<LuaBinding> bindings;
	appendPhysicsBindings(bindings);
	appendInputBindings(bindings);
	appendSoundBindings(bindings);
	appendMathBindings(bindings);
	appendSceneBindings(bindings);
	appendEntityBindings(bindings);
	appendUiBindings(bindings);
	appendGameStateBindings(bindings);
	appendStoreBindings(bindings);
	appendEventBindings(bindings);
	appendJobBindings(bindings);
	appendEditBindings(bindings);
	appendWorldBindings(bindings);
	appendNavigationBindings(bindings);
	appendAnimationBindings(bindings);
	appendDataBindings(bindings);
	appendNetworkBindings(bindings);
	// These tables read nothing of a scene, but the random stream, which a state without one keeps for itself.
	constexpr std::array<std::string_view, 3> pureTables{"math", "table", "log"};
	for (auto& binding: bindings) binding.inJobs = binding.inJobs || std::ranges::contains(pureTables, binding.table);
	return bindings;
}

auto typeName(const LuaType iType) -> std::string_view {
	switch (iType) {
		case Boolean:
			return "boolean";
		case Integer:
			return "integer";
		case Number:
			return "number";
		case String:
			return "string";
		case Table:
			return "table";
		case Entity:
			return "entity";
		case Any:
			return "any";
	}
	return "";
}

auto describeSignature(const LuaBinding& iBinding) -> std::string {
	std::vector<ReferenceParam> params;
	params.reserve(iBinding.params.size());
	for (const auto& param: iBinding.params)
		params.push_back({.name = param.name, .type = typeName(param.type), .optional = param.optional});
	return referenceSignature(std::format("{}.{}", iBinding.table, iBinding.name), params);
}

auto describeReturns(const LuaBinding& iBinding) -> std::string {
	std::vector<ReferenceParam> values;
	values.reserve(iBinding.returns.size());
	for (const auto& value: iBinding.returns)
		values.push_back({.name = value.name, .type = typeName(value.type), .optional = false});
	return referenceReturns(values);
}

auto describeBinding(const LuaBinding& iBinding) -> std::string {
	std::string text;
	if (!iBinding.deprecated.empty())
		text = std::format("**Deprecated:** {} ", iBinding.deprecated);
	if (iBinding.experimental)
		text += "*Experimental.* ";
	text += std::string{iBinding.description};
	if (const auto permission = getBindingPermission(iBinding.table, iBinding.name); permission)
		text += std::format(" *Mods: `{}` permission.*", data::assets::pack::getPermissionName(*permission));
	if (iBinding.inJobs)
		text += " *Also in jobs.*";
	return text;
}

}// namespace

auto referenceSignature(const std::string_view iName, const std::vector<ReferenceParam>& iParams) -> std::string {
	std::string params;
	for (const auto& param: iParams) {
		if (!params.empty())
			params += ", ";
		if (param.name == "...") {
			params += "...";
			continue;
		}
		const auto text = std::format("{}: {}", param.name, param.type);
		params += param.optional ? std::format("[{}]", text) : text;
	}
	return std::format("`{}({})`", iName, params);
}

auto referenceReturns(const std::vector<ReferenceParam>& iValues) -> std::string {
	std::string returns;
	for (const auto& value: iValues) {
		if (!returns.empty())
			returns += ", ";
		returns += std::format("`{}: {}`", value.name, value.type);
	}
	return returns;
}

auto markdownTable(const std::vector<std::array<std::string, 3>>& iRows) -> std::string {
	std::array<size_t, 3> widths{};
	for (const auto& row: iRows)
		for (size_t col = 0; col < 3; ++col) widths[col] = std::max(widths[col], row[col].size());
	const auto line = [&widths](const std::array<std::string, 3>& iRow) -> std::string {
		std::string out = "|";
		for (size_t col = 0; col < 3; ++col)
			out += " " + iRow[col] + std::string(widths[col] - iRow[col].size(), ' ') + " |";
		return out + "\n";
	};
	std::string out = line(iRows.front());
	out += "|";
	for (const auto width: widths) out += std::string(width + 2, '-') + "|";
	out += "\n";
	for (const auto& row: iRows | std::views::drop(1)) out += line(row);
	return out;
}

auto getLuaBindings() -> const std::vector<LuaBinding>& {
	static const std::vector<LuaBinding> s_bindings = declareBindings();
	return s_bindings;
}

auto getLuaTables() -> const std::vector<LuaTable>& {
	static const std::vector<LuaTable> s_tables{
			{.name = "transform", .description = "Local transform of an entity."},
			{.name = "math",
			 .description = "Random values drawn from the scene seed and elementary functions with the same bits on "
							"every target, over the Lua standard `math` table."},
			{.name = "table", .description = "Sorted iteration over the Lua standard `table` table."},
			{.name = "physics", .description = "Physics body of an entity."},
			{.name = "input",
			 .description = "Actions of the game's input map, then the raw keyboard, mouse and gamepad state."},
			{.name = "sound", .description = "Sound playback by handle, the mixer buses and the music."},
			{.name = "scene", .description = "Entities of the running level and level changes."},
			{.name = "engine", .description = "The engine running the game."},
			{.name = "time", .description = "Frame and fixed-tick time."},
			{.name = "log", .description = "Engine log."},
			{.name = "events",
			 .description = "Named messages between the scripts of a scene (scene, HUD, entity and mod scripts), "
							"their payload copied from one script to the other."},
			{.name = "jobs",
			 .description = "Long computations out of the frame: a Lua module run on a worker thread in a state of its "
							"own, plain data in and out."},
			{.name = "entity", .description = "Entity queries."},
			{.name = "ui", .description = "HUD widgets and screen transitions."},
			{.name = "gamestate", .description = "Values kept across levels and stored in saves."},
			{.name = "save", .description = "Save slots (applied after the frame)."},
			{.name = "edit",
			 .description = "In-game editing: an undo and redo history of the player's edits, snapping to a grid, an "
							"angle or a surface, and the triangle of a mesh under a pixel."},
			{.name = "settings", .description = "Game settings: defaults from `game_settings.yml`, user overrides."},
			{.name = "store",
			 .description = "The game store the game runs under: achievements, statistics, cloud files, presence and "
							"overlay; nothing happens without one."},
			{.name = "locale", .description = "Texts of the game in its languages (`localisation.yml`)."},
			{.name = "trigger", .description = "Timer triggers."},
			{.name = "door", .description = "Raycast doors."},
			{.name = "pushwall", .description = "Raycast push-walls."},
			{.name = "tilemap",
			 .description = "Cells and asset of the `Tilemap` of an entity, whatever layer draws it."},
			{.name = "isometric", .description = "Terrain picking, heights and zoom of the isometric layer."},
			{.name = "voxel",
			 .description = "Blocks of a `VoxelWorld` and the aim of a `VoxelPlayer`; its edits call "
							"`on_block_broken` and `on_block_placed`."},
			{.name = "animator",
			 .description = "State machine of the `Animator` of a skinned mesh: parameters and states."},
			{.name = "socket", .description = "Entities snapped on the sockets of a mesh or of an entity."},
			{.name = "spline", .description = "Splines sampled by distance, and the entities following them."},
			{.name = "planetmap",
			 .description = "Maps of a planet baked into textures for the HUD: heights, layers, colours."},
			{.name = "mesh",
			 .description = "Runtime meshes built from arrays of positions and indices, rewritten while the game "
							"runs, shown by the entities that name them."},
			{.name = "texture",
			 .description = "Runtime textures built from arrays of texels, rewritten while the game runs: a map "
							"drawn on a planet, a scan, a HUD picture."},
			{.name = "polyline",
			 .description = "Points, colour and width of the `Polyline` lines drawn in the world, rewritten each frame "
							"without allocating."},
			{.name = "datatable",
			 .description = "Typed records of the `.owltable` data tables, by row key and column."},
			{.name = "dialogue",
			 .description = "Conversations over the `.owldlg` dialogues: lines, choices, Lua conditions and actions."},
			{.name = "sequence",
			 .description = "Cutscenes of the `.owlseq` sequences: play, stop and seek a `SequencePlayer`."},
			{.name = "path",
			 .description = "Shortest paths over the graph a tilemap's `navigation` rules describe (roads, tracks), "
							"searched over several frames."},
			{.name = "walk",
			 .description = "Free walking on the 2D floors of the `WalkArea`s: paths around the holes, the agents "
							"walking them, the scale by depth."},
			{.name = "nav",
			 .description = "Navigation meshes of the 3D scenes: paths over the floors and the links, the agents "
							"walking them around each other."},
			{.name = "bt",
			 .description = "Behaviour trees of the `BehaviourTreeAgent`s: their blackboard, their status, the tree "
							"they run."},
			{.name = "steer",
			 .description = "Steering behaviours of the `SteeringAgent`s: targets, weights, formations, on the 2D "
							"plane, the ground or in space."},
			{.name = "net",
			 .description = "Multiplayer: the session and its lobby, the remote calls, the replicated entities, the "
							"lockstep inputs and the lag compensation."},
			{.name = "mods",
			 .description = "The mods of the game: list them, enable, disable and reorder them, see their conflicts "
							"and apply the choices of the player."},
	};
	return s_tables;
}

auto getLuaReferencePages() -> const std::vector<LuaReferencePage>& {
	static const std::vector<LuaReferencePage> s_pages{
			{.file = "lua-api-entities.md", .title = "Entities and transforms", .tables = {"entity", "transform"}},
			{.file = "lua-api-scene.md",
			 .title = "Scene, engine and log",
			 .tables = {"scene", "engine", "log", "events", "jobs", "math", "table", "edit"}},
			{.file = "lua-api-input.md", .title = "Input", .tables = {"input"}},
			{.file = "lua-api-physics.md", .title = "Physics", .tables = {"physics"}},
			{.file = "lua-api-sound.md", .title = "Sound", .tables = {"sound"}},
			{.file = "lua-api-time.md", .title = "Time and timers", .tables = {"time", "trigger"}},
			{.file = "lua-api-ui.md", .title = "HUD", .tables = {"ui"}},
			{.file = "lua-api-saves.md",
			 .title = "Game state, saves, settings and store",
			 .tables = {"gamestate", "save", "settings", "store"}},
			{.file = "lua-api-locale.md", .title = "Localisation", .tables = {"locale"}},
			{.file = "lua-api-raycast.md", .title = "Raycast doors and push-walls", .tables = {"door", "pushwall"}},
			{.file = "lua-api-isometric.md",
			 .title = "Tilemaps, isometric terrain, paths and walkable areas",
			 .tables = {"tilemap", "isometric", "path", "walk"}},
			{.file = "lua-api-voxel.md", .title = "Voxel worlds", .tables = {"voxel"}},
			{.file = "lua-api-navigation.md", .title = "Navigation meshes", .tables = {"nav"}},
			{.file = "lua-api-ai.md", .title = "Steering and behaviour trees", .tables = {"steer", "bt"}},
			{.file = "lua-api-animation.md", .title = "Animation and sockets", .tables = {"animator", "socket"}},
			{.file = "lua-api-data.md",
			 .title = "Splines, polylines, runtime meshes and textures, planet maps and data tables",
			 .tables = {"spline", "polyline", "mesh", "texture", "planetmap", "datatable"}},
			{.file = "lua-api-dialogue.md", .title = "Dialogues", .tables = {"dialogue"}},
			{.file = "lua-api-sequence.md", .title = "Cutscene sequences", .tables = {"sequence"}},
			{.file = "lua-api-network.md", .title = "Multiplayer", .tables = {"net"}},
			{.file = "lua-api-mods.md", .title = "Mods", .tables = {"mods"}},
	};
	return s_pages;
}

auto findDeprecatedUses(const std::string_view iSource, const std::span<const LuaBinding> iBindings)
		-> std::vector<const LuaBinding*> {
	const auto isNamePart = [](const char iChar) -> bool {
		return std::isalnum(static_cast<unsigned char>(iChar)) != 0 || iChar == '_';
	};
	std::vector<const LuaBinding*> found;
	for (const auto& binding: iBindings) {
		if (binding.deprecated.empty())
			continue;
		const auto call = std::format("{}.{}", binding.table, binding.name);
		for (size_t at = iSource.find(call); at != std::string_view::npos; at = iSource.find(call, at + 1)) {
			const bool startsName = at == 0 || (!isNamePart(iSource[at - 1]) && iSource[at - 1] != '.');
			const size_t after = at + call.size();
			if (startsName && (after == iSource.size() || !isNamePart(iSource[after]))) {
				found.push_back(&binding);
				break;
			}
		}
	}
	return found;
}

auto generateLuaReference() -> std::vector<LuaReferenceFile> {
	const auto pageId = [](const std::string_view iFile) -> std::string {
		return "page-" + std::string{iFile.substr(0, iFile.find('.'))};
	};
	const auto findTable = [](const std::string_view iName) -> const LuaTable* {
		const auto found = std::ranges::find(getLuaTables(), iName, &LuaTable::name);
		return found == getLuaTables().end() ? nullptr : &*found;
	};
	std::vector<LuaReferenceFile> files;
	const std::string index =
			"# Lua API reference {#page-lua-api}\n\n[TOC]\n\n"
			"**Level:** Confirmed. **Read first:** [Scripting Games in Lua](scripting.md).\n\n"
			"Every table and function a script can call, one page per theme. These pages are generated from "
			"the binding registry (`getLuaBindings()` in `source/owl/private/script/LuaBindings.cpp`): do "
			"not edit them by hand. When a binding changes, `owl_script_tests_unit_test` fails and writes "
			"the new pages to `lua-api/` in its working directory (the failure names the folder): copy "
			"them over `doc/pages/`. See [Lua scripting](scripting.md) for the callbacks, the properties "
			"and the sandbox.\n\n"
			"An `entity` is the handle of an entity, a whole number valid during the Play session (`entity_id` in its "
			"own script, `scene.find_entity` for the others); `[name: type]` is optional.\n\n## Pages\n\n";
	std::vector<std::array<std::string, 3>> indexRows{{"Page", "Table", "Content"}};
	files.push_back({.name = "lua-api.md", .content = {}});
	for (const auto& page: getLuaReferencePages()) {
		std::string content = std::format("# Lua API: {} {{#{}}}\n\n[TOC]\n\n", page.title, pageId(page.file));
		content += "Generated from the binding registry, do not edit by hand: see the [Lua API reference](lua-api.md) "
				   "for the conventions and the other pages.\n";
		bool firstRow = true;
		for (const auto tableName: page.tables) {
			const auto* table = findTable(tableName);
			if (table == nullptr)
				continue;
			indexRows.push_back({firstRow ? std::format("[{}]({})", page.title, page.file) : std::string{},
								 std::format("`{}`", table->name), std::string{table->description}});
			firstRow = false;
			content += std::format("\n## `{}`\n\n{}\n\n", table->name, table->description);
			std::vector<std::array<std::string, 3>> rows{{"Function", "Returns", "Description"}};
			for (const auto& binding: getLuaBindings()) {
				if (binding.table == table->name)
					rows.push_back({describeSignature(binding), describeReturns(binding), describeBinding(binding)});
			}
			content += markdownTable(rows);
		}
		files.push_back({.name = std::string{page.file}, .content = std::move(content)});
	}
	files.front().content = index + markdownTable(indexRows);
	return files;
}

void setBoundScene(lua_State* iState, scene::Scene* iScene) {
	LuaEngine::setHostPointer(iState, iScene);
	LuaEngine::getBoundFields(iState).reset();
}

auto getBoundScene(lua_State* iState) -> scene::Scene* {
	return static_cast<scene::Scene*>(LuaEngine::getHostPointer(iState));
}

namespace {

// The functions of an engine table, registered into a Lua state.
struct Registration {
	std::string table;
	std::deque<std::string> names;
	std::vector<luaL_Reg> functions;
};

// The registrations of every binding, or of those a job may call.
auto makeRegistrations(const bool iJobsOnly) -> std::vector<Registration> {
	std::vector<Registration> tables;
	// No reallocation: the registered names point into each deque.
	tables.reserve(getLuaTables().size());
	for (const auto& table: getLuaTables()) {
		auto& registration =
				tables.emplace_back(Registration{.table = std::string{table.name}, .names = {}, .functions = {}});
		for (const auto& binding: getLuaBindings()) {
			if (binding.table == table.name && (binding.inJobs || !iJobsOnly))
				registration.functions.push_back(
						{registration.names.emplace_back(binding.name).c_str(), binding.function});
		}
		registration.functions.push_back({nullptr, nullptr});
	}
	return tables;
}

auto getRegistrations() -> const std::vector<Registration>& {
	static const auto s_registrations = makeRegistrations(false);
	return s_registrations;
}

auto getJobRegistrations() -> const std::vector<Registration>& {
	static const auto s_registrations = makeRegistrations(true);
	return s_registrations;
}

void registerTable(lua_State* iState, const Registration& iRegistration) {
	LuaEngine::registerTable(iState, iRegistration.table.c_str(), iRegistration.functions.data(),
							 static_cast<int>(iRegistration.functions.size() - 1));
	if (LuaEngine::getModAccess(iState) == nullptr)
		return;
	lua_pushglobaltable(iState);
	lua_rawgetfield(iState, -1, iRegistration.table.c_str());
	denyTableFunctions(iState, iRegistration.table);
	lua_pop(iState, 2);
}

// `__index` of the globals: an engine table is created at its first read, a state pays only for those it uses.
auto loadEngineTable(lua_State* iState) -> int {
	if (lua_type(iState, 2) == LUA_TSTRING) {
		const std::string_view name = lua_tostring(iState, 2);
		const auto& registrations = getRegistrations();
		if (const auto found = std::ranges::find(registrations, name, &Registration::table);
			found != registrations.end()) {
			registerTable(iState, *found);
			lua_pushvalue(iState, 2);
			lua_rawget(iState, 1);
			return 1;
		}
	}
	lua_pushnil(iState);
	return 1;
}

// `__index` of the globals of a job: an engine table it does not have is an error, any other name is nil.
auto missingJobTable(lua_State* iState) -> int {
	if (lua_type(iState, 2) == LUA_TSTRING) {
		const char* name = lua_tostring(iState, 2);
		if (std::string_view{name} == "tr" ||
			std::ranges::contains(getLuaTables(), std::string_view{name}, &LuaTable::name))
			luaL_error(iState, "'%s' does not exist in a job: give the job its data as arguments", name);
	}
	lua_pushnil(iState);
	return 1;
}

// `__index` of an engine table of a job, named by the upvalue.
auto missingJobFunction(lua_State* iState) -> int {
	luaL_error(iState, "'%s.%s' does not exist in a job", lua_tostring(iState, lua_upvalueindex(1)),
			   luaL_tolstring(iState, 2, nullptr));
}

}// namespace

void registerJobBindings(lua_State* iState) {
	lua_pushglobaltable(iState);
	for (const auto& registration: getJobRegistrations()) {
		// The list ends with a null entry.
		if (registration.functions.size() < 2)
			continue;
		const bool isStandard = lua_rawgetfield(iState, -1, registration.table.c_str()) == LUA_TTABLE;
		lua_pop(iState, 1);
		registerTable(iState, registration);
		if (isStandard)
			continue;
		lua_rawgetfield(iState, -1, registration.table.c_str());
		lua_createtable(iState, 0, 1);
		lua_pushstring(iState, registration.table.c_str());
		lua_pushcclosure(iState, missingJobFunction, 1);
		lua_setfield(iState, -2, "__index");
		lua_setmetatable(iState, -2);
		lua_pop(iState, 1);
	}
	lua_createtable(iState, 0, 1);
	lua_pushcfunction(iState, missingJobTable);
	lua_setfield(iState, -2, "__index");
	lua_setmetatable(iState, -2);
	lua_pop(iState, 1);
}

void registerBindings(lua_State* iState) {
	OWL_PROFILE_FUNCTION()

	lua_pushglobaltable(iState);
	for (const auto& registration: getRegistrations()) {
		// A standard library table (`math`) gets the engine functions at once; the others wait for their first use.
		if (lua_rawgetfield(iState, -1, registration.table.c_str()) == LUA_TTABLE)
			registerTable(iState, registration);
		lua_pop(iState, 1);
	}
	lua_createtable(iState, 0, 1);
	lua_pushcfunction(iState, loadEngineTable);
	lua_setfield(iState, -2, "__index");
	lua_setmetatable(iState, -2);
	lua_pop(iState, 1);
	// `tr` is the one global binding: translated texts appear in most lines of a game's scripts.
	lua_pushcfunction(iState, guarded<luaLocaleTr>);
	lua_setglobal(iState, "tr");
	applyHostFunctions(iState);
}

}// namespace owl::script
