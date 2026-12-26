/**
 * @file LuaInputBindings.cpp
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
auto luaInputIsKeyPressed(lua_State* iState) -> int {
	const auto keyCode = static_cast<input::KeyCode>(checkInteger(iState, 1));
	lua_pushboolean(iState, inputStateOf(iState).isKeyPressed(keyCode) ? 1 : 0);
	return 1;
}

auto luaInputIsMouseButtonPressed(lua_State* iState) -> int {
	const auto button = static_cast<input::MouseCode>(checkInteger(iState, 1));
	lua_pushboolean(iState, inputStateOf(iState).isMouseButtonPressed(button) ? 1 : 0);
	return 1;
}

auto luaInputGetMouseX(lua_State* iState) -> int {
	lua_pushnumber(iState, static_cast<lua_Number>(inputStateOf(iState).cursor.x()));
	return 1;
}

auto luaInputGetMouseY(lua_State* iState) -> int {
	lua_pushnumber(iState, static_cast<lua_Number>(inputStateOf(iState).cursor.y()));
	return 1;
}

template<bool (input::InputFrame::*Edge)(input::KeyCode) const>
auto luaInputKeyEdge(lua_State* iState) -> int {
	const auto keyCode = static_cast<input::KeyCode>(checkInteger(iState, 1));
	const auto* frame = inputFrameOf(iState);
	lua_pushboolean(iState, frame != nullptr && (frame->*Edge)(keyCode) ? 1 : 0);
	return 1;
}

template<bool (input::InputFrame::*Edge)(input::MouseCode) const>
auto luaInputMouseButtonEdge(lua_State* iState) -> int {
	const auto button = static_cast<input::MouseCode>(checkInteger(iState, 1));
	const auto* frame = inputFrameOf(iState);
	lua_pushboolean(iState, frame != nullptr && (frame->*Edge)(button) ? 1 : 0);
	return 1;
}

auto actionsOf(lua_State* iState) -> const input::ActionFrame* {
	const auto* boundScene = getBoundScene(iState);
	return boundScene != nullptr ? &boundScene->getActions() : nullptr;
}

auto luaInputHasAction(lua_State* iState) -> int {
	const char* name = luaL_checkstring(iState, 1);
	const auto* actions = actionsOf(iState);
	lua_pushboolean(iState, actions != nullptr && actions->has(name) ? 1 : 0);
	return 1;
}

template<bool (input::ActionFrame::*Query)(std::string_view) const>
auto luaInputActionQuery(lua_State* iState) -> int {
	const char* name = luaL_checkstring(iState, 1);
	const auto* actions = actionsOf(iState);
	lua_pushboolean(iState, actions != nullptr && (actions->*Query)(name) ? 1 : 0);
	return 1;
}

auto luaInputGetActionValue(lua_State* iState) -> int {
	const char* name = luaL_checkstring(iState, 1);
	const auto* actions = actionsOf(iState);
	lua_pushnumber(iState, actions != nullptr ? static_cast<lua_Number>(actions->getValue(name)) : lua_Number{0});
	return 1;
}

auto luaInputGetActionVector(lua_State* iState) -> int {
	const char* name = luaL_checkstring(iState, 1);
	const auto* actions = actionsOf(iState);
	const math::vec2 vector = actions != nullptr ? actions->getVector(name) : math::vec2{0.f, 0.f};
	lua_pushnumber(iState, static_cast<lua_Number>(vector.x()));
	lua_pushnumber(iState, static_cast<lua_Number>(vector.y()));
	return 2;
}

auto luaInputGetMouseWheel(lua_State* iState) -> int {
	const auto* frame = inputFrameOf(iState);
	const math::vec2 wheel = frame != nullptr ? frame->getWheel() : math::vec2{0.f, 0.f};
	lua_pushnumber(iState, static_cast<lua_Number>(wheel.x()));
	lua_pushnumber(iState, static_cast<lua_Number>(wheel.y()));
	return 2;
}

auto luaInputGetTypedText(lua_State* iState) -> int {
	const auto* frame = inputFrameOf(iState);
	if (frame == nullptr)
		lua_pushliteral(iState, "");
	else
		lua_pushlstring(iState, frame->getText().data(), frame->getText().size());
	return 1;
}

auto luaInputSetCursorVisible(lua_State* iState) -> int {
	if (auto* activeScene = getBoundScene(iState); activeScene != nullptr)
		activeScene->setCursorHidden(lua_toboolean(iState, 1) == 0);
	return 0;
}

auto luaInputIsCursorVisible(lua_State* iState) -> int {
	const auto* activeScene = getBoundScene(iState);
	lua_pushboolean(iState, activeScene == nullptr || !activeScene->wantsCursorHidden() ? 1 : 0);
	return 1;
}

auto checkGamepadSlot(lua_State* iState, const int iArg) -> std::size_t {
	const auto pad = checkInteger(iState, iArg);
	return pad >= 0 && pad < static_cast<int64_t>(input::g_GamepadCount) ? static_cast<std::size_t>(pad)
																		 : input::g_GamepadCount;
}

template<typename Code, std::size_t Count>
auto checkGamepadCode(lua_State* iState, const int iArg) -> Code {
	const auto code = checkInteger(iState, iArg);
	return code >= 0 && code < static_cast<int64_t>(Count) ? static_cast<Code>(code) : static_cast<Code>(Count);
}

auto luaInputIsGamepadConnected(lua_State* iState) -> int {
	const auto pad = checkGamepadSlot(iState, 1);
	lua_pushboolean(iState, inputStateOf(iState).isGamepadConnected(pad) ? 1 : 0);
	return 1;
}

auto luaInputGetGamepadName(lua_State* iState) -> int {
	const auto pad = checkGamepadSlot(iState, 1);
	const auto* context = contextOf(iState);
	const auto name = context != nullptr ? context->getInput().getGamepadName(pad) : std::string{};
	lua_pushlstring(iState, name.data(), name.size());
	return 1;
}

auto luaInputIsGamepadButtonPressed(lua_State* iState) -> int {
	const auto pad = checkGamepadSlot(iState, 1);
	const auto button = checkGamepadCode<input::GamepadButton, input::g_GamepadButtonCount>(iState, 2);
	lua_pushboolean(iState, inputStateOf(iState).isGamepadButtonPressed(pad, button) ? 1 : 0);
	return 1;
}

template<bool (input::InputFrame::*Edge)(std::size_t, input::GamepadButton) const>
auto luaInputGamepadButtonEdge(lua_State* iState) -> int {
	const auto pad = checkGamepadSlot(iState, 1);
	const auto button = checkGamepadCode<input::GamepadButton, input::g_GamepadButtonCount>(iState, 2);
	const auto* frame = inputFrameOf(iState);
	lua_pushboolean(iState, frame != nullptr && (frame->*Edge)(pad, button) ? 1 : 0);
	return 1;
}

auto luaInputGetGamepadAxis(lua_State* iState) -> int {
	const auto pad = checkGamepadSlot(iState, 1);
	const auto axis = checkGamepadCode<input::GamepadAxis, input::g_GamepadAxisCount>(iState, 2);
	lua_pushnumber(iState, static_cast<lua_Number>(inputStateOf(iState).getGamepad(pad).getAxis(axis)));
	return 1;
}

auto luaInputGetGamepadStick(lua_State* iState) -> int {
	const auto pad = checkGamepadSlot(iState, 1);
	const auto stick = checkInteger(iState, 2) == 1 ? input::gamepad::Stick::Right : input::gamepad::Stick::Left;
	const input::AxisResponse response{
			.deadZone = static_cast<float>(
					luaL_optnumber(iState, 3, static_cast<lua_Number>(input::AxisResponse::defaultDeadZone)))};
	const auto shaped = input::applyStickResponse(inputStateOf(iState).getGamepad(pad).getStick(stick), response);
	lua_pushnumber(iState, static_cast<lua_Number>(shaped.x()));
	lua_pushnumber(iState, static_cast<lua_Number>(shaped.y()));
	return 2;
}

auto luaInputGetActionNames(lua_State* iState) -> int {
	const auto* context = contextOf(iState);
	const auto map = context != nullptr ? context->getActionMap() : input::ActionMap::getDefault();
	const auto& actions = map->getActions();
	lua_createtable(iState, static_cast<int>(actions.size()), 0);
	int index = 0;
	for (const auto& action: actions) {
		lua_pushlstring(iState, action.name.data(), action.name.size());
		lua_rawseti(iState, -2, ++index);
	}
	return 1;
}

auto luaInputGetBindingCount(lua_State* iState) -> int {
	const auto* context = contextOf(iState);
	const auto map = context != nullptr ? context->getActionMap() : input::ActionMap::getDefault();
	const auto* action = map->find(luaL_checkstring(iState, 1));
	pushInteger(iState, action != nullptr ? static_cast<int64_t>(action->bindings.size()) : 0);
	return 1;
}

auto luaInputGetBindingLabel(lua_State* iState) -> int {
	const auto* context = contextOf(iState);
	const auto map = context != nullptr ? context->getActionMap() : input::ActionMap::getDefault();
	const auto* action = map->find(luaL_checkstring(iState, 1));
	const auto index = checkInteger(iState, 2);
	const auto label = action != nullptr && index >= 1 && index <= static_cast<int64_t>(action->bindings.size())
							   ? input::describeBinding(action->bindings[static_cast<std::size_t>(index - 1)])
							   : std::string{};
	lua_pushlstring(iState, label.data(), label.size());
	return 1;
}

auto luaInputStartRebind(lua_State* iState) -> int {
	auto* context = contextOf(iState);
	const std::string action = luaL_checkstring(iState, 1);
	const auto index = checkInteger(iState, 2);
	const bool started = context != nullptr && index >= 1 &&
						 context->beginRebind(action, static_cast<std::size_t>(index - 1), inputStateOf(iState));
	lua_pushboolean(iState, started ? 1 : 0);
	return 1;
}

auto luaInputCancelRebind(lua_State* iState) -> int {
	if (auto* context = contextOf(iState); context != nullptr)
		context->cancelRebind();
	return 0;
}

auto luaInputIsRebinding(lua_State* iState) -> int {
	const auto* context = contextOf(iState);
	lua_pushboolean(iState, context != nullptr && context->isRebinding() ? 1 : 0);
	return 1;
}

auto luaInputResetBindings(lua_State* iState) -> int {
	if (auto* context = contextOf(iState); context != nullptr)
		context->resetBindings();
	return 0;
}

auto luaInputRumble(lua_State* iState) -> int {
	const auto pad = checkGamepadSlot(iState, 1);
	const auto strong = static_cast<float>(luaL_checknumber(iState, 2));
	const auto weak = static_cast<float>(luaL_optnumber(iState, 3, static_cast<lua_Number>(strong)));
	const auto duration = std::max<int64_t>(0, luaL_optinteger(iState, 4, 200));
	auto* context = contextOf(iState);
	const bool rumbled =
			context != nullptr && context->getInput().rumble(pad, strong, weak, static_cast<uint32_t>(duration));
	lua_pushboolean(iState, rumbled ? 1 : 0);
	return 1;
}

auto checkJoystickSlot(lua_State* iState, const int iIndex) -> std::size_t {
	const auto slot = checkInteger(iState, iIndex);
	return slot < 0 ? input::g_JoystickCount : static_cast<std::size_t>(slot);
}

auto luaInputIsJoystickConnected(lua_State* iState) -> int {
	lua_pushboolean(iState, inputStateOf(iState).getJoystick(checkJoystickSlot(iState, 1)).connected ? 1 : 0);
	return 1;
}

auto luaInputGetJoystickAxis(lua_State* iState) -> int {
	const auto slot = checkJoystickSlot(iState, 1);
	const auto axis = checkInteger(iState, 2);
	const auto value = axis < 0 ? 0.f : inputStateOf(iState).getJoystick(slot).getAxis(static_cast<std::size_t>(axis));
	lua_pushnumber(iState, static_cast<lua_Number>(value));
	return 1;
}

auto luaInputIsJoystickButtonPressed(lua_State* iState) -> int {
	const auto slot = checkJoystickSlot(iState, 1);
	const auto button = checkInteger(iState, 2);
	lua_pushboolean(iState, button >= 0 && inputStateOf(iState).getJoystick(slot).isButtonPressed(
												   static_cast<std::size_t>(button))
									? 1
									: 0);
	return 1;
}

auto checkTouchSlot(lua_State* iState, const int iIndex) -> std::size_t {
	const auto slot = checkInteger(iState, iIndex);
	return slot < 0 ? input::g_TouchCount : static_cast<std::size_t>(slot);
}

auto luaInputGetTouchCount(lua_State* iState) -> int {
	pushInteger(iState, static_cast<int64_t>(input::countTouches(inputStateOf(iState).touches)));
	return 1;
}

auto luaInputIsTouchActive(lua_State* iState) -> int {
	const auto slot = checkTouchSlot(iState, 1);
	lua_pushboolean(iState, slot < input::g_TouchCount && inputStateOf(iState).touches[slot].active ? 1 : 0);
	return 1;
}

template<bool (input::InputFrame::*Edge)(std::size_t) const>
auto luaInputTouchEdge(lua_State* iState) -> int {
	const auto slot = checkTouchSlot(iState, 1);
	const auto* frame = inputFrameOf(iState);
	lua_pushboolean(iState, frame != nullptr && (frame->*Edge)(slot) ? 1 : 0);
	return 1;
}

auto luaInputGetTouch(lua_State* iState) -> int {
	const auto slot = checkTouchSlot(iState, 1);
	const auto position = slot < input::g_TouchCount && inputStateOf(iState).touches[slot].active
								  ? inputStateOf(iState).touches[slot].position
								  : math::vec2{0.f, 0.f};
	lua_pushnumber(iState, static_cast<lua_Number>(position.x()));
	lua_pushnumber(iState, static_cast<lua_Number>(position.y()));
	return 2;
}

auto luaInputGetPinch(lua_State* iState) -> int {
	const auto* frame = inputFrameOf(iState);
	lua_pushnumber(iState, frame != nullptr ? static_cast<lua_Number>(frame->getGesture().pinch) : 1.0);
	return 1;
}

auto luaInputGetPan(lua_State* iState) -> int {
	const auto* frame = inputFrameOf(iState);
	const auto pan = frame != nullptr ? frame->getGesture().pan : math::vec2{0.f, 0.f};
	lua_pushnumber(iState, static_cast<lua_Number>(pan.x()));
	lua_pushnumber(iState, static_cast<lua_Number>(pan.y()));
	return 2;
}

using enum LuaType;

}// namespace

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wmissing-designated-field-initializers")
OWL_DIAG_DISABLE_GCC("-Wmissing-field-initializers")
void appendInputBindings(std::vector<LuaBinding>& ioBindings) {
	// clang-format off
	std::vector<LuaBinding> bindings{
		{.table = "input", .name = "has_action", .function = guarded<luaInputHasAction>,
		 .description = "Whether the game's action map defines an action (a misspelt name reads as released).",
		 .params = {{"action", String}}, .returns = {{"exists", Boolean}}},
		{.table = "input", .name = "is_action_pressed",
		 .function = guarded<luaInputActionQuery<&input::ActionFrame::isHeld>>,
		 .description = "Whether an action is held (a button down, an axis or vector past half deflection).",
		 .params = {{"action", String}}, .returns = {{"pressed", Boolean}}},
		{.table = "input", .name = "is_action_just_pressed",
		 .function = guarded<luaInputActionQuery<&input::ActionFrame::isJustPressed>>,
		 .description = "Whether an action went down since the previous tick (in `on_tick`) or frame (in `on_update`).",
		 .params = {{"action", String}}, .returns = {{"pressed", Boolean}}},
		{.table = "input", .name = "is_action_just_released",
		 .function = guarded<luaInputActionQuery<&input::ActionFrame::isJustReleased>>,
		 .description = "Whether an action went up since the previous tick (in `on_tick`) or frame (in `on_update`).",
		 .params = {{"action", String}}, .returns = {{"released", Boolean}}},
		{.table = "input", .name = "get_action_value", .function = guarded<luaInputGetActionValue>,
		 .description = "Reading of a button (0 or 1) or axis action, in [-1, 1].",
		 .params = {{"action", String}}, .returns = {{"value", Number}}},
		{.table = "input", .name = "get_action_vector", .function = guarded<luaInputGetActionVector>,
		 .description = "Reading of a vector action in the unit disc (x right, y down).",
		 .params = {{"action", String}}, .returns = {{"x", Number}, {"y", Number}}},
		{.table = "input", .name = "is_key_pressed", .function = guarded<luaInputIsKeyPressed>,
		 .description = "Deprecated, use `input.is_action_pressed`: whether a key is held (GLFW key code: 65 = A, 87 = W, 32 = Space).",
		 .params = {{"keycode", Integer}}, .returns = {{"pressed", Boolean}}},
		{.table = "input", .name = "is_mouse_button_pressed", .function = guarded<luaInputIsMouseButtonPressed>,
		 .description = "Deprecated, use `input.is_action_pressed`: whether a mouse button is held (0 = left, 1 = right, 2 = middle).",
		 .params = {{"button", Integer}}, .returns = {{"pressed", Boolean}}},
		{.table = "input", .name = "get_mouse_x", .function = guarded<luaInputGetMouseX>,
		 .description = "Mouse X position in the window, in pixels.", .returns = {{"x", Number}}},
		{.table = "input", .name = "get_mouse_y", .function = guarded<luaInputGetMouseY>,
		 .description = "Mouse Y position in the window, in pixels.", .returns = {{"y", Number}}},
		{.table = "input", .name = "is_key_just_pressed",
		 .function = guarded<luaInputKeyEdge<&input::InputFrame::isKeyJustPressed>>,
		 .description = "Deprecated, use `input.is_action_just_pressed`: whether a key went down since the previous tick (in `on_tick`) or frame (in `on_update`).",
		 .params = {{"keycode", Integer}}, .returns = {{"pressed", Boolean}}},
		{.table = "input", .name = "is_key_just_released",
		 .function = guarded<luaInputKeyEdge<&input::InputFrame::isKeyJustReleased>>,
		 .description = "Deprecated, use `input.is_action_just_released`: whether a key went up since the previous tick (in `on_tick`) or frame (in `on_update`).",
		 .params = {{"keycode", Integer}}, .returns = {{"released", Boolean}}},
		{.table = "input", .name = "is_mouse_button_just_pressed",
		 .function = guarded<luaInputMouseButtonEdge<&input::InputFrame::isMouseButtonJustPressed>>,
		 .description = "Deprecated, use `input.is_action_just_pressed`: whether a mouse button went down since the previous tick or frame.",
		 .params = {{"button", Integer}}, .returns = {{"pressed", Boolean}}},
		{.table = "input", .name = "is_mouse_button_just_released",
		 .function = guarded<luaInputMouseButtonEdge<&input::InputFrame::isMouseButtonJustReleased>>,
		 .description = "Deprecated, use `input.is_action_just_released`: whether a mouse button went up since the previous tick or frame.",
		 .params = {{"button", Integer}}, .returns = {{"released", Boolean}}},
		{.table = "input", .name = "get_mouse_wheel", .function = guarded<luaInputGetMouseWheel>,
		 .description = "Wheel offset scrolled since the previous tick or frame (horizontal, vertical).",
		 .returns = {{"dx", Number}, {"dy", Number}}},
		{.table = "input", .name = "get_typed_text", .function = guarded<luaInputGetTypedText>,
		 .description = "Characters typed since the previous tick or frame, in UTF-8, with the keyboard layout, the dead "
						"keys and the input method of the system applied (empty when nothing was typed).",
		 .returns = {{"text", String}}},
		{.table = "input", .name = "set_cursor_visible", .function = guarded<luaInputSetCursorVisible>,
		 .description = "Show or hide the system cursor over the game, for a game drawing its own (an action icon, the "
						"object in hand); shown again when the play stops.",
		 .params = {{"visible", Boolean}}},
		{.table = "input", .name = "is_cursor_visible", .function = guarded<luaInputIsCursorVisible>,
		 .description = "Whether the system cursor is shown over the game (`input.set_cursor_visible`).",
		 .returns = {{"visible", Boolean}}},
		{.table = "input", .name = "is_gamepad_connected", .function = guarded<luaInputIsGamepadConnected>,
		 .description = "Whether a gamepad is connected in a slot (0 to 15).",
		 .params = {{"pad", Integer}}, .returns = {{"connected", Boolean}}},
		{.table = "input", .name = "get_gamepad_name", .function = guarded<luaInputGetGamepadName>,
		 .description = "Name of the gamepad of a slot, empty when none is connected.",
		 .params = {{"pad", Integer}}, .returns = {{"name", String}}},
		{.table = "input", .name = "is_gamepad_button_pressed", .function = guarded<luaInputIsGamepadButtonPressed>,
		 .description = "Whether a gamepad button is held (0 = A, 1 = B, 2 = X, 3 = Y, 7 = Start, 11-14 = D-pad).",
		 .params = {{"pad", Integer}, {"button", Integer}}, .returns = {{"pressed", Boolean}}},
		{.table = "input", .name = "is_gamepad_button_just_pressed",
		 .function = guarded<luaInputGamepadButtonEdge<&input::InputFrame::isGamepadButtonJustPressed>>,
		 .description = "Whether a gamepad button went down since the previous tick or frame.",
		 .params = {{"pad", Integer}, {"button", Integer}}, .returns = {{"pressed", Boolean}}},
		{.table = "input", .name = "is_gamepad_button_just_released",
		 .function = guarded<luaInputGamepadButtonEdge<&input::InputFrame::isGamepadButtonJustReleased>>,
		 .description = "Whether a gamepad button went up since the previous tick or frame.",
		 .params = {{"pad", Integer}, {"button", Integer}}, .returns = {{"released", Boolean}}},
		{.table = "input", .name = "get_gamepad_axis", .function = guarded<luaInputGetGamepadAxis>,
		 .description = "Raw gamepad axis (0-3 = sticks in [-1, 1], y down; 4, 5 = triggers in [0, 1]).",
		 .params = {{"pad", Integer}, {"axis", Integer}}, .returns = {{"value", Number}}},
		{.table = "input", .name = "get_gamepad_stick", .function = guarded<luaInputGetGamepadStick>,
		 .description = "Gamepad stick (0 = left, 1 = right) through a radial dead zone (0.15 by default), y down.",
		 .params = {{"pad", Integer}, {"stick", Integer}, {"dead_zone", Number, true}},
		 .returns = {{"x", Number}, {"y", Number}}},
		{.table = "input", .name = "get_action_names", .function = guarded<luaInputGetActionNames>,
		 .description = "Names of the actions of the game's input map.", .returns = {{"names", Table}}},
		{.table = "input", .name = "get_binding_count", .function = guarded<luaInputGetBindingCount>,
		 .description = "Number of inputs bound to an action.", .params = {{"action", String}},
		 .returns = {{"count", Integer}}},
		{.table = "input", .name = "get_binding_label", .function = guarded<luaInputGetBindingLabel>,
		 .description = "Readable label of the input bound to an action (`Key W`, `Pad A`), empty past the last one.",
		 .params = {{"action", String}, {"index", Integer}}, .returns = {{"label", String}}},
		{.table = "input", .name = "start_rebind", .function = guarded<luaInputStartRebind>,
		 .description = "Bind the next input of the player to an action: `index` (from 1) replaces that binding, one "
						"past the last adds one; Escape cancels. The change is kept in the player's bindings file.",
		 .params = {{"action", String}, {"index", Integer}}, .returns = {{"started", Boolean}}},
		{.table = "input", .name = "cancel_rebind", .function = guarded<luaInputCancelRebind>,
		 .description = "Stop waiting for the input of a rebinding."},
		{.table = "input", .name = "is_rebinding", .function = guarded<luaInputIsRebinding>,
		 .description = "Whether the next input is awaited to rebind an action.", .returns = {{"waiting", Boolean}}},
		{.table = "input", .name = "reset_bindings", .function = guarded<luaInputResetBindings>,
		 .description = "Give back the bindings of the game and forget the player's changes."},
		{.table = "input", .name = "rumble", .function = guarded<luaInputRumble>,
		 .description = "Vibrate a gamepad, or give a haptic pulse on a phone: strengths in [0, 1], duration in "
						"milliseconds (200 by default). False when the device cannot vibrate (GLFW has no "
						"vibration API: a desktop gamepad does not).",
		 .params = {{"pad", Integer}, {"strong", Number}, {"weak", Number, true}, {"duration_ms", Integer, true}},
		 .returns = {{"vibrated", Boolean}}},
		{.table = "input", .name = "is_joystick_connected", .function = guarded<luaInputIsJoystickConnected>,
		 .description = "Whether a raw joystick, throttle or pedal set is plugged in a slot (0 to 7).",
		 .params = {{"slot", Integer}}, .returns = {{"connected", Boolean}}},
		{.table = "input", .name = "get_joystick_axis", .function = guarded<luaInputGetJoystickAxis>,
		 .description = "Raw value in [-1, 1] of an axis (0 to 15) of a joystick, whatever its mapping.",
		 .params = {{"slot", Integer}, {"axis", Integer}}, .returns = {{"value", Number}}},
		{.table = "input", .name = "is_joystick_button_pressed", .function = guarded<luaInputIsJoystickButtonPressed>,
		 .description = "Whether a button (0 to 31) of a raw joystick is held.",
		 .params = {{"slot", Integer}, {"button", Integer}}, .returns = {{"pressed", Boolean}}},
		{.table = "input", .name = "get_touch_count", .function = guarded<luaInputGetTouchCount>,
		 .description = "Number of fingers on the touch screen.", .returns = {{"count", Integer}}},
		{.table = "input", .name = "is_touch_active", .function = guarded<luaInputIsTouchActive>,
		 .description = "Whether a finger is on the touch screen in a slot (0 to 9).",
		 .params = {{"slot", Integer}}, .returns = {{"active", Boolean}}},
		{.table = "input", .name = "is_touch_just_pressed",
		 .function = guarded<luaInputTouchEdge<&input::InputFrame::isTouchJustPressed>>,
		 .description = "Whether a finger went down since the previous tick or frame.",
		 .params = {{"slot", Integer}}, .returns = {{"pressed", Boolean}}},
		{.table = "input", .name = "is_touch_just_released",
		 .function = guarded<luaInputTouchEdge<&input::InputFrame::isTouchJustReleased>>,
		 .description = "Whether a finger went up since the previous tick or frame.",
		 .params = {{"slot", Integer}}, .returns = {{"released", Boolean}}},
		{.table = "input", .name = "get_touch", .function = guarded<luaInputGetTouch>,
		 .description = "Position in pixels of the finger of a slot, (0, 0) when none.",
		 .params = {{"slot", Integer}}, .returns = {{"x", Number}, {"y", Number}}},
		{.table = "input", .name = "get_pinch", .function = guarded<luaInputGetPinch>,
		 .description = "Two-finger pinch since the previous tick or frame: above 1 spreads, below 1 pinches, 1 at rest.",
		 .returns = {{"scale", Number}}},
		{.table = "input", .name = "get_pan", .function = guarded<luaInputGetPan>,
		 .description = "Motion in pixels of the middle of two fingers since the previous tick or frame.",
		 .returns = {{"x", Number}, {"y", Number}}},
	};
	// clang-format on
	ioBindings.insert(ioBindings.end(), std::make_move_iterator(bindings.begin()),
					  std::make_move_iterator(bindings.end()));
}
OWL_DIAG_POP

}// namespace owl::script
