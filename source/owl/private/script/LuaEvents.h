/**
 * @file LuaEvents.h
 * @author Silmaen
 * @date 22/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "script/EventBus.h"

#include <cstdint>
#include <optional>
#include <string>

struct lua_State;

namespace owl::script {

/**
 * @brief
 *  Push a copy of a message payload on a Lua state: a table for a table, the plain value otherwise.
 * @param[in] iState The state.
 * @param[in] iValue The payload.
 */
void pushEventValue(lua_State* iState, const EventValue& iValue);

/**
 * @brief
 *  Copy a Lua value out of its state as a message payload: nil, booleans, numbers, strings and tables of them.
 * @param[in] iState The state.
 * @param[in] iIndex Stack index of the value.
 * @param[out] oError Why the value cannot be sent (a function, a userdata, a table holding itself...).
 * @return The copy, nothing when the value cannot be sent.
 */
[[nodiscard]] auto readEventValue(lua_State* iState, int iIndex, std::string& oError) -> std::optional<EventValue>;

/**
 * @brief
 *  Push the handler a state registered under a token (`events.on`).
 * @param[in] iState The state.
 * @param[in] iToken Token of the handler.
 * @return False, with nothing pushed, when the state has no handler under that token.
 */
[[nodiscard]] auto pushEventHandler(lua_State* iState, uint64_t iToken) -> bool;

}// namespace owl::script
