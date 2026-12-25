/**
 * @file LuaSoundBindings.cpp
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
auto luaSoundPlay(lua_State* iState) -> int {
	const auto assetPath = data::assets::toAssetPath(luaL_checkstring(iState, 1));
	auto* audio = soundOf(iState);
	if (audio == nullptr || audio->getState() != sound::SoundSystem::State::Running) {
		pushInteger(iState, static_cast<int64_t>(sound::invalidSoundHandle));
		return 1;
	}
	const auto handle = audio->playAsset(assetPath, sound::PlayParams{});
	pushInteger(iState, static_cast<int64_t>(handle));
	return 1;
}

auto luaSoundStop(lua_State* iState) -> int {
	const auto handle = static_cast<sound::SoundHandle>(checkInteger(iState, 1));
	if (auto* audio = soundOf(iState); audio != nullptr)
		audio->stop(handle);
	return 0;
}

auto luaSoundPause(lua_State* iState) -> int {
	const auto handle = static_cast<sound::SoundHandle>(checkInteger(iState, 1));
	if (auto* audio = soundOf(iState); audio != nullptr)
		audio->pause(handle);
	return 0;
}

auto luaSoundResume(lua_State* iState) -> int {
	const auto handle = static_cast<sound::SoundHandle>(checkInteger(iState, 1));
	if (auto* audio = soundOf(iState); audio != nullptr)
		audio->resume(handle);
	return 0;
}

auto luaSoundSetVolume(lua_State* iState) -> int {
	const auto handle = static_cast<sound::SoundHandle>(checkInteger(iState, 1));
	const auto vol = static_cast<float>(luaL_checknumber(iState, 2));
	if (auto* audio = soundOf(iState); audio != nullptr)
		audio->setVolume(handle, vol);
	return 0;
}

auto luaSoundSetPitch(lua_State* iState) -> int {
	const auto handle = static_cast<sound::SoundHandle>(checkInteger(iState, 1));
	const auto pitch = static_cast<float>(luaL_checknumber(iState, 2));
	if (auto* audio = soundOf(iState); audio != nullptr && pitch > 0.f)
		audio->setPitch(handle, pitch);
	return 0;
}

auto luaSoundSetPosition(lua_State* iState) -> int {
	const auto handle = static_cast<sound::SoundHandle>(checkInteger(iState, 1));
	const math::vec3f position{static_cast<float>(luaL_checknumber(iState, 2)),
							   static_cast<float>(luaL_checknumber(iState, 3)),
							   static_cast<float>(luaL_checknumber(iState, 4))};
	if (auto* audio = soundOf(iState); audio != nullptr)
		audio->placeSound(handle, position);
	return 0;
}

auto luaSoundSetFilter(lua_State* iState) -> int {
	const auto handle = static_cast<sound::SoundHandle>(checkInteger(iState, 1));
	const sound::Filter filter{.gain = static_cast<float>(luaL_checknumber(iState, 2)),
							   .gainLow = static_cast<float>(luaL_checknumber(iState, 3)),
							   .gainHigh = static_cast<float>(luaL_checknumber(iState, 4))};
	if (auto* audio = soundOf(iState); audio != nullptr)
		audio->setFilter(handle, filter.clamped());
	return 0;
}

auto checkBus(lua_State* iState, const int iIndex) -> std::optional<sound::Bus> {
	const char* name = luaL_checkstring(iState, iIndex);
	const auto bus = sound::parseBus(name);
	if (!bus)
		OWL_CORE_WARN("Lua: Unknown sound bus '{}' (Master, Music, SFX, Ambient, Voice).", name)
	return bus;
}

auto luaSoundSetBusVolume(lua_State* iState) -> int {
	const auto bus = checkBus(iState, 1);
	const auto volume = static_cast<float>(luaL_checknumber(iState, 2));
	if (auto* mixer = mixerOf(iState); bus && mixer != nullptr)
		mixer->setBusVolume(*bus, volume);
	return 0;
}

auto luaSoundGetBusVolume(lua_State* iState) -> int {
	const auto bus = checkBus(iState, 1);
	const auto* mixer = mixerOf(iState);
	lua_pushnumber(iState, bus && mixer != nullptr ? static_cast<lua_Number>(mixer->getBusVolume(*bus)) : 0.0);
	return 1;
}

auto luaSoundSetBusMuted(lua_State* iState) -> int {
	const auto bus = checkBus(iState, 1);
	const bool muted = lua_toboolean(iState, 2) != 0;
	if (auto* mixer = mixerOf(iState); bus && mixer != nullptr)
		mixer->setBusMuted(*bus, muted);
	return 0;
}

auto luaSoundIsBusMuted(lua_State* iState) -> int {
	const auto bus = checkBus(iState, 1);
	const auto* mixer = mixerOf(iState);
	lua_pushboolean(iState, bus && mixer != nullptr && mixer->isBusMuted(*bus) ? 1 : 0);
	return 1;
}

auto luaSoundPlayMusic(lua_State* iState) -> int {
	const auto assetPath = data::assets::toAssetPath(luaL_checkstring(iState, 1));
	const auto fade = static_cast<float>(luaL_optnumber(iState, 2, 1.0));
	auto* audio = soundOf(iState);
	pushInteger(iState,
				static_cast<int64_t>(audio != nullptr ? audio->playMusic(assetPath, fade) : sound::invalidSoundHandle));
	return 1;
}

auto luaSoundStopMusic(lua_State* iState) -> int {
	const auto fade = static_cast<float>(luaL_optnumber(iState, 1, 1.0));
	if (auto* mixer = mixerOf(iState); mixer != nullptr)
		mixer->stopMusic(fade);
	return 0;
}

auto luaSoundCrossfade(lua_State* iState) -> int {
	const auto from = static_cast<sound::SoundHandle>(checkInteger(iState, 1));
	const auto to = static_cast<sound::SoundHandle>(checkInteger(iState, 2));
	const auto seconds = static_cast<float>(luaL_checknumber(iState, 3));
	if (auto* mixer = mixerOf(iState); mixer != nullptr)
		mixer->crossfade(from, to, seconds);
	return 0;
}

auto luaSoundSetMusicState(lua_State* iState) -> int {
	const std::string state = luaL_checkstring(iState, 1);
	auto* activeScene = getBoundScene(iState);
	lua_pushboolean(iState, activeScene != nullptr && activeScene->setMusicState(state) ? 1 : 0);
	return 1;
}

auto luaSoundGetMusicState(lua_State* iState) -> int {
	const auto* activeScene = getBoundScene(iState);
	const std::string state = activeScene != nullptr ? activeScene->getMusicState() : std::string{};
	lua_pushstring(iState, state.c_str());
	return 1;
}

using enum LuaType;

}// namespace

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wmissing-designated-field-initializers")
OWL_DIAG_DISABLE_GCC("-Wmissing-field-initializers")
void appendSoundBindings(std::vector<LuaBinding>& ioBindings) {
	// clang-format off
	std::vector<LuaBinding> bindings{
		{.table = "sound", .name = "play", .function = blocking<luaSoundPlay>,
		 .description = "Play a sound asset (loaded on first use); an invalid handle when sound is off or missing.",
		 .params = {{"asset_path", String}}, .returns = {{"handle", Integer}}},
		{.table = "sound", .name = "stop", .function = guarded<luaSoundStop>,
		 .description = "Stop a playing sound.", .params = {{"handle", Integer}}},
		{.table = "sound", .name = "pause", .function = guarded<luaSoundPause>,
		 .description = "Pause a playing sound.", .params = {{"handle", Integer}}},
		{.table = "sound", .name = "resume", .function = guarded<luaSoundResume>,
		 .description = "Resume a paused sound.", .params = {{"handle", Integer}}},
		{.table = "sound", .name = "set_volume", .function = guarded<luaSoundSetVolume>,
		 .description = "Set the volume of a sound (0.0 to 2.0).",
		 .params = {{"handle", Integer}, {"volume", Number}}},
		{.table = "sound", .name = "set_pitch", .function = guarded<luaSoundSetPitch>,
		 .description = "Set the pitch of a sound (a multiplier above 0: 1 is the recorded pitch, 2 an octave up).",
		 .params = {{"handle", Integer}, {"pitch", Number}}},
		{.table = "sound", .name = "set_position", .function = guarded<luaSoundSetPosition>,
		 .description = "Place a sound in the world (scene coordinates, heard from the listener, with the Doppler of its "
						"motion between two calls); a sound played without a position becomes spatial.",
		 .params = {{"handle", Integer}, {"x", Number}, {"y", Number}, {"z", Number}}},
		{.table = "sound", .name = "set_filter", .function = guarded<luaSoundSetFilter>,
		 .description = "Set the direct filter of a sound: a gain for the whole sound, for its low and for its high "
						"frequencies (each 0.0 to 1.0; a low `gain_high` is a low-pass, a low `gain_low` a high-pass).",
		 .params = {{"handle", Integer}, {"gain", Number}, {"gain_low", Number}, {"gain_high", Number}}},
		{.table = "sound", .name = "set_bus_volume", .function = guarded<luaSoundSetBusVolume>,
		 .description = "Set the volume of a mixer bus (`Master`, `Music`, `SFX`, `Ambient`, `Voice`; 0.0 to 2.0).",
		 .params = {{"bus", String}, {"volume", Number}}},
		{.table = "sound", .name = "get_bus_volume", .function = guarded<luaSoundGetBusVolume>,
		 .description = "Volume of a mixer bus.", .params = {{"bus", String}}, .returns = {{"volume", Number}}},
		{.table = "sound", .name = "set_bus_muted", .function = guarded<luaSoundSetBusMuted>,
		 .description = "Mute or unmute a mixer bus.", .params = {{"bus", String}, {"muted", Boolean}}},
		{.table = "sound", .name = "is_bus_muted", .function = guarded<luaSoundIsBusMuted>,
		 .description = "Whether a mixer bus is muted.", .params = {{"bus", String}}, .returns = {{"muted", Boolean}}},
		{.table = "sound", .name = "play_music", .function = blocking<luaSoundPlayMusic>,
		 .description = "Play a looping track on the Music bus, crossfading from the track playing (1 s by default).",
		 .params = {{"asset_path", String}, {"fade", Number, true}}, .returns = {{"handle", Integer}}},
		{.table = "sound", .name = "stop_music", .function = guarded<luaSoundStopMusic>,
		 .description = "Fade out and stop the music track (1 s by default).", .params = {{"fade", Number, true}}},
		{.table = "sound", .name = "crossfade", .function = guarded<luaSoundCrossfade>,
		 .description = "Crossfade two sounds: the first fades out and stops, the second fades in from silence.",
		 .params = {{"from", Integer}, {"to", Integer}, {"seconds", Number}}},
		{.table = "sound", .name = "set_music_state", .function = blocking<luaSoundSetMusicState>,
		 .description = "Switch the adaptive musics of the scene to a state (fading the layers, playing its stinger); "
						"false when none knows it.",
		 .params = {{"state", String}}, .returns = {{"known", Boolean}}},
		{.table = "sound", .name = "get_music_state", .function = guarded<luaSoundGetMusicState>,
		 .description = "State of the adaptive music of the scene, empty when none plays.",
		 .returns = {{"state", String}}},
	};
	// clang-format on
	ioBindings.insert(ioBindings.end(), std::make_move_iterator(bindings.begin()),
					  std::make_move_iterator(bindings.end()));
}
OWL_DIAG_POP

}// namespace owl::script
