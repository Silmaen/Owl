/**
 * @file LuaStoreBindings.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "LuaBindingGroups.h"

#include "LuaBindingHelpers.h"
#include "app/EngineContext.h"
#include "core/Macros.h"
#include "core/external/lua.h"
#include "platform/Storefront.h"
#include "script/LuaEngine.h"

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace owl::script {

using namespace detail;

namespace {

// The storefront of the bound scene's engine context, null without one.
auto storeOf(lua_State* iState) -> platform::Storefront* {
	auto* context = contextOf(iState);
	return context != nullptr ? &context->getStorefront() : nullptr;
}

auto luaStoreGetName(lua_State* iState) -> int {
	const auto* store = storeOf(iState);
	const auto name = store != nullptr ? store->getName() : std::string{};
	lua_pushlstring(iState, name.data(), name.size());
	return 1;
}

auto luaStoreIsAvailable(lua_State* iState) -> int {
	const auto* store = storeOf(iState);
	lua_pushboolean(iState, store != nullptr && store->isAvailable() ? 1 : 0);
	return 1;
}

auto luaStoreUnlockAchievement(lua_State* iState) -> int {
	const std::string id = luaL_checkstring(iState, 1);
	auto* store = storeOf(iState);
	lua_pushboolean(iState, store != nullptr && store->unlockAchievement(id) ? 1 : 0);
	return 1;
}

auto luaStoreIsAchievementUnlocked(lua_State* iState) -> int {
	const std::string id = luaL_checkstring(iState, 1);
	const auto* store = storeOf(iState);
	lua_pushboolean(iState, store != nullptr && store->isAchievementUnlocked(id) ? 1 : 0);
	return 1;
}

auto luaStoreSetStat(lua_State* iState) -> int {
	const std::string name = luaL_checkstring(iState, 1);
	const double value = luaL_checknumber(iState, 2);
	auto* store = storeOf(iState);
	lua_pushboolean(iState, store != nullptr && store->setStat(name, value) ? 1 : 0);
	return 1;
}

auto luaStoreGetStat(lua_State* iState) -> int {
	const std::string name = luaL_checkstring(iState, 1);
	const auto* store = storeOf(iState);
	const auto value = store != nullptr ? store->getStat(name) : std::nullopt;
	if (!value.has_value()) {
		lua_pushnil(iState);
		return 1;
	}
	lua_pushnumber(iState, *value);
	return 1;
}

auto luaStoreWriteCloud(lua_State* iState) -> int {
	const std::string name = luaL_checkstring(iState, 1);
	size_t length = 0;
	const char* text = luaL_checklstring(iState, 2, &length);
	auto* store = storeOf(iState);
	const std::span<const uint8_t> data{reinterpret_cast<const uint8_t*>(text), length};
	lua_pushboolean(iState, store != nullptr && store->writeCloudFile(name, data) ? 1 : 0);
	return 1;
}

auto luaStoreReadCloud(lua_State* iState) -> int {
	const std::string name = luaL_checkstring(iState, 1);
	const auto* store = storeOf(iState);
	const auto data = store != nullptr ? store->readCloudFile(name) : std::nullopt;
	if (!data.has_value()) {
		lua_pushnil(iState);
		return 1;
	}
	lua_pushlstring(iState, reinterpret_cast<const char*>(data->data()), data->size());
	return 1;
}

auto luaStoreSetPresence(lua_State* iState) -> int {
	const std::string key = luaL_checkstring(iState, 1);
	const std::string value = luaL_optstring(iState, 2, "");
	auto* store = storeOf(iState);
	lua_pushboolean(iState, store != nullptr && store->setPresence(key, value) ? 1 : 0);
	return 1;
}

auto luaStoreOpenOverlay(lua_State* iState) -> int {
	const std::string page = luaL_optstring(iState, 1, "");
	auto* store = storeOf(iState);
	lua_pushboolean(iState, store != nullptr && store->openOverlay(page) ? 1 : 0);
	return 1;
}

auto luaStoreIsOverlayActive(lua_State* iState) -> int {
	const auto* store = storeOf(iState);
	lua_pushboolean(iState, store != nullptr && store->isOverlayActive() ? 1 : 0);
	return 1;
}

using enum LuaType;

}// namespace

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wmissing-designated-field-initializers")
OWL_DIAG_DISABLE_GCC("-Wmissing-field-initializers")
void appendStoreBindings(std::vector<LuaBinding>& ioBindings) {
	// clang-format off
	std::vector<LuaBinding> bindings{
		{.table = "store", .name = "get_name", .function = guarded<luaStoreGetName>,
		 .description = "Name of the game store the game runs under (`Steam`), empty without one.",
		 .returns = {{"name", String}}},
		{.table = "store", .name = "is_available", .function = guarded<luaStoreIsAvailable>,
		 .description = "Whether a store answers: its client runs and the player is signed in. The other functions "
						"do nothing and answer false or nil without one.",
		 .returns = {{"available", Boolean}}},
		{.table = "store", .name = "unlock_achievement", .function = guarded<luaStoreUnlockAchievement>,
		 .description = "Unlock an achievement of the store; false when the store did not take it.",
		 .params = {{"id", String}}, .returns = {{"done", Boolean}}},
		{.table = "store", .name = "is_achievement_unlocked", .function = guarded<luaStoreIsAchievementUnlocked>,
		 .description = "Whether an achievement is unlocked.",
		 .params = {{"id", String}}, .returns = {{"unlocked", Boolean}}},
		{.table = "store", .name = "set_stat", .function = guarded<luaStoreSetStat>,
		 .description = "Set a statistic of the store; false when the store did not take it.",
		 .params = {{"name", String}, {"value", Number}}, .returns = {{"done", Boolean}}},
		{.table = "store", .name = "get_stat", .function = guarded<luaStoreGetStat>,
		 .description = "A statistic of the store, nil when it has none.",
		 .params = {{"name", String}}, .returns = {{"value", Number}}},
		{.table = "store", .name = "write_cloud", .function = guarded<luaStoreWriteCloud>,
		 .description = "Write a file, the text given, in the cloud of the player; false when the store did not take it.",
		 .params = {{"name", String}, {"data", String}}, .returns = {{"done", Boolean}}},
		{.table = "store", .name = "read_cloud", .function = guarded<luaStoreReadCloud>,
		 .description = "The content of a file of the cloud of the player, nil when it has none.",
		 .params = {{"name", String}}, .returns = {{"data", String}}},
		{.table = "store", .name = "set_presence", .function = guarded<luaStoreSetPresence>,
		 .description = "Set a rich presence entry, what friends see the player doing; an empty value clears it.",
		 .params = {{"key", String}, {"value", String, true}}, .returns = {{"done", Boolean}}},
		{.table = "store", .name = "open_overlay", .function = guarded<luaStoreOpenOverlay>,
		 .description = "Open a page of the store overlay (`friends`, `achievements`, ... the pages the store knows).",
		 .params = {{"page", String, true}}, .returns = {{"opened", Boolean}}},
		{.table = "store", .name = "is_overlay_active", .function = guarded<luaStoreIsOverlayActive>,
		 .description = "Whether the store overlay is in front of the game: a game pauses itself then.",
		 .returns = {{"active", Boolean}}},
	};
	// clang-format on
	ioBindings.insert(ioBindings.end(), std::make_move_iterator(bindings.begin()),
					  std::make_move_iterator(bindings.end()));
}
OWL_DIAG_POP

}// namespace owl::script
