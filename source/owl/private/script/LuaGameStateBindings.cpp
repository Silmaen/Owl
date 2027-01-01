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
#include "scene/Autosave.h"
#include "scene/ComponentRegistry.h"
#include "scene/Entity.h"
#include "scene/GameState.h"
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

// NOLINTNEXTLINE(misc-no-recursion) reads a Lua value as a table value, a table too deep refused, a function dropped
auto readTableValue(lua_State* iState, const int iIndex, const size_t iDepth) -> scene::TableValue {
	using Kind = scene::TableValue::Kind;
	scene::TableValue value;
	switch (lua_type(iState, iIndex)) {
		case LUA_TBOOLEAN:
			value.kind = Kind::Boolean;
			value.boolean = lua_toboolean(iState, iIndex) != 0;
			break;
		case LUA_TNUMBER:
			if (isInteger(iState, iIndex)) {
				value.kind = Kind::Integer;
				value.integer = static_cast<int64_t>(toInteger(iState, iIndex));
			} else {
				value.kind = Kind::Number;
				value.number = static_cast<double>(lua_tonumber(iState, iIndex));
			}
			break;
		case LUA_TSTRING:
			value.kind = Kind::String;
			value.text = lua_tostring(iState, iIndex);
			break;
		case LUA_TTABLE:
			{
				if (iDepth >= scene::TableValue::g_maxDepth)
					luaL_error(iState, "gamestate: table nested deeper than %d levels (or cyclic)",
							   static_cast<int>(scene::TableValue::g_maxDepth));
				value.kind = Kind::Table;
				const auto length = static_cast<int>(lua_objlen(iState, iIndex));
				for (int i = 1; i <= length; ++i) {
					lua_rawgeti(iState, iIndex, i);
					value.items.push_back(readTableValue(iState, lua_gettop(iState), iDepth + 1));
					lua_pop(iState, 1);
				}
				lua_pushnil(iState);
				while (lua_next(iState, iIndex) != 0) {
					if (lua_type(iState, -2) == LUA_TSTRING)
						value.fields.insert_or_assign(lua_tostring(iState, -2),
													  readTableValue(iState, lua_gettop(iState), iDepth + 1));
					lua_pop(iState, 1);
				}
				break;
			}
		default:
			break;
	}
	return value;
}

// NOLINTNEXTLINE(misc-no-recursion) a table holds tables, at most TableValue::g_maxDepth deep
void pushTableValue(lua_State* iState, const scene::TableValue& iValue) {
	using Kind = scene::TableValue::Kind;
	switch (iValue.kind) {
		case Kind::Nil:
			lua_pushnil(iState);
			break;
		case Kind::Boolean:
			lua_pushboolean(iState, iValue.boolean ? 1 : 0);
			break;
		case Kind::Integer:
			pushInteger(iState, iValue.integer);
			break;
		case Kind::Number:
			lua_pushnumber(iState, static_cast<lua_Number>(iValue.number));
			break;
		case Kind::String:
			lua_pushlstring(iState, iValue.text.data(), iValue.text.size());
			break;
		case Kind::Table:
			lua_createtable(iState, static_cast<int>(iValue.items.size()), static_cast<int>(iValue.fields.size()));
			for (size_t i = 0; i < iValue.items.size(); ++i) {
				pushTableValue(iState, iValue.items[i]);
				lua_rawseti(iState, -2, static_cast<int>(i) + 1);
			}
			for (const auto& [name, field]: iValue.fields) {
				pushTableValue(iState, field);
				lua_setfield(iState, -2, name.c_str());
			}
			break;
	}
}

