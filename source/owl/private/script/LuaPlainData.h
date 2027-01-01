/**
 * @file LuaPlainData.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

struct lua_State;

namespace owl::script {

/**
 * @brief
 *  A plain Lua value (nil, boolean, number, string, buffer, or a table of them) copied out of its state as bytes,
 *  which another thread can copy into another state.
 */
struct PlainData {
	/// Most bytes one value takes.
	static constexpr size_t maxBytes = size_t{16} * 1024 * 1024;
	/// Deepest nesting of tables.
	static constexpr int maxDepth = 64;
	/// The encoded value; empty for nil.
	std::vector<uint8_t> bytes;
	/// Hash of the value, the same whatever the order the keys of a table were set in.
	uint64_t hash{0};
};

/**
 * @brief
 *  Copy a Lua value out of its state.
 * @param[in] iState The state.
 * @param[in] iIndex Stack index of the value.
 * @param[out] oError Why the value cannot be copied (a function, a userdata, a table holding itself, too large...).
 * @return The copy, nothing when the value cannot be copied.
 */
[[nodiscard]] auto readPlainData(lua_State* iState, int iIndex, std::string& oError) -> std::optional<PlainData>;

/**
 * @brief
 *  Push a copy of a value on a Lua state.
 * @param[in] iState The state.
 * @param[in] iData The value.
 */
void pushPlainData(lua_State* iState, const PlainData& iData);

}// namespace owl::script
