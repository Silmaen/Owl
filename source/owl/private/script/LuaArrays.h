/**
 * @file LuaArrays.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include "core/external/lua.h"

#include <cstddef>
#include <ranges>
#include <vector>

namespace owl::script {

/**
 * @brief
 *  Table of a batch read: the `out` table at a stack index, or a new one replacing the absent argument.
 *
 * The arguments past the index are dropped: read them before the call.
 * @param[in,out] ioState The Lua state.
 * @param[in] iIndex Stack index of the `out` argument.
 * @param[in] iFields Number of fields the table will hold, sizes a new table.
 * @return The stack index of the table, `iIndex`.
 */
inline auto prepareOutTable(lua_State* ioState, const int iIndex, const int iFields) -> int {
	if (lua_istable(ioState, iIndex) != 0) {
		lua_settop(ioState, iIndex);
	} else {
		lua_settop(ioState, iIndex - 1);
		lua_createtable(ioState, 0, iFields);
	}
	return iIndex;
}

/**
 * @brief
 *  The array at a field of the table at a stack index, created when it is missing; left on the stack.
 * @param[in,out] ioState The Lua state.
 * @param[in] iTable Stack index of the table.
 * @param[in] iField Name of the field.
 * @param[in] iCount Number of entries the array is sized for.
 */
inline void pushArrayField(lua_State* ioState, const int iTable, const char* iField, const int iCount) {
	lua_pushstring(ioState, iField);
	lua_rawget(ioState, iTable);
	if (lua_istable(ioState, -1) != 0)
		return;
	lua_pop(ioState, 1);
	lua_createtable(ioState, iCount, 0);
	lua_pushstring(ioState, iField);
	lua_pushvalue(ioState, -2);
	lua_rawset(ioState, iTable);
}

/**
 * @brief
 *  Write one number per item into the array of a field, reusing the array; the entries past the last item are cleared.
 * @tparam Items Range of the items.
 * @tparam Read Callable giving the number of an item.
 * @param[in,out] ioState The Lua state.
 * @param[in] iTable Stack index of the table holding the field.
 * @param[in] iField Name of the field.
 * @param[in] iItems The items, one entry each in order.
 * @param[in] iRead Gives the value of an item.
 */
template<typename Items, typename Read>
void fillArray(lua_State* ioState, const int iTable, const char* iField, const Items& iItems, Read&& iRead) {
	const auto count = static_cast<int>(std::ranges::size(iItems));
	pushArrayField(ioState, iTable, iField, count);
	int index = 0;
	for (const auto& item: iItems) {
		lua_pushnumber(ioState, static_cast<lua_Number>(iRead(item)));
		lua_rawseti(ioState, -2, ++index);
	}
	for (int past = static_cast<int>(lua_objlen(ioState, -1)); past > count; --past) {
		lua_pushnil(ioState);
		lua_rawseti(ioState, -2, past);
	}
	lua_pop(ioState, 1);
}

/**
 * @brief
 *  Clear a field of a table, so that no value of an earlier call stays readable.
 * @param[in,out] ioState The Lua state.
 * @param[in] iTable Stack index of the table.
 * @param[in] iField Name of the field.
 */
inline void clearField(lua_State* ioState, const int iTable, const char* iField) {
	lua_pushstring(ioState, iField);
	lua_pushnil(ioState);
	lua_rawset(ioState, iTable);
}

/**
 * @brief
 *  Read the numbers of an array table at a stack index, in order; a missing or non-number entry reads 0.
 * @tparam T Type of the numbers.
 * @param[in] iState The Lua state.
 * @param[in] iIndex Stack index of the array, none or not a table reads as empty.
 * @param[out] oValues The numbers, cleared first.
 */
template<typename T>
void readNumberArray(lua_State* iState, const int iIndex, std::vector<T>& oValues) {
	oValues.clear();
	if (lua_istable(iState, iIndex) == 0)
		return;
	const auto count = static_cast<int>(lua_objlen(iState, iIndex));
	oValues.reserve(static_cast<size_t>(count));
	for (int index = 1; index <= count; ++index) {
		lua_rawgeti(iState, iIndex, index);
		oValues.push_back(static_cast<T>(lua_tonumber(iState, -1)));
		lua_pop(iState, 1);
	}
}

/**
 * @brief
 *  The value at an index of a flat array, zero past its end.
 * @param[in] iValues The array.
 * @param[in] iIndex Index of the value.
 * @return The value, 0 when the index is past the end.
 */
inline auto valueAt(const std::vector<double>& iValues, const size_t iIndex) -> double {
	return iIndex < iValues.size() ? iValues[iIndex] : 0.0;
}

}// namespace owl::script
