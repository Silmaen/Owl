/**
 * @file LuaHostFunctions.cpp
 * @author Silmaen
 * @date 20/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "script/LuaHostFunctions.h"

#include "LuaBindings.h"
#include "LuaModAccess.h"
#include "core/external/lua.h"
#include "script/LuaEngine.h"
#include "script/LuaValues.h"
#include "script/ScriptEngine.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <format>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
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
	// Declared parameters and returned fields; nothing for a function given without them.
	std::optional<HostSignature> signature;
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

// Name of a declared type, as the reference writes it.
auto hostTypeName(const HostType iType) -> std::string_view {
	switch (iType) {
		case HostType::Boolean:
			return "boolean";
		case HostType::Integer:
			return "integer";
		case HostType::Number:
			return "number";
		case HostType::String:
			return "string";
		case HostType::Table:
			return "table";
		case HostType::Entity:
			return "entity";
		case HostType::Any:
			return "any";
		case HostType::Buffer:
			return "buffer";
		case HostType::FloatBuffer:
			return "buffer<float>";
		case HostType::DoubleBuffer:
			return "buffer<double>";
	}
	return "";
}

// Name of a host value in an error message.
auto kindOf(const HostValue& iValue) -> std::string_view {
	return std::visit(
			[]<typename T>([[maybe_unused]] const T& iItem) -> std::string_view {
				if constexpr (std::is_same_v<T, std::monostate>)
					return "nil or an unsupported value";
				else if constexpr (std::is_same_v<T, bool>)
					return "boolean";
				else if constexpr (std::is_same_v<T, int64_t>)
					return "integer";
				else if constexpr (std::is_same_v<T, double>)
					return "number";
				else if constexpr (std::is_same_v<T, std::string>)
					return "string";
				else if constexpr (std::is_same_v<T, HostBuffer>)
					return "buffer";
				else
					return "table";
			},
			iValue);
}

// Whether a value has the type a declared parameter asks for.
auto acceptsType(const HostType iType, const HostValue& iValue) -> bool {
	switch (iType) {
		case HostType::Boolean:
			return std::holds_alternative<bool>(iValue);
		case HostType::Integer:
		case HostType::Entity:
			return std::holds_alternative<int64_t>(iValue);
		case HostType::Number:
			return std::holds_alternative<int64_t>(iValue) || std::holds_alternative<double>(iValue);
		case HostType::String:
			return std::holds_alternative<std::string>(iValue);
		case HostType::Table:
			return std::holds_alternative<std::vector<double>>(iValue) ||
				   std::holds_alternative<std::vector<std::string>>(iValue);
		case HostType::Any:
			return !std::holds_alternative<std::monostate>(iValue);
		case HostType::Buffer:
			return std::holds_alternative<HostBuffer>(iValue);
		case HostType::FloatBuffer:
			return asBufferSpan<float>(iValue).has_value();
		case HostType::DoubleBuffer:
			return asBufferSpan<double>(iValue).has_value();
	}
	return false;
}

// Size in bytes of the elements a buffer type holds, 0 for the other types.
auto elementSize(const HostType iType) -> size_t {
	if (iType == HostType::FloatBuffer)
		return sizeof(float);
	return iType == HostType::DoubleBuffer ? sizeof(double) : 0;
}

// Check the arguments of a declared function; the message names the function and the parameter, empty when valid.
auto checkArguments(const std::string_view iPath, const HostSignature& iSignature,
					const std::map<std::string, HostValue>& iArgs) -> std::string {
	for (const auto& param: iSignature.params) {
		const auto found = iArgs.find(param.name);
		if (found == iArgs.end()) {
			if (!param.optional)
				return std::format("{}: missing required parameter '{}'", iPath, param.name);
			continue;
		}
		if (acceptsType(param.type, found->second))
			continue;
		const auto* buffer = std::get_if<HostBuffer>(&found->second);
		if (buffer != nullptr && elementSize(param.type) != 0)
			return std::format("{}: parameter '{}' must hold whole {}-byte values, got a buffer of {} bytes", iPath,
							   param.name, elementSize(param.type), buffer->size);
		return std::format("{}: parameter '{}' has type {}, expected {}", iPath, param.name, kindOf(found->second),
						   hostTypeName(param.type));
	}
	for (const auto& [key, value]: iArgs) {
		const auto declared = [&key](const HostParam& iParam) -> bool { return iParam.name == key; };
		if (!std::ranges::any_of(iSignature.params, declared))
			return std::format("{}: unknown parameter '{}'", iPath, key);
	}
	return {};
}

// Read the fields of the table at stack index 1 as the arguments of a call.
auto readArguments(lua_State* iState) -> std::map<std::string, HostValue> {
	std::map<std::string, HostValue> args;
	if (lua_istable(iState, 1)) {
		lua_pushnil(iState);
		while (lua_next(iState, 1) != 0) {
			if (lua_type(iState, -2) == LUA_TSTRING)
				args.emplace(lua_tostring(iState, -2), readHostValue(iState, lua_gettop(iState)));
			lua_pop(iState, 1);
		}
	}
	return args;
}

// Run the function on its arguments and push the table it returns; a failure leaves its message on the stack.
auto runHostFunction(lua_State* iState, const HostFunction& iFunction, const std::map<std::string, HostValue>& iArgs)
		-> bool {
	HostResult result;
	try {
		result = iFunction(iArgs);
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

// Store a function under its path, replacing the one already there.
void storeHostFunction(const std::string_view iPath, HostFunction iFunction, std::optional<HostSignature> iSignature) {
	if (iPath.empty() || iPath.starts_with('.') || iPath.ends_with('.') || !iFunction)
		return;
	const std::scoped_lock<std::mutex> lock{registryMutex()};
	auto& entries = registry();
	if (const auto found = std::ranges::find_if(
				entries, [iPath](const shared<HostEntry>& iEntry) -> bool { return iEntry->path == iPath; });
		found != entries.end()) {
		(*found)->function = std::move(iFunction);
		(*found)->signature = std::move(iSignature);
		return;
	}
	entries.push_back(mkShared<HostEntry>(std::string{iPath}, std::move(iFunction), std::move(iSignature)));
}

// The closure of a registered function: its upvalue is the entry, kept alive by the registry.
auto hostCall(lua_State* iState) -> int {
	auto* entry = static_cast<HostEntry*>(lua_touserdata(iState, lua_upvalueindex(1)));
	const bool done = entry->signature.has_value()
							  ? invokeDeclaredHostFunction(iState, entry->path, *entry->signature, entry->function)
							  : invokeHostFunction(iState, entry->function);
	if (!done)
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
		case LUA_TBUFFER:
			{
				size_t size = 0;
				void* data = lua_tobuffer(iState, iIndex, &size);
				return HostBuffer{.data = data, .size = size};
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
				} else if constexpr (std::is_same_v<T, HostBuffer>) {
					// A copy: the memory of the view belongs to the script that passed it.
					void* content = lua_newbuffer(iState, iItem.size);
					if (iItem.size > 0)
						std::memcpy(content, iItem.data, iItem.size);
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
	return runHostFunction(iState, iFunction, readArguments(iState));
}

auto invokeDeclaredHostFunction(lua_State* iState, const std::string_view iPath, const HostSignature& iSignature,
								const HostFunction& iFunction) -> bool {
	if (lua_gettop(iState) > 0 && !lua_isnil(iState, 1) && !lua_istable(iState, 1)) {
		const auto message = std::format("{}: the arguments must be a table, as `{}{{name = value}}`", iPath, iPath);
		lua_pushlstring(iState, message.data(), message.size());
		return false;
	}
	const auto args = readArguments(iState);
	if (const auto problem = checkArguments(iPath, iSignature, args); !problem.empty()) {
		lua_pushlstring(iState, problem.data(), problem.size());
		return false;
	}
	return runHostFunction(iState, iFunction, args);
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
	storeHostFunction(iPath, std::move(iFunction), std::nullopt);
}

void ScriptEngine::registerHostFunction(const std::string_view iPath, HostFunction iFunction,
										HostSignature iSignature) {
	storeHostFunction(iPath, std::move(iFunction), std::move(iSignature));
}

auto ScriptEngine::generateHostReference() -> std::string {
	std::vector<std::array<std::string, 3>> rows;
	{
		const std::scoped_lock<std::mutex> lock{registryMutex()};
		for (const auto& entry: registry()) {
			if (!entry->signature)
				continue;
			if (rows.empty())
				rows.push_back({"Function", "Returns", "Description"});
			const auto& signature = *entry->signature;
			std::vector<ReferenceParam> params;
			params.reserve(signature.params.size());
			for (const auto& param: signature.params)
				params.push_back({.name = param.name, .type = hostTypeName(param.type), .optional = param.optional});
			std::vector<ReferenceParam> values;
			values.reserve(signature.returns.size());
			for (const auto& value: signature.returns)
				values.push_back({.name = value.name, .type = hostTypeName(value.type), .optional = false});
			std::string description = signature.description;
			for (const auto* list: {&signature.params, &signature.returns})
				for (const auto& item: *list)
					if (!item.description.empty())
						description += std::format(" `{}`: {}", item.name, item.description);
			rows.push_back({referenceSignature(entry->path, params), referenceReturns(values), description});
		}
	}
	return rows.empty() ? std::string{} : markdownTable(rows);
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
