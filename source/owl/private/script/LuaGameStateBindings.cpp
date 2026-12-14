/**
 * @file LuaGameStateBindings.cpp
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "LuaBindingGroups.h"

#include "EntityHandle.h"
#include "LuaBindingHelpers.h"
#include "LuaNetBindings.h"
#include "app/Application.h"
#include "app/EngineContext.h"
#include "core/Core.h"
#include "core/Macros.h"
#include "core/external/lua.h"
#include "core/utils/LookupTable.h"
#include "data/assets/AssetReference.h"
#include "data/assets/AssetSearchPaths.h"
#include "data/assets/pack/ExtensionRegistry.h"
#include "data/assets/pack/ModManager.h"
#include "data/dialogue/DialogueLibrary.h"
#include "data/table/DataTableLibrary.h"
#include "input/ActionFrame.h"
#include "input/Gamepad.h"
#include "input/Input.h"
#include "input/InputFrame.h"
#include "math/RandomStream.h"
#include "math/elementaryFunctions.h"
#include "physics/PhysicCommand.h"
#include "renderer/MeshCache.h"
#include "renderer/Renderer.h"
#include "renderer/RendererIsometricLayer.h"
#include "renderer/RendererParticles.h"
#include "scene/ComponentRegistry.h"
#include "scene/Entity.h"
#include "scene/PrefabSerializer.h"
#include "scene/SaveManager.h"
#include "scene/Scene.h"
#include "scene/ScenePicking.h"
#include "scene/ScreenTransition.h"
#include "scene/ScriptedComponents.h"
#include "scene/SequencePlayback.h"
#include "scene/SettingsManager.h"
#include "scene/TilemapTerrain.h"
#include "scene/UiInputSystem.h"
#include "scene/WorldStreamer.h"
#include "scene/ai/BehaviourTreeInstance.h"
#include "scene/component/components.h"
#include "scene/nav/NavBake.h"
#include "scene/nav/NavWorld.h"
#include "scene/nav/Pathfinder.h"
#include "scene/nav/WalkQueries.h"
#include "scene/pcg/PcgTilemap.h"
#include "scene/ui/HudLayout.h"
#include "script/LuaEngine.h"
#include "script/LuaValues.h"
#include "script/ScriptEngine.h"
#include "sound/Bus.h"
#include "sound/SoundHelper.h"
#include "sound/SoundSystem.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <format>
#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace owl::script {

using namespace detail;

namespace {
auto settingsOf(lua_State* iState) -> scene::SettingsManager* {
	auto* context = contextOf(iState);
	return context != nullptr ? &context->getSettings() : nullptr;
}

auto luaGamestateSet(lua_State* iState) -> int {
	auto* activeScene = getBoundScene(iState);
	if (activeScene == nullptr)
		return 0;
	const char* key = luaL_checkstring(iState, 1);
	// A string stays a string even when it reads as a number ("0101" would become a float).
	if (lua_isboolean(iState, 2) != 0)
		activeScene->getGameState().set(key, lua_toboolean(iState, 2) != 0);
	else if (isInteger(iState, 2))
		activeScene->getGameState().set(key, static_cast<int64_t>(toInteger(iState, 2)));
	else if (lua_type(iState, 2) == LUA_TNUMBER)
		activeScene->getGameState().set(key, static_cast<float>(lua_tonumber(iState, 2)));
	else if (lua_type(iState, 2) == LUA_TSTRING)
		activeScene->getGameState().set(key, std::string(lua_tostring(iState, 2)));
	return 0;
}

auto luaGamestateGet(lua_State* iState) -> int {
	auto* activeScene = getBoundScene(iState);
	if (activeScene == nullptr) {
		lua_pushnil(iState);
		return 1;
	}
	const char* key = luaL_checkstring(iState, 1);
	const auto val = activeScene->getGameState().get(key);
	if (!val.has_value()) {
		// Return default (arg 2) or nil.
		if (lua_gettop(iState) >= 2) {
			lua_pushvalue(iState, 2);
		} else {
			lua_pushnil(iState);
		}
		return 1;
	}
	std::visit(
			[iState]<typename T0>(const T0& iVal) -> void {
				using T = std::decay_t<T0>;
				if constexpr (std::is_same_v<T, int64_t>)
					pushInteger(iState, static_cast<int64_t>(iVal));
				else if constexpr (std::is_same_v<T, float>)
					lua_pushnumber(iState, static_cast<lua_Number>(iVal));
				else if constexpr (std::is_same_v<T, std::string>)
					lua_pushstring(iState, iVal.c_str());
				else if constexpr (std::is_same_v<T, bool>)
					lua_pushboolean(iState, iVal ? 1 : 0);
			},
			val.value());
	return 1;
}

auto luaGamestateRemove(lua_State* iState) -> int {
	auto* activeScene = getBoundScene(iState);
	if (activeScene != nullptr)
		activeScene->getGameState().remove(luaL_checkstring(iState, 1));
	return 0;
}

auto luaGamestateClear([[maybe_unused]] lua_State* iState) -> int {// NOLINT(readability-non-const-parameter)
	auto* activeScene = getBoundScene(iState);
	if (activeScene != nullptr)
		activeScene->getGameState().clear();
	return 0;
}

auto luaSaveSaveGame(lua_State* iState) -> int {
	auto* activeScene = getBoundScene(iState);
	if (activeScene == nullptr)
		return 0;
	const auto slot = static_cast<uint32_t>(checkInteger(iState, 1));
	// Deferred save — handled by RunnerLayer/EditorLayer after onUpdateRuntime.
	activeScene->saveLoadRequest.pending = true;
	activeScene->saveLoadRequest.isLoad = false;
	activeScene->saveLoadRequest.slot = slot;
	return 0;
}

auto luaSaveLoadGame(lua_State* iState) -> int {
	auto* activeScene = getBoundScene(iState);
	if (activeScene == nullptr)
		return 0;
	const auto slot = static_cast<uint32_t>(checkInteger(iState, 1));
	activeScene->saveLoadRequest.pending = true;
	activeScene->saveLoadRequest.isLoad = true;
	activeScene->saveLoadRequest.slot = slot;
	return 0;
}

auto luaSaveHasSave(lua_State* iState) -> int {
	const auto slot = static_cast<uint32_t>(checkInteger(iState, 1));
	lua_pushboolean(iState, scene::SaveManager::hasSave(slot) ? 1 : 0);
	return 1;
}

auto luaSaveDeleteSave(lua_State* iState) -> int {
	const auto slot = static_cast<uint32_t>(checkInteger(iState, 1));
	scene::SaveManager::deleteSave(slot);
	return 0;
}

auto luaSaveListSaves(lua_State* iState) -> int {
	const auto saves = scene::SaveManager::listSaves();
	lua_newtable(iState);
	for (size_t i = 0; i < saves.size(); ++i) {
		lua_newtable(iState);
		pushInteger(iState, static_cast<int64_t>(saves[i].slot));
		lua_setfield(iState, -2, "slot");
		lua_pushstring(iState, saves[i].timestamp.c_str());
		lua_setfield(iState, -2, "timestamp");
		lua_pushstring(iState, saves[i].scenePath.c_str());
		lua_setfield(iState, -2, "scene");
		lua_rawseti(iState, -2, static_cast<int>(i) + 1);
	}
	return 1;
}

auto luaSaveWritePrefab(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	const char* name = luaL_checkstring(iState, 2);
	const auto* activeScene = getBoundScene(iState);
	const auto path = activeScene != nullptr && entity ? scene::SaveManager::writePrefab(*entity, *activeScene, name)
													   : std::nullopt;
	if (!path) {
		lua_pushnil(iState);
		return 1;
	}
	lua_pushlstring(iState, path->data(), path->size());
	return 1;
}

auto luaSaveListPrefabs(lua_State* iState) -> int {
	const auto names = scene::SaveManager::listPrefabs();
	lua_createtable(iState, static_cast<int>(names.size()), 0);
	for (size_t i = 0; i < names.size(); ++i) {
		lua_createtable(iState, 0, 2);
		lua_pushstring(iState, names[i].c_str());
		lua_setfield(iState, -2, "name");
		const auto path = std::format("{}{}.owlprefab", scene::SaveManager::g_userPrefabScheme, names[i]);
		lua_pushlstring(iState, path.data(), path.size());
		lua_setfield(iState, -2, "path");
		lua_rawseti(iState, -2, static_cast<int>(i) + 1);
	}
	return 1;
}

auto luaSaveDeletePrefab(lua_State* iState) -> int {
	lua_pushboolean(iState, scene::SaveManager::deletePrefab(luaL_checkstring(iState, 1)) ? 1 : 0);
	return 1;
}

auto luaSettingsSet(lua_State* iState) -> int {
	const char* key = luaL_checkstring(iState, 1);
	auto* settings = settingsOf(iState);
	if (settings == nullptr)
		return 0;
	// A string stays a string even when it reads as a number ("0101" would become a float).
	if (lua_isboolean(iState, 2) != 0)
		settings->set(key, lua_toboolean(iState, 2) != 0);
	else if (isInteger(iState, 2))
		settings->set(key, static_cast<int64_t>(toInteger(iState, 2)));
	else if (lua_type(iState, 2) == LUA_TNUMBER)
		settings->set(key, static_cast<float>(lua_tonumber(iState, 2)));
	else if (lua_type(iState, 2) == LUA_TSTRING)
		settings->set(key, std::string(lua_tostring(iState, 2)));
	return 0;
}

auto luaLocaleGetLanguage(lua_State* iState) -> int {
	const auto* context = contextOf(iState);
	lua_pushstring(iState, context != nullptr ? context->getLanguage().c_str() : "");
	return 1;
}

auto luaLocaleSetLanguage(lua_State* iState) -> int {
	const char* code = luaL_checkstring(iState, 1);
	auto* context = contextOf(iState);
	if (context == nullptr)
		return 0;
	context->setLanguage(code);
	context->getSettings().set(scene::SettingsManager::KeyLanguage, context->getLanguage());
	return 0;
}

auto luaLocaleGetLanguages(lua_State* iState) -> int {
	const auto* context = contextOf(iState);
	lua_newtable(iState);
	if (context == nullptr)
		return 1;
	const auto& languages = context->getLocalisation().languages;
	for (size_t i = 0; i < languages.size(); ++i) {
		lua_newtable(iState);
		lua_pushstring(iState, languages[i].code.c_str());
		lua_setfield(iState, -2, "code");
		lua_pushstring(iState, languages[i].name.c_str());
		lua_setfield(iState, -2, "name");
		lua_rawseti(iState, -2, static_cast<int>(i) + 1);
	}
	return 1;
}

auto luaSettingsGet(lua_State* iState) -> int {
	const char* key = luaL_checkstring(iState, 1);
	const auto* settings = settingsOf(iState);
	const auto val = settings != nullptr ? settings->get(key) : std::nullopt;
	if (!val.has_value()) {
		if (lua_gettop(iState) >= 2)
			lua_pushvalue(iState, 2);
		else
			lua_pushnil(iState);
		return 1;
	}
	std::visit(
			[iState]<typename T0>(const T0& iValue) -> void {
				using T = std::decay_t<T0>;
				if constexpr (std::is_same_v<T, int64_t>)
					pushInteger(iState, static_cast<int64_t>(iValue));
				else if constexpr (std::is_same_v<T, float>)
					lua_pushnumber(iState, static_cast<lua_Number>(iValue));
				else if constexpr (std::is_same_v<T, std::string>)
					lua_pushstring(iState, iValue.c_str());
				else if constexpr (std::is_same_v<T, bool>)
					lua_pushboolean(iState, iValue ? 1 : 0);
			},
			val.value());
	return 1;
}

auto luaSettingsSave(lua_State* iState) -> int {
	const auto* settings = settingsOf(iState);
	lua_pushboolean(iState, settings != nullptr && settings->saveUserSettings() ? 1 : 0);
	return 1;
}

auto luaSettingsLoad(lua_State* iState) -> int {
	if (auto* settings = settingsOf(iState); settings != nullptr)
		settings->loadUserSettings();
	return 0;
}

auto luaSettingsReset(lua_State* iState) -> int {
	const char* key = luaL_checkstring(iState, 1);
	if (auto* settings = settingsOf(iState); settings != nullptr)
		settings->resetToDefault(key);
	return 0;
}

auto luaSettingsResetAll(lua_State* iState) -> int {
	if (auto* settings = settingsOf(iState); settings != nullptr)
		settings->resetAllToDefaults();
	return 0;
}

auto luaSettingsApply(lua_State* iState) -> int {
	if (const auto* settings = settingsOf(iState); settings != nullptr)
		settings->applyBuiltins();
	return 0;
}

using enum LuaType;

}// namespace

namespace detail {
auto luaLocaleTr(lua_State* iState) -> int {
	size_t length = 0;
	const char* key = luaL_checklstring(iState, 1, &length);
	const auto* context = contextOf(iState);
	const auto text = context != nullptr ? context->translate({key, length}) : std::string_view{key, length};
	lua_pushlstring(iState, text.data(), text.size());
	return 1;
}
}// namespace detail

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wmissing-designated-field-initializers")
OWL_DIAG_DISABLE_GCC("-Wmissing-field-initializers")
void appendGameStateBindings(std::vector<LuaBinding>& ioBindings) {
	// clang-format off
	std::vector<LuaBinding> bindings{
		{.table = "gamestate", .name = "set", .function = guarded<luaGamestateSet>,
		 .description = "Store a value (integer, number, string or boolean) kept across levels and in saves.",
		 .params = {{"key", String}, {"value", Any}}},
		{.table = "gamestate", .name = "get", .function = guarded<luaGamestateGet>,
		 .description = "Stored value, or `default` (nil when absent) when the key is missing.",
		 .params = {{"key", String}, {"default", Any, true}}, .returns = {{"value", Any}}},
		{.table = "gamestate", .name = "remove", .function = guarded<luaGamestateRemove>,
		 .description = "Remove a key.", .params = {{"key", String}}},
		{.table = "gamestate", .name = "clear", .function = guarded<luaGamestateClear>,
		 .description = "Remove every key."},
		{.table = "save", .name = "save_game", .function = guarded<luaSaveSaveGame>,
		 .description = "Save the level and the game state to a slot after this frame.", .params = {{"slot", Integer}}},
		{.table = "save", .name = "load_game", .function = guarded<luaSaveLoadGame>,
		 .description = "Load a slot after this frame; the level keeps running when the slot does not load.",
		 .params = {{"slot", Integer}}},
		{.table = "save", .name = "has_save", .function = blocking<luaSaveHasSave>,
		 .description = "Whether a slot holds a save.", .params = {{"slot", Integer}}, .returns = {{"exists", Boolean}}},
		{.table = "save", .name = "delete_save", .function = blocking<luaSaveDeleteSave>,
		 .description = "Delete the save of a slot.", .params = {{"slot", Integer}}},
		{.table = "save", .name = "list_saves", .function = blocking<luaSaveListSaves>,
		 .description = "Every save, as a list of `{slot, timestamp, scene}`.", .returns = {{"saves", Table}}},
		{.table = "save", .name = "write_prefab", .function = blocking<luaSaveWritePrefab>,
		 .description = "Write the entity and its children as a prefab of the game (`prefabs/` of its user directory, "
						"replacing one of that name), its root at its world place; the path for `scene.spawn_prefab`, nil "
						"when the name (letters, digits, `_`, `-`) or the entity is refused.",
		 .params = {{"entity_id", Entity}, {"name", String}}, .returns = {{"path", String}}},
		{.table = "save", .name = "list_prefabs", .function = blocking<luaSaveListPrefabs>,
		 .description = "Every prefab the game wrote, as a list of `{name, path}` sorted by name.",
		 .returns = {{"prefabs", Table}}},
		{.table = "save", .name = "delete_prefab", .function = blocking<luaSaveDeletePrefab>,
		 .description = "Delete a prefab the game wrote; false when there was none.", .params = {{"name", String}},
		 .returns = {{"done", Boolean}}},
		{.table = "locale", .name = "tr", .function = guarded<luaLocaleTr>,
		 .description = "Text of a key in the language of the game, else in the fallback language, else the key; "
						"also the global `tr`.",
		 .params = {{"key", String}}, .returns = {{"text", String}}},
		{.table = "locale", .name = "get_language", .function = guarded<luaLocaleGetLanguage>,
		 .description = "Code of the language of the texts (`en`), empty when the game has none.",
		 .returns = {{"code", String}}},
		{.table = "locale", .name = "set_language", .function = guarded<luaLocaleSetLanguage>,
		 .description = "Show the texts in a language (an unknown one falls back) and keep it in the `language` setting.",
		 .params = {{"code", String}}},
		{.table = "locale", .name = "get_languages", .function = guarded<luaLocaleGetLanguages>,
		 .description = "Languages of the game, as a list of `{code, name}`.", .returns = {{"languages", Table}}},
		{.table = "settings", .name = "get", .function = guarded<luaSettingsGet>,
		 .description = "Setting value: user override, else game default, else `default` (nil when absent).",
		 .params = {{"key", String}, {"default", Any, true}}, .returns = {{"value", Any}}},
		{.table = "settings", .name = "set", .function = guarded<luaSettingsSet>,
		 .description = "Set a user override (integer, number, string or boolean).",
		 .params = {{"key", String}, {"value", Any}}},
		{.table = "settings", .name = "save", .function = blocking<luaSettingsSave>,
		 .description = "Write the user overrides to `settings.yml`.", .returns = {{"ok", Boolean}}},
		{.table = "settings", .name = "load", .function = blocking<luaSettingsLoad>,
		 .description = "Reload the user overrides from `settings.yml`."},
		{.table = "settings", .name = "reset", .function = guarded<luaSettingsReset>,
		 .description = "Remove a user override (back to the game default).", .params = {{"key", String}}},
		{.table = "settings", .name = "reset_all", .function = guarded<luaSettingsResetAll>,
		 .description = "Remove every user override."},
		{.table = "settings", .name = "apply", .function = blocking<luaSettingsApply>,
		 .description = "Apply the built-in keys to the window and the sound."},
	};
	// clang-format on
	ioBindings.insert(ioBindings.end(), std::make_move_iterator(bindings.begin()),
					  std::make_move_iterator(bindings.end()));
}
OWL_DIAG_POP

}// namespace owl::script
