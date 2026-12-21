/**
 * @file LuaEditBindings.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "LuaBindingGroups.h"

#include "LuaBindingHelpers.h"
#include "core/Macros.h"
#include "core/external/lua.h"
#include "math/Snapping.h"
#include "scene/EditHistory.h"
#include "scene/ScenePicking.h"
#include "script/LuaEngine.h"
#include "script/LuaValues.h"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace owl::script {

using namespace detail;

namespace {

// An action of the history: a Lua function kept by a registry reference of the state that owns the history.
auto luaAction(lua_State* iState, const int iIndex) -> scene::EditHistory::Action {
	luaL_checktype(iState, iIndex, LUA_TFUNCTION);
	const int reference = lua_ref(iState, iIndex);
	return [iState, reference]() -> void {
		lua_rawgeti(iState, LUA_REGISTRYINDEX, reference);
		lua_call(iState, 0, 0);
	};
}

auto luaEditApply(lua_State* iState) -> int {
	const std::string name = luaL_checkstring(iState, 1);
	auto redo = luaAction(iState, 2);
	auto undo = luaAction(iState, 3);
	LuaEngine::getEditHistory(iState).apply(name, redo, undo);
	return 0;
}

auto luaEditRecord(lua_State* iState) -> int {
	const std::string name = luaL_checkstring(iState, 1);
	auto redo = luaAction(iState, 2);
	auto undo = luaAction(iState, 3);
	LuaEngine::getEditHistory(iState).record(name, redo, undo);
	return 0;
}

auto luaEditUndo(lua_State* iState) -> int {
	lua_pushboolean(iState, LuaEngine::getEditHistory(iState).undo() ? 1 : 0);
	return 1;
}

auto luaEditRedo(lua_State* iState) -> int {
	lua_pushboolean(iState, LuaEngine::getEditHistory(iState).redo() ? 1 : 0);
	return 1;
}

auto luaEditCanUndo(lua_State* iState) -> int {
	lua_pushboolean(iState, LuaEngine::getEditHistory(iState).canUndo() ? 1 : 0);
	return 1;
}

auto luaEditCanRedo(lua_State* iState) -> int {
	lua_pushboolean(iState, LuaEngine::getEditHistory(iState).canRedo() ? 1 : 0);
	return 1;
}

auto luaEditUndoName(lua_State* iState) -> int {
	const auto name = LuaEngine::getEditHistory(iState).getUndoName();
	lua_pushlstring(iState, name.data(), name.size());
	return 1;
}

auto luaEditRedoName(lua_State* iState) -> int {
	const auto name = LuaEngine::getEditHistory(iState).getRedoName();
	lua_pushlstring(iState, name.data(), name.size());
	return 1;
}

auto luaEditBeginGroup(lua_State* iState) -> int {
	LuaEngine::getEditHistory(iState).beginGroup(luaL_checkstring(iState, 1));
	return 0;
}

auto luaEditEndGroup(lua_State* iState) -> int {
	lua_pushboolean(iState, LuaEngine::getEditHistory(iState).endGroup() ? 1 : 0);
	return 1;
}

auto luaEditClear(lua_State* iState) -> int {
	LuaEngine::getEditHistory(iState).clear();
	return 0;
}

auto luaEditSetDepth(lua_State* iState) -> int {
	LuaEngine::getEditHistory(iState).setMaxDepth(static_cast<size_t>(std::max<int64_t>(1, checkInteger(iState, 1))));
	return 0;
}

auto luaEditCount(lua_State* iState) -> int {
	const auto& history = LuaEngine::getEditHistory(iState);
	pushInteger(iState, static_cast<int64_t>(history.getUndoCount()));
	pushInteger(iState, static_cast<int64_t>(history.getRedoCount()));
	return 2;
}

auto luaEditSnapGrid(lua_State* iState) -> int {
	const auto step = static_cast<float>(luaL_checknumber(iState, 4));
	const math::vec3 origin{static_cast<float>(luaL_optnumber(iState, 5, 0.)),
							static_cast<float>(luaL_optnumber(iState, 6, 0.)),
							static_cast<float>(luaL_optnumber(iState, 7, 0.))};
	const math::vec3 point{static_cast<float>(luaL_checknumber(iState, 1)),
						   static_cast<float>(luaL_checknumber(iState, 2)),
						   static_cast<float>(luaL_checknumber(iState, 3))};
	const auto snapped = math::snapToGrid(point, step, origin);
	for (const float value: {snapped.x(), snapped.y(), snapped.z()})
		lua_pushnumber(iState, static_cast<lua_Number>(value));
	return 3;
}

auto luaEditSnapAngle(lua_State* iState) -> int {
	lua_pushnumber(iState, static_cast<lua_Number>(math::snapAngle(static_cast<float>(luaL_checknumber(iState, 1)),
																   static_cast<float>(luaL_checknumber(iState, 2)))));
	return 1;
}

auto luaEditSnapSurface(lua_State* iState) -> int {
	const auto number = [iState](const int iIndex) -> float {
		return static_cast<float>(luaL_checknumber(iState, iIndex));
	};
	const auto snapped =
			math::snapToSurface({number(1), number(2), number(3)}, {number(4), number(5), number(6)},
								{number(7), number(8), number(9)}, static_cast<float>(luaL_optnumber(iState, 10, 0.)));
	for (const float value: {snapped.x(), snapped.y(), snapped.z()})
		lua_pushnumber(iState, static_cast<lua_Number>(value));
	return 3;
}

auto luaEditPickMesh(lua_State* iState) -> int {
	auto* activeScene = getBoundScene(iState);
	if (activeScene == nullptr) {
		lua_pushnil(iState);
		return 1;
	}
	const auto& uiState = activeScene->getUiInputState();
	const auto mouse = uiState.hasMouse ? uiState.mousePosition : activeScene->getInputFrame().getCursor();
	const auto pointX = static_cast<float>(luaL_optnumber(iState, 1, static_cast<lua_Number>(mouse.x())));
	const auto pointY = static_cast<float>(luaL_optnumber(iState, 2, static_cast<lua_Number>(mouse.y())));
	const auto ray = scene::getViewRay(*activeScene, {pointX, pointY});
	const auto hit = ray ? scene::pickMesh(*activeScene, *ray) : std::nullopt;
	if (!hit) {
		lua_pushnil(iState);
		return 1;
	}
	lua_createtable(iState, 0, 9);
	pushEntity(iState, hit->entity);
	lua_setfield(iState, -2, "entity");
	const std::pair<const char*, float> fields[] = {
			{"x", hit->point.x()},   {"y", hit->point.y()},   {"z", hit->point.z()},      {"nx", hit->normal.x()},
			{"ny", hit->normal.y()}, {"nz", hit->normal.z()}, {"distance", hit->distance}};
	for (const auto& [name, value]: fields) {
		lua_pushnumber(iState, static_cast<lua_Number>(value));
		lua_setfield(iState, -2, name);
	}
	pushInteger(iState, static_cast<int64_t>(hit->triangle));
	lua_setfield(iState, -2, "triangle");
	return 1;
}

using enum LuaType;

}// namespace

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wmissing-designated-field-initializers")
OWL_DIAG_DISABLE_GCC("-Wmissing-field-initializers")
void appendEditBindings(std::vector<LuaBinding>& ioBindings) {
	// clang-format off
	std::vector<LuaBinding> bindings{
		{.table = "edit", .name = "apply", .function = guarded<luaEditApply>,
		 .description = "Run an edit and record it: `redo` runs now and again by `edit.redo`, `undo` reverts it.",
		 .params = {{"name", String}, {"redo", Any}, {"undo", Any}}},
		{.table = "edit", .name = "record", .function = guarded<luaEditRecord>,
		 .description = "Record an edit already made, with the functions that apply it again and revert it.",
		 .params = {{"name", String}, {"redo", Any}, {"undo", Any}}},
		{.table = "edit", .name = "undo", .function = guarded<luaEditUndo>,
		 .description = "Revert the latest edit; false when there is none.", .returns = {{"done", Boolean}}},
		{.table = "edit", .name = "redo", .function = guarded<luaEditRedo>,
		 .description = "Apply again the latest edit reverted; false when there is none.",
		 .returns = {{"done", Boolean}}},
		{.table = "edit", .name = "can_undo", .function = guarded<luaEditCanUndo>,
		 .description = "Whether an edit can be reverted.", .returns = {{"can", Boolean}}},
		{.table = "edit", .name = "can_redo", .function = guarded<luaEditCanRedo>,
		 .description = "Whether an edit can be applied again.", .returns = {{"can", Boolean}}},
		{.table = "edit", .name = "undo_name", .function = guarded<luaEditUndoName>,
		 .description = "Name of the edit `edit.undo` reverts, empty when none.", .returns = {{"name", String}}},
		{.table = "edit", .name = "redo_name", .function = guarded<luaEditRedoName>,
		 .description = "Name of the edit `edit.redo` applies, empty when none.", .returns = {{"name", String}}},
		{.table = "edit", .name = "begin_group", .function = guarded<luaEditBeginGroup>,
		 .description = "Start an entry made of several edits, undone and redone together; groups nest.",
		 .params = {{"name", String}}},
		{.table = "edit", .name = "end_group", .function = guarded<luaEditEndGroup>,
		 .description = "Close the group; false when none was open.", .returns = {{"closed", Boolean}}},
		{.table = "edit", .name = "clear", .function = guarded<luaEditClear>,
		 .description = "Forget every edit."},
		{.table = "edit", .name = "set_depth", .function = guarded<luaEditSetDepth>,
		 .description = "Number of edits kept (100 by default, at least 1).", .params = {{"depth", Integer}}},
		{.table = "edit", .name = "count", .function = guarded<luaEditCount>,
		 .description = "Number of edits that can be reverted, and of edits that can be applied again.",
		 .returns = {{"undo", Integer}, {"redo", Integer}}},
		{.table = "edit", .name = "snap_grid", .function = guarded<luaEditSnapGrid>,
		 .description = "A point moved to the nearest node of a grid of cell `step` (through `ox, oy, oz`, the origin "
						"by default).",
		 .params = {{"x", Number}, {"y", Number}, {"z", Number}, {"step", Number}, {"ox", Number, true},
					{"oy", Number, true}, {"oz", Number, true}},
		 .returns = {{"x", Number}, {"y", Number}, {"z", Number}}},
		{.table = "edit", .name = "snap_angle", .function = guarded<luaEditSnapAngle>,
		 .description = "An angle in radians moved to the nearest multiple of `step` radians.",
		 .params = {{"angle", Number}, {"step", Number}}, .returns = {{"angle", Number}}},
		{.table = "edit", .name = "snap_surface", .function = guarded<luaEditSnapSurface>,
		 .description = "A point moved onto the plane tangent to a surface at `(sx, sy, sz)` with the normal "
						"`(nx, ny, nz)`, then `offset` out along the normal.",
		 .params = {{"x", Number}, {"y", Number}, {"z", Number}, {"sx", Number}, {"sy", Number}, {"sz", Number},
					{"nx", Number}, {"ny", Number}, {"nz", Number}, {"offset", Number, true}},
		 .returns = {{"x", Number}, {"y", Number}, {"z", Number}}},
		{.table = "edit", .name = "pick_mesh", .function = guarded<luaEditPickMesh>,
		 .description = "The nearest triangle of a visible mesh under a pixel (the mouse by default): a table "
						"`{entity, x, y, z, nx, ny, nz, triangle, distance}`, nil when the pixel shows no mesh.",
		 .params = {{"x", Number, true}, {"y", Number, true}}, .returns = {{"hit", Table}}},
	};
	// clang-format on
	ioBindings.insert(ioBindings.end(), std::make_move_iterator(bindings.begin()),
					  std::make_move_iterator(bindings.end()));
}
OWL_DIAG_POP

}// namespace owl::script
