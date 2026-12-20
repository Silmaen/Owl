/**
 * @file LuaHostFunctions.h
 * @author Silmaen
 * @date 20/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "script/ScriptConsole.h"

struct lua_State;

namespace owl::script {

/**
 * @brief
 *  Read the Lua value at a stack index as a host value.
 * @param[in] iState The Lua state.
 * @param[in] iIndex Stack index.
 * @return The value (nil for a type that does not cross).
 */
auto readHostValue(lua_State* iState, int iIndex) -> HostValue;

/**
 * @brief
 *  Push a host value on the Lua stack.
 * @param[in] iState The Lua state.
 * @param[in] iValue The value.
 */
void pushHostValue(lua_State* iState, const HostValue& iValue);

/**
 * @brief
 *  Run a host function with the table at stack index 1 as its fields and push the table it returns.
 * @param[in] iState The Lua state.
 * @param[in] iFunction The function.
 * @return True when it succeeded; false leaves the error message on the stack.
 */
auto invokeHostFunction(lua_State* iState, const HostFunction& iFunction) -> bool;

/**
 * @brief
 *  Install the functions given to `ScriptEngine::registerHostFunction` in a Lua state, creating the tables of their
 *  dotted paths.
 * @param[in] iState The Lua state.
 */
void applyHostFunctions(lua_State* iState);

}// namespace owl::script
