/**
 * @file ScriptEngineTypes.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "script/ScriptEngine.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Built in both configurations: the property types, the hooks and the GC settings need no Lua state.

namespace owl::script {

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

auto ScriptEngine::getHookNames() -> const std::vector<std::string>& {
	static const std::vector<std::string> names{
			"on_create",         "on_update",       "on_late_update",    "on_slow_update",     "on_tick",
			"on_destroy",        "on_collision",    "on_collision_exit", "on_trigger_enter",   "on_trigger_exit",
			"on_triggered",      "on_interact",     "on_timer",          "on_demoted",         "on_promoted",
			"on_coarse_tick",    "on_joint_break",  "on_player_join",    "on_player_leave",    "on_lobby_changed",
			"on_match_start",    "on_desync",       "on_disconnected",   "on_scene_load",      "on_entity_spawn",
			"on_entity_destroy", "on_block_broken", "on_block_placed",   "on_subspace_change", "on_text_link",
			"on_scene_suspend",  "on_scene_resume", "on_physics_invalid"};
	return names;
}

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

}// namespace owl::script
