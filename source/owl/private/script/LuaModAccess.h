/**
 * @file LuaModAccess.h
 * @author Silmaen
 * @date 22/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "data/assets/pack/ExtensionPermission.h"

#include <string_view>

struct lua_State;

namespace owl::script {

/**
 * @brief
 *  Check whether the scripts of a state may reach a class of bindings: always for a script of the game, for a script of
 *  a pack only when the permission is granted to it.
 * @param[in] iState The Lua state.
 * @param[in] iPermission The permission.
 * @return True when allowed.
 */
[[nodiscard]] auto isPermitted(lua_State* iState, data::assets::pack::ExtensionPermission iPermission) -> bool;

/**
 * @brief
 *  Raise the Lua error of a call a pack may not make, and log it at its first refusal in the state.
 * @param[in] iState The Lua state.
 * @param[in] iWhat The call refused (`net.host`, `scene.spawn_prefab user://...`).
 * @param[in] iPermission The permission it needs.
 */
[[noreturn]] void raisePermissionError(lua_State* iState, std::string_view iWhat,
									   data::assets::pack::ExtensionPermission iPermission);

/**
 * @brief
 *  Raise the error of `raisePermissionError` unless the state may reach the permission.
 * @param[in] iState The Lua state.
 * @param[in] iWhat The call checked.
 * @param[in] iPermission The permission it needs.
 */
void requirePermission(lua_State* iState, std::string_view iWhat, data::assets::pack::ExtensionPermission iPermission);

/**
 * @brief
 *  Push a function raising the error of `raisePermissionError` whatever it is given: what a pack without the
 *  permission finds in place of a binding.
 * @param[in] iState The Lua state.
 * @param[in] iWhat The binding replaced (`net.host`).
 * @param[in] iPermission The permission it needs.
 */
void pushDeniedFunction(lua_State* iState, std::string_view iWhat, data::assets::pack::ExtensionPermission iPermission);

/**
 * @brief
 *  In a state restricted to a pack, replace the functions of an engine table the pack may not call by denied ones.
 *  Nothing for a script of the game.
 * @param[in] iState The Lua state, the table on top of its stack.
 * @param[in] iTable Name of the table.
 */
void denyTableFunctions(lua_State* iState, std::string_view iTable);

}// namespace owl::script
