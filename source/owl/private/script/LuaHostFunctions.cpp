/**
 * @file LuaHostFunctions.cpp
 * @author Silmaen
 * @date 20/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "script/LuaHostFunctions.h"

#include "LuaModAccess.h"
#include "core/external/lua.h"
#include "script/LuaEngine.h"
#include "script/LuaValues.h"
#include "script/ScriptEngine.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <format>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace owl::script {

namespace {

// A function the game gave to the scripts.
struct HostEntry {
	// Dotted path.
	std::string path;
	// The function.
	HostFunction function;
};

// The registered functions, in registration order.
auto registry() -> std::vector<shared<HostEntry>>& {
	static std::vector<shared<HostEntry>> s_entries;
	return s_entries;
}

// Guards the registry: scenes load their scripts on any thread.
auto registryMutex() -> std::mutex& {
	static std::mutex s_mutex;
	return s_mutex;
}

// The closure of a registered function: its upvalue is the entry, kept alive by the registry.
auto hostCall(lua_State* iState) -> int {
	auto* entry = static_cast<HostEntry*>(lua_touserdata(iState, lua_upvalueindex(1)));
	if (!invokeHostFunction(iState, entry->function))
		lua_error(iState);
	return 1;
}

auto guardedHostCall(lua_State* iState) -> int { return LuaEngine::callGuarded(iState, hostCall); }

}// namespace

auto readHostValue(lua_State* iState, const int iIndex) -> HostValue {
	switch (lua_type(iState, iIndex)) {
		case LUA_TBOOLEAN:
			return lua_toboolean(iState, iIndex) != 0;
		case LUA_TNUMBER:
			if (isInteger(iState, iIndex))
				return static_cast<int64_t>(toInteger(iState, iIndex));
			return static_cast<double>(lua_tonumber(iState, iIndex));
		case LUA_TSTRING:
			return std::string{lua_tostring(iState, iIndex)};
		case LUA_TTABLE:
			{
				std::vector<double> numbers;
				std::vector<std::string> strings;
				const auto size = static_cast<int64_t>(lua_objlen(iState, iIndex));
				for (int64_t i = 1; i <= size; ++i) {
					lua_rawgeti(iState, iIndex, static_cast<int>(i));
					if (lua_type(iState, -1) == LUA_TSTRING)
						strings.emplace_back(lua_tostring(iState, -1));
					else
						numbers.push_back(static_cast<double>(lua_tonumber(iState, -1)));
					lua_pop(iState, 1);
				}
				if (!strings.empty() && numbers.empty())
					return strings;
				return numbers;
			}
		default:
			return std::monostate{};
	}
}

void pushHostValue(lua_State* iState, const HostValue& iValue) {
	std::visit(
			[iState]<typename T>(const T& iItem) -> void {
				if constexpr (std::is_same_v<T, std::monostate>)
					lua_pushnil(iState);
				else if constexpr (std::is_same_v<T, bool>)
					lua_pushboolean(iState, iItem ? 1 : 0);
				else if constexpr (std::is_same_v<T, int64_t>)
					pushInteger(iState, static_cast<int64_t>(iItem));
				else if constexpr (std::is_same_v<T, double>)
					lua_pushnumber(iState, static_cast<lua_Number>(iItem));
				else if constexpr (std::is_same_v<T, std::string>)
					lua_pushlstring(iState, iItem.data(), iItem.size());
				else if constexpr (std::is_same_v<T, std::vector<std::string>>) {
					lua_createtable(iState, static_cast<int>(iItem.size()), 0);
					for (size_t i = 0; i < iItem.size(); ++i) {
						lua_pushlstring(iState, iItem[i].data(), iItem[i].size());
						lua_rawseti(iState, -2, static_cast<int>(i) + 1);
					}
				} else {
					lua_createtable(iState, static_cast<int>(iItem.size()), 0);
					for (size_t i = 0; i < iItem.size(); ++i) {
						lua_pushnumber(iState, static_cast<lua_Number>(iItem[i]));
						lua_rawseti(iState, -2, static_cast<int>(i) + 1);
					}
				}
			},
			iValue);
}

auto invokeHostFunction(lua_State* iState, const HostFunction& iFunction) -> bool {
	std::map<std::string, HostValue> args;
	if (lua_istable(iState, 1)) {
		lua_pushnil(iState);
		while (lua_next(iState, 1) != 0) {
			if (lua_type(iState, -2) == LUA_TSTRING)
				args.emplace(lua_tostring(iState, -2), readHostValue(iState, lua_gettop(iState)));
			lua_pop(iState, 1);
		}
	}
	HostResult result;
	try {
		result = iFunction(args);
	} catch (const std::exception& exception) { result = {.ok = false, .error = exception.what(), .fields = {}}; }
	if (!result.ok) {
		lua_pushstring(iState, result.error.c_str());
		return false;
	}
	lua_createtable(iState, 0, static_cast<int>(result.fields.size()));
	for (const auto& [key, value]: result.fields) {
		pushHostValue(iState, value);
		lua_setfield(iState, -2, key.c_str());
	}
	return true;
}

void applyHostFunctions(lua_State* iState) {
	std::vector<shared<HostEntry>> entries;
	{
		const std::scoped_lock<std::mutex> lock{registryMutex()};
		entries = registry();
	}
	for (const auto& entry: entries) {
		lua_pushglobaltable(iState);
		std::string_view rest = entry->path;
		for (auto dot = rest.find('.'); dot != std::string_view::npos; dot = rest.find('.')) {
			const std::string part{rest.substr(0, dot)};
			lua_pushlstring(iState, part.data(), part.size());
			lua_rawget(iState, -2);
			if (!lua_istable(iState, -1)) {
				lua_pop(iState, 1);
				lua_newtable(iState);
				lua_pushlstring(iState, part.data(), part.size());
				lua_pushvalue(iState, -2);
				lua_rawset(iState, -4);
			}
			lua_remove(iState, -2);
			rest.remove_prefix(dot + 1);
		}
		const std::string name{rest};
		if (isPermitted(iState, data::assets::pack::ExtensionPermission::HostFunctions)) {
			lua_pushlightuserdata(iState, entry.get());
			lua_pushcclosurek(iState, guardedHostCall, name.c_str(), 1, nullptr);
		} else {
			pushDeniedFunction(iState, entry->path, data::assets::pack::ExtensionPermission::HostFunctions);
		}
		lua_setfield(iState, -2, name.c_str());
		lua_pop(iState, 1);
	}
}

void ScriptEngine::registerHostFunction(const std::string_view iPath, HostFunction iFunction) {
	if (iPath.empty() || iPath.starts_with('.') || iPath.ends_with('.') || !iFunction)
		return;
	const std::scoped_lock<std::mutex> lock{registryMutex()};
	auto& entries = registry();
	if (const auto found = std::ranges::find_if(
				entries, [iPath](const shared<HostEntry>& iEntry) -> bool { return iEntry->path == iPath; });
		found != entries.end()) {
		(*found)->function = std::move(iFunction);
		return;
	}
	entries.push_back(mkShared<HostEntry>(std::string{iPath}, std::move(iFunction)));
}

auto ScriptEngine::unregisterHostFunction(const std::string_view iPath) -> bool {
	const std::scoped_lock<std::mutex> lock{registryMutex()};
	auto& entries = registry();
	const auto found = std::ranges::find_if(
			entries, [iPath](const shared<HostEntry>& iEntry) -> bool { return iEntry->path == iPath; });
	if (found == entries.end())
		return false;
	// Lua states created before keep calling their entry: it is retired with a function that raises.
	static std::vector<shared<HostEntry>> s_unregistered;
	(*found)->function = [path = std::string{iPath}](const std::map<std::string, HostValue>&) -> HostResult {
		return {.ok = false, .error = std::format("{}: the function is no longer available.", path), .fields = {}};
	};
	s_unregistered.push_back(std::move(*found));
	entries.erase(found);
	return true;
}

void ScriptEngine::clearHostFunctions() {
	const std::scoped_lock<std::mutex> lock{registryMutex()};
	// Lua states created before keep calling their entry: it is retired, never freed.
	static std::vector<shared<HostEntry>> s_retired;
	for (auto& entry: registry()) s_retired.push_back(std::move(entry));
	registry().clear();
}

}// namespace owl::script
