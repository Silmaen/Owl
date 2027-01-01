/**
 * @file LuaBindingHelpers.h
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "EntityHandle.h"
#include "LuaBindings.h"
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

namespace owl::script::detail {

// A light C function per binding: unlike a closure over the binding, it allocates nothing in each Lua state.
template<LuaFunction Function>
inline auto guarded(lua_State* iState) -> int {
	return LuaEngine::callGuarded(iState, Function);
}

// Disk or decoder work: a slow disk must not count against the time quota of the calling script.
template<LuaFunction Function>
inline auto blocking(lua_State* iState) -> int {
	const int results = LuaEngine::callGuarded(iState, Function);
	LuaEngine::restartCallClock(iState);
	return results;
}

inline auto contextOf(lua_State* iState) -> app::EngineContext* {
	const auto* boundScene = getBoundScene(iState);
	return boundScene != nullptr ? boundScene->getEngineContext() : nullptr;
}

// The sound of the bound scene, null without an engine context or for a silent scene.
inline auto soundOf(lua_State* iState) -> sound::SoundSystem* {
	const auto* boundScene = getBoundScene(iState);
	return boundScene != nullptr ? boundScene->getSound() : nullptr;
}

// The renderer of the bound scene's engine context, null without one.
inline auto rendererOf(lua_State* iState) -> renderer::Renderer* {
	auto* context = contextOf(iState);
	return context != nullptr ? &context->getRenderer() : nullptr;
}

// The mixer of the bound scene's sound, null without one.
inline auto mixerOf(lua_State* iState) -> sound::Mixer* {
	auto* audio = soundOf(iState);
	return audio != nullptr ? audio->getMixer() : nullptr;
}

inline auto transitionOf(lua_State* iState) -> scene::ScreenTransition* {
	auto* context = contextOf(iState);
	return context != nullptr ? &context->getScreenTransition() : nullptr;
}

// The entity of the handle at a stack index: of the bound scene or of its HUD.
inline auto entityAt(lua_State* iState, const int iIndex) -> std::optional<scene::Entity> {
	auto* activeScene = getBoundScene(iState);
	if (activeScene == nullptr)
		return std::nullopt;
	const auto handle = luaL_checknumber(iState, iIndex);
	if (handle < 1 || handle != std::floor(handle))
		return std::nullopt;
	return resolveEntityHandle(*activeScene, static_cast<uint64_t>(handle));
}

inline auto findEntity(lua_State* iState) -> std::optional<scene::Entity> { return entityAt(iState, 1); }

inline void pushHandle(lua_State* iState, const uint64_t iHandle) {
	pushInteger(iState, static_cast<int64_t>(iHandle));
}

inline void pushEntity(lua_State* iState, const scene::Entity& iEntity) {
	const auto* activeScene = getBoundScene(iState);
	pushHandle(iState, activeScene == nullptr ? 0 : getEntityHandle(*activeScene, iEntity));
}

inline void pushEntity(lua_State* iState, const core::UUID iUuid) {
	const auto* activeScene = getBoundScene(iState);
	pushHandle(iState, activeScene == nullptr ? 0 : getEntityHandle(*activeScene, iUuid));
}

// Handle of the first entity of a scene with this tag (0 when none).
inline auto findByTag(const scene::Scene& iBound, scene::Scene& iScene, const char* iName) -> uint64_t {
	for (const auto view = iScene.view<scene::component::Tag>(); const auto entity: view) {
		if (view.get<scene::component::Tag>(entity).tag == iName)
			return getEntityHandle(iBound, scene::Entity{entity, &iScene});
	}
	return 0;
}

inline auto parseTransitionType(const std::string_view iName) -> scene::ScreenTransition::Type {
	if (iName == "fade_in" || iName == "fade")
		return scene::ScreenTransition::Type::FadeIn;
	if (iName == "fade_out")
		return scene::ScreenTransition::Type::FadeOut;
	if (iName == "wipe_left")
		return scene::ScreenTransition::Type::WipeLeft;
	if (iName == "wipe_right")
		return scene::ScreenTransition::Type::WipeRight;
	if (iName == "wipe_up")
		return scene::ScreenTransition::Type::WipeUp;
	if (iName == "wipe_down")
		return scene::ScreenTransition::Type::WipeDown;
	return scene::ScreenTransition::Type::None;
}

inline auto pushVector(lua_State* iState, const math::vec3d& iVector) -> int {
	lua_pushnumber(iState, static_cast<lua_Number>(iVector.x()));
	lua_pushnumber(iState, static_cast<lua_Number>(iVector.y()));
	lua_pushnumber(iState, static_cast<lua_Number>(iVector.z()));
	return 3;
}

inline auto inputFrameOf(lua_State* iState) -> const input::InputFrame* {
	const auto* boundScene = getBoundScene(iState);
	return boundScene != nullptr ? &boundScene->getInputFrame() : nullptr;
}

// The device state of the running step: the scene's (replayed in a replay), the devices without a scene.
inline auto inputStateOf(lua_State* iState) -> input::InputState {
	if (const auto* frame = inputFrameOf(iState); frame != nullptr)
		return frame->current;
	const auto* context = contextOf(iState);
	return context != nullptr ? context->getInput().readState() : input::InputState{};
}

// `entity.set_<x>_enabled(id, enabled)` of a behaviour component with an `enabled` field.
template<typename Component>
inline auto luaEntitySetBehaviourEnabled(lua_State* iState) -> int {
	const bool enabled = lua_toboolean(iState, 2) != 0;
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<Component>()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	entity->getComponent<Component>().enabled = enabled;
	lua_pushboolean(iState, 1);
	return 1;
}

// `entity.is_<x>_enabled(id)` of a behaviour component with an `enabled` field.
template<typename Component>
inline auto luaEntityIsBehaviourEnabled(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<Component>())
		return 0;
	lua_pushboolean(iState, entity->getComponent<Component>().enabled ? 1 : 0);
	return 1;
}

inline auto luaIsometricSetSpriteFrame(lua_State* iState) -> int {
	const auto frame = checkInteger(iState, 2);
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::AnimatedSpriteRenderer>()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	auto& sprite = entity->getComponent<scene::component::AnimatedSpriteRenderer>();
	const auto count = static_cast<int64_t>(sprite.columns) * static_cast<int64_t>(sprite.rows);
	const auto index = static_cast<uint32_t>(std::clamp<int64_t>(frame, 0, std::max<int64_t>(count - 1, 0)));
	sprite.firstFrame = index;
	sprite.lastFrame = index;
	sprite.m_currentFrame = index;
	sprite.m_elapsedTime = 0.f;
	lua_pushboolean(iState, 1);
	return 1;
}

inline auto luaIsometricGetSpriteFrame(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::AnimatedSpriteRenderer>())
		return 0;
	pushInteger(iState, entity->getComponent<scene::component::AnimatedSpriteRenderer>().m_currentFrame);
	return 1;
}

// The `tr` function: the one binding also registered as a global.
auto luaLocaleTr(lua_State* iState) -> int;

}// namespace owl::script::detail
