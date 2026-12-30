/**
 * @file ScriptEngine.cpp
 * @author Silmaen
 * @date 09/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "script/ScriptEngine.h"

#include "core/external/lua.h"
#include "script/LuaEngine.h"
#include "script/LuaValues.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace owl::script {
namespace {

// The UUID of an entity property, as text (a Lua number cannot hold every UUID) or as an integer.
auto readEntityDefault(lua_State* iState) -> uint64_t {
	if (lua_type(iState, -1) == LUA_TSTRING) {
		const std::string_view text{lua_tostring(iState, -1)};
		uint64_t uuid = 0;
		if (const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), uuid);
			ec == std::errc{} && ptr == text.data() + text.size())
			return uuid;
		return 0;
	}
	return isInteger(iState, -1) ? static_cast<uint64_t>(toInteger(iState, -1)) : uint64_t{0};
}

// `OWL_SCRIPT_TIME_SCALE` multiplies the time quota: tests under an emulator run every call many times slower.
auto scaledTimeQuota(const uint32_t iTimeMs) -> uint32_t {
	const char* scale = std::getenv("OWL_SCRIPT_TIME_SCALE");
	if (scale == nullptr)
		return iTimeMs;
	uint32_t factor = 1;
	const std::string_view text{scale};
	if (const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), factor);
		error != std::errc{} || factor == 0)
		return iTimeMs;
	return iTimeMs * factor;
}

auto defaultQuotas() -> ScriptQuotas& {
	static ScriptQuotas quotas = [] -> ScriptQuotas {
		ScriptQuotas initial;
		initial.timePerCallMs = scaledTimeQuota(initial.timePerCallMs);
		return initial;
	}();
	return quotas;
}

// Raw reads only: a script-provided metatable on the properties table must not run outside a protected call.
auto rawField(lua_State* iState, const int iTableIndex, const char* iKey) -> int {
	const int tableIndex = lua_absindex(iState, iTableIndex);
	lua_pushstring(iState, iKey);
	return lua_rawget(iState, tableIndex);
}

// Numbers of the table on top of the stack, at most iCount (missing entries and non-numbers read as 0).
template<size_t Count>
auto readComponents(lua_State* iState, const std::array<float, Count>& iFallback) -> std::array<float, Count> {
	auto values = iFallback;
	if (lua_type(iState, -1) != LUA_TTABLE)
		return values;
	for (size_t index = 0; index < Count; ++index) {
		lua_rawgeti(iState, -1, static_cast<int>(index) + 1);
		if (lua_isnumber(iState, -1) != 0)
			values[index] = static_cast<float>(lua_tonumber(iState, -1));
		lua_pop(iState, 1);
	}
	return values;
}

// The value of the declared type read from the top of the stack.
auto readValue(lua_State* iState, const ScriptPropertyType iType) -> ScriptValue {
	switch (iType) {
		case ScriptPropertyType::Float:
			return lua_isnumber(iState, -1) != 0 ? static_cast<float>(lua_tonumber(iState, -1)) : 0.0f;
		case ScriptPropertyType::Int:
			return isInteger(iState, -1) ? static_cast<int64_t>(toInteger(iState, -1)) : int64_t{0};
		case ScriptPropertyType::String:
			return lua_isstring(iState, -1) != 0 ? std::string(lua_tostring(iState, -1)) : std::string{};
		case ScriptPropertyType::Bool:
			return lua_isboolean(iState, -1) != 0 ? lua_toboolean(iState, -1) != 0 : false;
		case ScriptPropertyType::Color:
			return readComponents<4>(iState, {1.f, 1.f, 1.f, 1.f});
		case ScriptPropertyType::Vec2:
			return readComponents<2>(iState, {0.f, 0.f});
		case ScriptPropertyType::Vec3:
			return readComponents<3>(iState, {0.f, 0.f, 0.f});
		case ScriptPropertyType::Entity:
			return readEntityDefault(iState);
		case ScriptPropertyType::Numbers:
			{
				std::vector<double> numbers;
				if (lua_type(iState, -1) == LUA_TTABLE) {
					for (int64_t index = 1;; ++index) {
						lua_rawgeti(iState, -1, static_cast<int>(index));
						const bool isNumber = lua_isnumber(iState, -1) != 0;
						if (isNumber)
							numbers.push_back(static_cast<double>(lua_tonumber(iState, -1)));
						lua_pop(iState, 1);
						if (!isNumber)
							break;
					}
				}
				return numbers;
			}
		case ScriptPropertyType::Strings:
			{
				std::vector<std::string> strings;
				if (lua_type(iState, -1) == LUA_TTABLE) {
					for (int64_t index = 1;; ++index) {
						lua_rawgeti(iState, -1, static_cast<int>(index));
						const bool isString = lua_type(iState, -1) == LUA_TSTRING;
						if (isString)
							strings.emplace_back(lua_tostring(iState, -1));
						lua_pop(iState, 1);
						if (!isString)
							break;
					}
				}
				return strings;
			}
	}
	return 0.0f;
}

auto readOptionalNumber(lua_State* iState, const int iEntryIndex, const char* iKey) -> std::optional<float> {
	rawField(iState, iEntryIndex, iKey);
	std::optional<float> number;
	if (lua_isnumber(iState, -1) != 0)
		number = static_cast<float>(lua_tonumber(iState, -1));
	lua_pop(iState, 1);
	return number;
}

auto parseProperty(lua_State* iState, const int iEntryIndex) -> ScriptProperty {
	std::string name;
	rawField(iState, iEntryIndex, "name");
	if (lua_isstring(iState, -1) != 0)
		name = lua_tostring(iState, -1);
	lua_pop(iState, 1);
	auto type = ScriptPropertyType::Float;
	rawField(iState, iEntryIndex, "type");
	if (lua_isstring(iState, -1) != 0)
		type = ScriptEngine::parsePropertyType(lua_tostring(iState, -1)).value_or(ScriptPropertyType::Float);
	lua_pop(iState, 1);
	rawField(iState, iEntryIndex, "default");
	ScriptValue value = readValue(iState, type);
	lua_pop(iState, 1);
	// Built in one go: GCC 15 reports a false -Wfree-nonheap-object on a copy assignment of the variant.
	return ScriptProperty{.name = std::move(name),
						  .type = type,
						  .value = value,
						  .defaultValue = std::move(value),
						  .min = readOptionalNumber(iState, iEntryIndex, "min"),
						  .max = readOptionalNumber(iState, iEntryIndex, "max"),
						  .step = readOptionalNumber(iState, iEntryIndex, "step")};
}

auto readProperties(lua_State* iState) -> std::vector<ScriptProperty> {
	lua_pushglobaltable(iState);
	if (rawField(iState, -1, "properties") != LUA_TTABLE) {
		lua_pop(iState, 2);
		return {};
	}
	const int tableIndex = lua_gettop(iState);
	std::vector<ScriptProperty> props;
	lua_pushnil(iState);
	while (lua_next(iState, tableIndex) != 0) {
		if (lua_type(iState, -1) == LUA_TTABLE) {
			if (auto prop = parseProperty(iState, lua_gettop(iState)); !prop.name.empty())
				props.push_back(std::move(prop));
		}
		lua_pop(iState, 1);
	}
	lua_pop(iState, 2);
	return props;
}

auto readComponents(lua_State* iState) -> std::vector<ScriptComponentDeclaration> {
	lua_pushglobaltable(iState);
	if (rawField(iState, -1, "components") != LUA_TTABLE) {
		lua_pop(iState, 2);
		return {};
	}
	const int tableIndex = lua_gettop(iState);
	std::vector<ScriptComponentDeclaration> components;
	lua_pushnil(iState);
	while (lua_next(iState, tableIndex) != 0) {
		if (lua_type(iState, -2) == LUA_TSTRING && lua_type(iState, -1) == LUA_TTABLE) {
			ScriptComponentDeclaration component{.key = lua_tostring(iState, -2), .fields = {}};
			const int fieldsIndex = lua_gettop(iState);
			for (int index = 1;; ++index) {
				if (lua_rawgeti(iState, fieldsIndex, index) != LUA_TTABLE) {
					lua_pop(iState, 1);
					break;
				}
				if (auto field = parseProperty(iState, lua_gettop(iState)); !field.name.empty())
					component.fields.push_back(std::move(field));
				lua_pop(iState, 1);
			}
			components.push_back(std::move(component));
		}
		lua_pop(iState, 1);
	}
	lua_pop(iState, 2);
	std::ranges::sort(components, {}, &ScriptComponentDeclaration::key);
	return components;
}

auto readFunctions(lua_State* iState) -> std::vector<ScriptFunction> {
	std::vector<ScriptFunction> functions;
	lua_pushglobaltable(iState);
	const int tableIndex = lua_gettop(iState);
	lua_pushnil(iState);
	while (lua_next(iState, tableIndex) != 0) {
		if (lua_type(iState, -2) == LUA_TSTRING && lua_type(iState, -1) == LUA_TFUNCTION) {
			const std::string name = lua_tostring(iState, -2);
			lua_Debug info{};
			if (lua_getinfo(iState, -1, "s", &info) != 0 && std::string_view{info.what} == "Lua")
				functions.push_back({.name = name, .line = static_cast<uint32_t>(std::max(info.linedefined, 0))});
		}
		lua_pop(iState, 1);
	}
	lua_pop(iState, 1);
	std::ranges::sort(functions, [](const ScriptFunction& iLeft, const ScriptFunction& iRight) -> bool {
		return iLeft.line != iRight.line ? iLeft.line < iRight.line : iLeft.name < iRight.name;
	});
	return functions;
}

}// namespace

auto LuaEngine::readDeclaredProperties() const -> std::vector<ScriptProperty> {
	return mp_state != nullptr ? readProperties(mp_state) : std::vector<ScriptProperty>{};
}

auto ScriptEngine::propertyTypeName(const ScriptPropertyType iType) -> std::string_view {
	switch (iType) {
		case ScriptPropertyType::Float:
			return "float";
		case ScriptPropertyType::Int:
			return "int";
		case ScriptPropertyType::String:
			return "string";
		case ScriptPropertyType::Bool:
			return "bool";
		case ScriptPropertyType::Color:
			return "color";
		case ScriptPropertyType::Vec2:
			return "vec2";
		case ScriptPropertyType::Vec3:
			return "vec3";
		case ScriptPropertyType::Entity:
			return "entity";
		case ScriptPropertyType::Numbers:
			return "numbers";
		case ScriptPropertyType::Strings:
			return "strings";
	}
	return "float";
}

auto ScriptEngine::parsePropertyType(const std::string_view iName) -> std::optional<ScriptPropertyType> {
	for (const auto type:
		 {ScriptPropertyType::Float, ScriptPropertyType::Int, ScriptPropertyType::String, ScriptPropertyType::Bool,
		  ScriptPropertyType::Color, ScriptPropertyType::Vec2, ScriptPropertyType::Vec3, ScriptPropertyType::Entity,
		  ScriptPropertyType::Numbers, ScriptPropertyType::Strings}) {
		if (propertyTypeName(type) == iName)
			return type;
	}
	return std::nullopt;
}

auto ScriptEngine::defaultValueFor(const ScriptPropertyType iType) -> ScriptValue {
	switch (iType) {
		case ScriptPropertyType::Float:
			return 0.0f;
		case ScriptPropertyType::Int:
			return int64_t{0};
		case ScriptPropertyType::String:
			return std::string{};
		case ScriptPropertyType::Bool:
			return false;
		case ScriptPropertyType::Color:
			return std::array<float, 4>{1.f, 1.f, 1.f, 1.f};
		case ScriptPropertyType::Vec2:
			return std::array<float, 2>{};
		case ScriptPropertyType::Vec3:
			return std::array<float, 3>{};
		case ScriptPropertyType::Entity:
			return uint64_t{0};
		case ScriptPropertyType::Numbers:
			return std::vector<double>{};
		case ScriptPropertyType::Strings:
			return std::vector<std::string>{};
	}
	return 0.0f;
}

auto ScriptEngine::extractFunctions(const std::filesystem::path& iPath) -> std::vector<ScriptFunction> {
	const LuaEngine tempEngine;
	if (!tempEngine.isValid() || !tempEngine.loadScript(iPath))
		return {};
	return readFunctions(tempEngine.getState());
}

auto ScriptEngine::extractFunctionsFromBuffer(const std::vector<uint8_t>& iData, const std::string& iName)
		-> std::vector<ScriptFunction> {
	const LuaEngine tempEngine;
	if (!tempEngine.isValid() || !tempEngine.loadBuffer(iData, iName))
		return {};
	return readFunctions(tempEngine.getState());
}

auto ScriptEngine::getHookNames() -> const std::vector<std::string>& {
	static const std::vector<std::string> names{
			"on_create",       "on_update",         "on_late_update",     "on_tick",          "on_destroy",
			"on_collision",    "on_collision_exit", "on_trigger_enter",   "on_trigger_exit",  "on_triggered",
			"on_interact",     "on_timer",          "on_demoted",         "on_promoted",      "on_coarse_tick",
			"on_joint_break",  "on_player_join",    "on_player_leave",    "on_lobby_changed", "on_match_start",
			"on_desync",       "on_disconnected",   "on_scene_load",      "on_entity_spawn",  "on_entity_destroy",
			"on_block_broken", "on_block_placed",   "on_subspace_change", "on_text_link",     "on_physics_invalid"};
	return names;
}

auto ScriptEngine::extractComponentsFromBuffer(const std::vector<uint8_t>& iData, const std::string& iName)
		-> std::vector<ScriptComponentDeclaration> {
	const LuaEngine tempEngine;
	if (!tempEngine.isValid() || !tempEngine.loadBuffer(iData, iName))
		return {};
	return readComponents(tempEngine.getState());
}

auto ScriptEngine::extractProperties(const std::filesystem::path& iPath) -> std::vector<ScriptProperty> {
	const LuaEngine tempEngine;
	if (!tempEngine.isValid() || !tempEngine.loadScript(iPath))
		return {};
	return readProperties(tempEngine.getState());
}

auto ScriptEngine::extractPropertiesFromBuffer(const std::vector<uint8_t>& iData, const std::string& iName)
		-> std::vector<ScriptProperty> {
	const LuaEngine tempEngine;
	if (!tempEngine.isValid() || !tempEngine.loadBuffer(iData, iName))
		return {};
	return readProperties(tempEngine.getState());
}

void ScriptEngine::setDefaultQuotas(const ScriptQuotas& iQuotas) { defaultQuotas() = iQuotas; }

namespace {
auto gcSettings() -> ScriptGcSettings& {
	static ScriptGcSettings settings;
	return settings;
}
}// namespace

auto ScriptGcSettings::clamped() const -> ScriptGcSettings {
	return {.goal = std::clamp(goal, minGoal, maxGoal), .stepSizeKb = std::clamp(stepSizeKb, 1u, maxStepSizeKb)};
}

void ScriptEngine::setGcSettings(const ScriptGcSettings& iSettings) { gcSettings() = iSettings.clamped(); }

auto ScriptEngine::getGcSettings() -> ScriptGcSettings { return gcSettings(); }

auto ScriptEngine::isNativeCodeSupported() -> bool { return LuaEngine::isNativeCodeSupported(); }

auto ScriptEngine::getDefaultQuotas() -> ScriptQuotas { return defaultQuotas(); }

}// namespace owl::script
