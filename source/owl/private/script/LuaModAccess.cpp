/**
 * @file LuaModAccess.cpp
 * @author Silmaen
 * @date 22/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "LuaModAccess.h"

#include "LuaBindings.h"
#include "core/external/lua.h"
#include "script/LuaEngine.h"

#include <algorithm>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace owl::script {

using data::assets::pack::ExtensionPermission;

namespace {

auto declareRules() -> std::vector<LuaAccessRule> {
	using enum ExtensionPermission;
	constexpr std::string_view game{"acts on the running game only"};
	std::vector<LuaAccessRule> rules;
	for (const auto& table: getLuaTables())
		rules.push_back({.table = table.name, .name = "*", .permission = std::nullopt, .reason = game});
	const auto set = [&rules](const std::string_view iTable, const std::string_view iName,
							  const std::optional<ExtensionPermission> iPermission,
							  const std::string_view iReason) -> void {
		const auto found = std::ranges::find_if(rules, [&](const LuaAccessRule& iRule) -> bool {
			return iRule.table == iTable && iRule.name == iName;
		});
		if (found != rules.end())
			*found = {.table = iTable, .name = iName, .permission = iPermission, .reason = iReason};
		else
			rules.push_back({.table = iTable, .name = iName, .permission = iPermission, .reason = iReason});
	};
	set("net", "*", Network, "opens, joins or talks to a network session");
	set("save", "*", UserFiles, "reads or writes the save slots and the user prefabs of the user folder");
	set("settings", "*", UserFiles, "changes the user settings, kept in the user folder");
	set("settings", "get", std::nullopt, "reads a setting");
	set("settings", "get_quality_preset", std::nullopt, "reads a setting");
	set("settings", "get_quality", std::nullopt, "reads a setting");
	set("locale", "set_language", UserFiles, "keeps the language in the user settings");
	set("mods", "apply", UserFiles, "writes the mod choices (`mods.yml`) of the user folder");
	set("mods", "add_source", UserFiles, "mounts the mods of a folder of the disk");
	set("store", "*", Store, "reaches the game store and the account of the player");
	set("store", "get_name", std::nullopt, "reads the name of the store");
	set("store", "is_available", std::nullopt, "reads whether a store runs");
	set("scene", "spawn_prefab", std::nullopt,
		"reads an asset; a `user://` prefab needs `userFiles`, checked by the function");
	return rules;
}

auto deniedCall(lua_State* iState) -> int {
	const std::string_view what = lua_tostring(iState, lua_upvalueindex(1));
	const auto permission = static_cast<ExtensionPermission>(lua_tointeger(iState, lua_upvalueindex(2)));
	raisePermissionError(iState, what, permission);
}

}// namespace

auto getLuaAccessRules() -> const std::vector<LuaAccessRule>& {
	static const std::vector<LuaAccessRule> s_rules = declareRules();
	return s_rules;
}

auto getBindingPermission(const std::string_view iTable, const std::string_view iName)
		-> std::optional<ExtensionPermission> {
	const auto& rules = getLuaAccessRules();
	if (const auto exact = std::ranges::find_if(
				rules,
				[&](const LuaAccessRule& iRule) -> bool { return iRule.table == iTable && iRule.name == iName; });
		exact != rules.end())
		return exact->permission;
	if (const auto table = std::ranges::find_if(
				rules, [&](const LuaAccessRule& iRule) -> bool { return iRule.table == iTable && iRule.name == "*"; });
		table != rules.end())
		return table->permission;
	return std::nullopt;
}

auto isPermitted(lua_State* iState, const ExtensionPermission iPermission) -> bool {
	const auto* access = LuaEngine::getModAccess(iState);
	return access == nullptr || access->granted.has(iPermission);
}

void raisePermissionError(lua_State* iState, const std::string_view iWhat, const ExtensionPermission iPermission) {
	{
		auto* access = LuaEngine::getModAccess(iState);
		const std::string packId = access != nullptr ? access->packId : std::string{"?"};
		const auto message = std::format("{}: the mod '{}' has no '{}' permission (ask for it in `permissions:` of "
										 "its manifest; the game may refuse it)",
										 iWhat, packId, data::assets::pack::getPermissionName(iPermission));
		if (access != nullptr && access->logged.emplace(iWhat).second) {
			OWL_CORE_WARN("Mods: {}.", message)
		}
		lua_pushlstring(iState, message.data(), message.size());
	}
	lua_error(iState);
}

void requirePermission(lua_State* iState, const std::string_view iWhat, const ExtensionPermission iPermission) {
	if (!isPermitted(iState, iPermission))
		raisePermissionError(iState, iWhat, iPermission);
}

void pushDeniedFunction(lua_State* iState, const std::string_view iWhat, const ExtensionPermission iPermission) {
	lua_pushlstring(iState, iWhat.data(), iWhat.size());
	lua_pushinteger(iState, static_cast<int>(iPermission));
	lua_pushcclosurek(iState, deniedCall, "denied", 2, nullptr);
}

void denyTableFunctions(lua_State* iState, const std::string_view iTable) {
	const auto* access = LuaEngine::getModAccess(iState);
	if (access == nullptr)
		return;
	for (const auto& binding: getLuaBindings()) {
		if (binding.table != iTable)
			continue;
		const auto permission = getBindingPermission(binding.table, binding.name);
		if (!permission || access->granted.has(*permission))
			continue;
		const std::string name{binding.name};
		pushDeniedFunction(iState, std::format("{}.{}", binding.table, binding.name), *permission);
		lua_setfield(iState, -2, name.c_str());
	}
}

}// namespace owl::script