auto luaGamestateSet(lua_State* iState) -> int {
	auto* activeScene = getBoundScene(iState);
	if (activeScene == nullptr)
		return 0;
	const char* key = luaL_checkstring(iState, 1);
	if (lua_type(iState, 2) == LUA_TTABLE) {
		auto table = readTableValue(iState, 2, 0);
		activeScene->getGameState().remove(key);
		activeScene->getGameState().setTable(key, std::move(table));
		return 0;
	}
	if (const auto type = lua_type(iState, 2); type == LUA_TBOOLEAN || type == LUA_TNUMBER || type == LUA_TSTRING)
		activeScene->getGameState().removeTable(key);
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
	if (const auto* table = activeScene->getGameState().findTable(key); table != nullptr) {
		pushTableValue(iState, *table);
		return 1;
	}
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

auto luaSaveWriteAsync(lua_State* iState) -> int {
	auto* activeScene = getBoundScene(iState);
	if (activeScene == nullptr)
		return 0;
	const auto slot = static_cast<uint32_t>(checkInteger(iState, 1));
	// Deferred like save_game, then written by a worker of the scheduler.
	activeScene->saveLoadRequest = {.pending = true, .isLoad = false, .slot = slot, .async = true};
	return 0;
}

auto luaSavePollWrite(lua_State* iState) -> int {
	const auto slot = static_cast<uint32_t>(checkInteger(iState, 1));
	using scene::SaveManager;
	// A write asked in this frame is taken at its end.
	if (const auto* activeScene = getBoundScene(iState);
		activeScene != nullptr && activeScene->saveLoadRequest.pending && activeScene->saveLoadRequest.async &&
		activeScene->saveLoadRequest.slot == slot) {
		lua_pushliteral(iState, "pending");
		return 1;
	}
	switch (SaveManager::getWriteState(slot)) {
		case SaveManager::WriteState::Idle:
			lua_pushliteral(iState, "idle");
			return 1;
		case SaveManager::WriteState::Pending:
			lua_pushliteral(iState, "pending");
			return 1;
		case SaveManager::WriteState::Written:
			lua_pushliteral(iState, "written");
			return 1;
		case SaveManager::WriteState::Failed:
			{
				lua_pushliteral(iState, "error");
				const auto error = SaveManager::getWriteError(slot);
				lua_pushlstring(iState, error.data(), error.size());
				return 2;
			}
	}
	return 0;
}

auto luaSaveRegisterMigration(lua_State* iState) -> int {
	auto* activeScene = getBoundScene(iState);
	const auto version = checkInteger(iState, 1);
	luaL_checktype(iState, 2, LUA_TFUNCTION);
	if (version < 1)
		luaL_error(iState, "save.register_migration: the version must be 1 or more");
	if (activeScene == nullptr)
		return 0;
	activeScene->getGameState().declareDataVersion(static_cast<int64_t>(version));
	// Raw global the scene calls at load: the globals of a script are never read through a metatable here.
	lua_pushglobaltable(iState);
	lua_pushstring(iState, std::format("__owl_migration_{}", static_cast<int64_t>(version)).c_str());
	lua_pushvalue(iState, 2);
	lua_rawset(iState, -3);
	lua_pop(iState, 1);
	return 0;
}

auto luaSaveSetAutosave(lua_State* iState) -> int {
	auto* context = contextOf(iState);
	if (context == nullptr)
		return 0;
	scene::AutosaveSettings settings;
	settings.intervalSeconds = std::max(0.f, static_cast<float>(luaL_checknumber(iState, 1)));
	settings.onSceneChange = lua_toboolean(iState, 2) != 0;
	settings.slot = static_cast<uint32_t>(optInteger(iState, 3, scene::AutosaveSettings::defaultSlot));
	context->setAutosaveSettings(settings);
	return 0;
}

auto luaSaveGetAutosave(lua_State* iState) -> int {
	const auto* context = contextOf(iState);
	const scene::AutosaveSettings settings =
			context != nullptr ? context->getAutosaveSettings() : scene::AutosaveSettings{};
	lua_createtable(iState, 0, 3);
	lua_pushnumber(iState, static_cast<lua_Number>(settings.intervalSeconds));
	lua_setfield(iState, -2, "interval");
	lua_pushboolean(iState, settings.onSceneChange ? 1 : 0);
	lua_setfield(iState, -2, "on_scene_change");
	pushInteger(iState, static_cast<int64_t>(settings.slot));
	lua_setfield(iState, -2, "slot");
	return 1;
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

// The numeric field of a quality named in Lua (`shadow_scale`): a real or a whole number, none for an unknown name.
struct QualityField {
	float* real = nullptr;
	uint32_t* whole = nullptr;
	bool* flag = nullptr;
};

auto qualityFieldOf(renderer::QualitySettings& ioQuality, const std::string_view iName) -> QualityField {
	if (iName == "render_scale")
		return QualityField{.real = &ioQuality.renderScale};
	if (iName == "shadow_scale")
		return QualityField{.real = &ioQuality.shadowScale};
	if (iName == "max_cascades")
		return QualityField{.whole = &ioQuality.maxCascades};
	if (iName == "lod_bias")
		return QualityField{.real = &ioQuality.lodBias};
	if (iName == "msaa_samples")
		return QualityField{.whole = &ioQuality.msaaSamples};
	if (iName == "particle_scale")
		return QualityField{.real = &ioQuality.particleScale};
	if (iName == "texture_scale")
		return QualityField{.real = &ioQuality.textureScale};
	if (iName == "volume_steps")
		return QualityField{.whole = &ioQuality.volumeSteps};
	if (iName == "cloud_scale")
		return QualityField{.real = &ioQuality.cloudScale};
	if (iName == "anisotropy")
		return QualityField{.whole = &ioQuality.anisotropy};
	if (iName == "impostor_size")
		return QualityField{.real = &ioQuality.impostorScreenSize};
	if (iName == "temporal")
		return QualityField{.flag = &ioQuality.temporalAntiAliasing};
	if (iName == "dynamic_resolution")
		return QualityField{.flag = &ioQuality.dynamicResolution};
	if (iName == "target_frame_ms")
		return QualityField{.real = &ioQuality.targetFrameMs};
	if (iName == "shadow_cache_frames")
		return QualityField{.whole = &ioQuality.shadowCacheFrames};
	if (iName == "far_body_pixels")
		return QualityField{.real = &ioQuality.farBodyPixels};
	if (iName == "body_memory_mb")
		return QualityField{.whole = &ioQuality.bodyMemoryMb};
	if (iName == "liquid_detail")
		return QualityField{.whole = &ioQuality.liquidDetail};
	return QualityField{};
}

auto luaSettingsGetQualityPreset(lua_State* iState) -> int {
	const auto* settings = settingsOf(iState);
	const auto quality = settings != nullptr ? settings->readQuality() : renderer::QualitySettings{};
	lua_pushstring(iState, std::string{renderer::QualitySettings::presetName(quality.getPreset())}.c_str());
	return 1;
}

auto luaSettingsSetQualityPreset(lua_State* iState) -> int {
	const std::string name = luaL_checkstring(iState, 1);
	auto* settings = settingsOf(iState);
	const auto preset = renderer::QualitySettings::parsePreset(name);
	if (settings == nullptr || !preset.has_value() || *preset == renderer::QualityPreset::Custom) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	settings->writeQuality(renderer::QualitySettings::withPresetValues(renderer::QualitySettings::fromPreset(*preset),
																	   settings->readQuality()));
	settings->applyQuality();
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaSettingsGetQuality(lua_State* iState) -> int {
	const std::string name = luaL_checkstring(iState, 1);
	const auto* settings = settingsOf(iState);
	if (settings == nullptr)
		return 0;
	auto quality = settings->readQuality();
	const auto field = qualityFieldOf(quality, name);
	if (field.real != nullptr)
		lua_pushnumber(iState, static_cast<double>(*field.real));
	else if (field.whole != nullptr)
		lua_pushnumber(iState, static_cast<double>(*field.whole));
	else if (field.flag != nullptr)
		lua_pushnumber(iState, *field.flag ? 1.0 : 0.0);
	else
		return 0;
	return 1;
}

auto luaSettingsSetQuality(lua_State* iState) -> int {
	const std::string name = luaL_checkstring(iState, 1);
	const auto value = luaL_checknumber(iState, 2);
	auto* settings = settingsOf(iState);
	if (settings == nullptr) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	auto quality = settings->readQuality();
	const auto field = qualityFieldOf(quality, name);
	if (field.real != nullptr)
		*field.real = static_cast<float>(value);
	else if (field.whole != nullptr)
		*field.whole = static_cast<uint32_t>(std::max(value, 0.0));
	else if (field.flag != nullptr)
		*field.flag = value > 0.5;
	else {
		lua_pushboolean(iState, 0);
		return 1;
	}
	settings->writeQuality(quality);
	settings->applyQuality();
	lua_pushboolean(iState, 1);
	return 1;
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
		 .description = "Store a value (integer, number, string, boolean, or a table with nested tables and arrays) "
						"kept across levels and in saves.",
		 .params = {{"key", String}, {"value", Any}}},
		{.table = "gamestate", .name = "get", .function = guarded<luaGamestateGet>,
		 .description = "Stored value (a copy for a table), or `default` (nil when absent) when the key is missing.",
		 .params = {{"key", String}, {"default", Any, true}}, .returns = {{"value", Any}}},
		{.table = "gamestate", .name = "remove", .function = guarded<luaGamestateRemove>,
		 .description = "Remove a key.", .params = {{"key", String}}},
		{.table = "gamestate", .name = "clear", .function = guarded<luaGamestateClear>,
		 .description = "Remove every key."},
		{.table = "save", .name = "save_game", .function = guarded<luaSaveSaveGame>,
		 .description = "Save the level and the game state to a slot after this frame.", .params = {{"slot", Integer}}},
		{.table = "save", .name = "write_async", .function = guarded<luaSaveWriteAsync>,
		 .description = "Save the level and the game state to a slot after this frame, written by a worker thread: "
						"the frame is not held by the disk. Writes of a slot happen in the order they were asked; a "
						"`save.load_game` or `save.delete_save` of the slot waits for them. Follow it with "
						"`save.poll_write`.",
		 .params = {{"slot", Integer}}},
		{.table = "save", .name = "poll_write", .function = guarded<luaSavePollWrite>,
		 .description = "State of the last write of a slot: `\"idle\"` (none asked), `\"pending\"` (waiting for or in "
						"its worker), `\"written\"`, or `\"error\"` and the cause.",
		 .params = {{"slot", Integer}}, .returns = {{"status", String}, {"error", String, true}}},
		{.table = "save", .name = "load_game", .function = guarded<luaSaveLoadGame>,
		 .description = "Load a slot after this frame; the level keeps running when the slot does not load.",
		 .params = {{"slot", Integer}}},
		{.table = "save", .name = "register_migration", .function = guarded<luaSaveRegisterMigration>,
		 .description = "Declare version `version` of the game data and the function that brings the game state from "
						"the version before to it: a game loaded from an older save runs the migrations above its "
						"version, in order, once the scene script is created. Call it at the top level or in "
						"`on_create` of the scene script; saves record the highest version declared.",
		 .params = {{"version", Integer}, {"migrate", Any}}},
		{.table = "save", .name = "set_autosave", .function = guarded<luaSaveSetAutosave>,
		 .description = "Set when the game saves itself, for this run: every `interval` seconds (0 for never), when a "
						"scene starts, into `slot` (99 by default). The project settings give the starting policy.",
		 .params = {{"interval", Number}, {"on_scene_change", Boolean, true}, {"slot", Integer, true}}},
		{.table = "save", .name = "get_autosave", .function = guarded<luaSaveGetAutosave>,
		 .description = "The autosave policy as `{interval, on_scene_change, slot}`.",
		 .returns = {{"policy", Table}}},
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
		 .description = "Apply the built-in keys to the window, the sound and the graphics quality."},
		{.table = "settings", .name = "get_quality_preset", .function = guarded<luaSettingsGetQualityPreset>,
		 .description = "Name of the graphics quality in force: `low`, `medium`, `high`, `ultra`, or `custom` when the "
						"values match none.",
		 .returns = {{"preset", String}}},
		{.table = "settings", .name = "set_quality_preset", .function = guarded<luaSettingsSetQualityPreset>,
		 .description = "Choose a graphics quality preset (`low`, `medium`, `high`, `ultra`), keep it in the settings "
						"and apply it to the renderer at once (the temporal anti-aliasing and the dynamic resolution "
						"stay as they are); false for another name.",
		 .params = {{"preset", String}}, .returns = {{"done", Boolean}}},
		{.table = "settings", .name = "get_quality", .function = guarded<luaSettingsGetQuality>,
		 .description = "One graphics quality value: `render_scale`, `shadow_scale`, `max_cascades`, `lod_bias`, "
						"`msaa_samples`, `particle_scale`, `texture_scale`, `volume_steps`, `cloud_scale`, `anisotropy`, "
						"`impostor_size`, `shadow_cache_frames`, `far_body_pixels`, `body_memory_mb`, "
						"`liquid_detail`, `temporal` or `dynamic_resolution` (1 on, 0 off), or `target_frame_ms` (nil for another name).",
		 .params = {{"field", String}}, .returns = {{"value", Number}}},
		{.table = "settings", .name = "set_quality", .function = guarded<luaSettingsSetQuality>,
		 .description = "Set one graphics quality value (names as `settings.get_quality`), keep it in the settings and "
						"apply it to the renderer at once; the preset reads `custom` when it matches none. False for an "
						"unknown name.",
		 .params = {{"field", String}, {"value", Number}}, .returns = {{"done", Boolean}}},
	};
	// clang-format on
	ioBindings.insert(ioBindings.end(), std::make_move_iterator(bindings.begin()),
					  std::make_move_iterator(bindings.end()));
}
OWL_DIAG_POP

}// namespace owl::script
