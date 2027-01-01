/**
 * @file input.cpp
 * @author Silmaen
 * @date 02/08/2023
 * Copyright (c) 2023 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "input/Input.h"

#include "input/InputDevice.h"
#include "input/null/Input.h"
#include "platform/FileUtils.h"
#include "window/Window.h"
#if OWL_WITH_DESKTOP
#include "input/glfw/Input.h"
#endif
#ifdef OWL_PLATFORM_ANDROID
#include "input/android/Input.h"
#endif

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>

namespace owl::input {

InputDevice::~InputDevice() = default;

// Input injected by scenarios, tests and tools, merged with the devices whatever the back-end.
struct detail::Injection {
	InputState held;
	std::optional<math::vec2> cursor;
	math::vec2 pendingWheel{0.f, 0.f};
	math::vec2 frameWheel{0.f, 0.f};
	std::string pendingText;
	std::string frameText;
	std::array<std::optional<GamepadState>, g_GamepadCount> gamepads;
	std::array<std::optional<JoystickState>, g_JoystickCount> joysticks;
	std::optional<RumbleRequest> lastRumble;
	std::array<std::optional<TouchPoint>, g_TouchCount> touches;
	TouchArray frameTouches{};
	GestureState gesture;
	bool touchPointer = false;
};

namespace {

auto injectedGamepad(detail::Injection& ioInjection, const std::size_t iPad) -> GamepadState& {
	auto& slot = ioInjection.gamepads[iPad];
	if (!slot.has_value()) {
		slot.emplace();
		slot->connected = true;
	}
	return *slot;
}

auto makeDevice(window::Type& ioType, [[maybe_unused]] void* iNativeWindow) -> uniq<InputDevice> {
#if !OWL_WITH_RENDER
	// GLFW not built (OWL_MODULE_RENDER=OFF): the Null window comes with the Null input.
	ioType = window::Type::Null;
#endif
	switch (ioType) {
		case window::Type::Glfw:
#if OWL_WITH_DESKTOP
			return mkUniq<glfw::Input>(iNativeWindow);
#else
			return nullptr;
#endif
		case window::Type::Android:
#ifdef OWL_PLATFORM_ANDROID
			return mkUniq<android::Input>();
#else
			return nullptr;
#endif
		case window::Type::Null:
			return mkUniq<null::Input>();
	}
	return nullptr;
}

}// namespace

Input::Input(const window::Type iType, void* iNativeWindow)
	: m_type{iType}, mp_device{makeDevice(m_type, iNativeWindow)}, mp_injection{mkUniq<detail::Injection>()} {}

Input::Input() : Input(window::Type::Null) {}

Input::~Input() = default;

auto Input::isKeyPressed(const KeyCode iKeycode) const -> bool {
	if ((*mp_injection).held.isKeyPressed(iKeycode))
		return true;
	return mp_device && mp_device->isKeyPressed_impl(iKeycode);
}

auto Input::isMouseButtonPressed(const MouseCode iMouseCode) const -> bool {
	if ((*mp_injection).held.isMouseButtonPressed(iMouseCode))
		return true;
	return mp_device && mp_device->isMouseButtonPressed_impl(iMouseCode);
}

auto Input::getMouseX() const -> float { return getMousePos().x(); }

auto Input::getMouseY() const -> float { return getMousePos().y(); }

auto Input::getMousePos() const -> math::vec2 {
	if (const auto& cursor = (*mp_injection).cursor; cursor.has_value())
		return *cursor;
	if (mp_device)
		return mp_device->getMousePos_impl();
	return {};
}

auto Input::readState() const -> InputState {
	InputState state;
	if (mp_device)
		mp_device->readDevices_impl(state);
	const auto& inj = (*mp_injection);
	state.keys |= inj.held.keys;
	state.mouseButtons |= inj.held.mouseButtons;
	if (inj.cursor.has_value())
		state.cursor = *inj.cursor;
	state.wheel = inj.frameWheel;
	state.text = inj.frameText;
	for (std::size_t pad = 0; pad < g_GamepadCount; ++pad)
		if (const auto& injected = inj.gamepads[pad]; injected.has_value())
			state.gamepads[pad] = *injected;
	for (std::size_t slot = 0; slot < g_JoystickCount; ++slot)
		if (const auto& injected = inj.joysticks[slot]; injected.has_value())
			state.joysticks[slot] = *injected;
	for (std::size_t slot = 0; slot < g_TouchCount; ++slot)
		if (const auto& injected = inj.touches[slot]; injected.has_value()) {
			state.touches[slot] = *injected;
			state.touchPointer = true;
		}
	return state;
}

auto Input::getGamepadState(const std::size_t iPad) const -> GamepadState {
	if (iPad >= g_GamepadCount)
		return {};
	if (const auto& injected = (*mp_injection).gamepads[iPad]; injected.has_value())
		return *injected;
	return mp_device ? mp_device->getGamepadState_impl(iPad) : GamepadState{};
}

auto Input::isGamepadConnected(const std::size_t iPad) const -> bool { return getGamepadState(iPad).connected; }

auto Input::getGamepadName(const std::size_t iPad) const -> std::string {
	if (iPad >= g_GamepadCount)
		return {};
	if (const auto& injected = (*mp_injection).gamepads[iPad]; injected.has_value())
		return injected->connected ? "Injected gamepad" : "";
	return mp_device ? mp_device->getGamepadName_impl(iPad) : std::string{};
}

auto Input::addGamepadMappings(const std::string_view iMappings) -> bool {
	const auto count = countGamepadMappings(iMappings);
	if (count == 0) {
		OWL_CORE_WARN("Input: No gamepad mapping found in the mapping text.")
		return false;
	}
	if (!mp_device || !mp_device->addGamepadMappings_impl(iMappings)) {
		OWL_CORE_WARN("Input: The back-end refused {} gamepad mapping(s).", count)
		return false;
	}
	OWL_CORE_DEBUG("Input: {} gamepad mapping(s) added.", count)
	return true;
}

auto Input::loadGamepadMappings(const std::filesystem::path& iFile) -> bool {
	if (std::error_code errorCode; !is_regular_file(iFile, errorCode)) {
		OWL_CORE_WARN("Input: Gamepad mapping file '{}' not found.", iFile.string())
		return false;
	}
	return addGamepadMappings(platform::fileToString(iFile));
}

void Input::beginFrame() {
	auto& inj = (*mp_injection);
	inj.frameWheel = inj.pendingWheel;
	inj.pendingWheel = {0.f, 0.f};
	inj.frameText = std::move(inj.pendingText);
	inj.pendingText.clear();
	const auto previous = inj.frameTouches;
	const auto state = readState();
	inj.frameTouches = state.touches;
	inj.touchPointer = state.touchPointer;
	inj.gesture = evaluateGesture(previous, inj.frameTouches);
}

auto Input::isTouchPointer() const -> bool { return (*mp_injection).touchPointer; }

auto Input::getGesture() const -> GestureState { return (*mp_injection).gesture; }

void Input::addWheel(const math::vec2& iOffset) { (*mp_injection).pendingWheel += iOffset; }

void Input::addText(const std::string_view iText) { (*mp_injection).pendingText += iText; }

void Input::injectKey(const KeyCode iKeycode) {
	auto& held = (*mp_injection).held;
	held.setKey(iKeycode, !held.isKeyPressed(iKeycode));
}

void Input::injectMouseButton(const MouseCode iMouseCode) {
	auto& held = (*mp_injection).held;
	held.setMouseButton(iMouseCode, !held.isMouseButtonPressed(iMouseCode));
}

void Input::injectMousePos(const math::vec2& iMousePos) { (*mp_injection).cursor = iMousePos; }

void Input::injectWheel(const math::vec2& iOffset) { (*mp_injection).frameWheel = iOffset; }

void Input::injectGamepadButton(const std::size_t iPad, const GamepadButton iButton) {
	if (iPad >= g_GamepadCount)
		return;
	auto& pad = injectedGamepad(*mp_injection, iPad);
	pad.setButton(iButton, !pad.isButtonPressed(iButton));
}

void Input::injectGamepadAxis(const std::size_t iPad, const GamepadAxis iAxis, const float iValue) {
	if (iPad < g_GamepadCount)
		injectedGamepad(*mp_injection, iPad).setAxis(iAxis, iValue);
}

void Input::injectGamepad(const std::size_t iPad, const GamepadState& iState) {
	if (iPad < g_GamepadCount)
		(*mp_injection).gamepads[iPad] = iState;
}

auto Input::rumble(const std::size_t iPad, const float iStrong, const float iWeak, const uint32_t iDurationMs) -> bool {
	const RumbleRequest request{.pad = iPad,
								.strong = std::clamp(iStrong, 0.f, 1.f),
								.weak = std::clamp(iWeak, 0.f, 1.f),
								.durationMs = iDurationMs};
	(*mp_injection).lastRumble = request;
	return mp_device && mp_device->rumble_impl(request);
}

auto Input::getLastRumble() const -> std::optional<RumbleRequest> { return (*mp_injection).lastRumble; }

void Input::injectJoystick(const std::size_t iSlot, const JoystickState& iState) {
	if (iSlot < g_JoystickCount)
		(*mp_injection).joysticks[iSlot] = iState;
}

void Input::injectTouch(const std::size_t iSlot, const math::vec2& iPosition) {
	if (iSlot >= g_TouchCount)
		return;
	auto& slot = (*mp_injection).touches[iSlot];
	const auto origin = slot.has_value() && slot->active ? slot->origin : iPosition;
	slot = TouchPoint{true, iPosition, origin};
}

void Input::injectTouchRelease(const std::size_t iSlot) {
	if (iSlot < g_TouchCount)
		(*mp_injection).touches[iSlot].reset();
}

void Input::resetInjection() {
	auto& inj = (*mp_injection);
	inj.held = {};
	inj.cursor.reset();
	inj.gamepads = {};
	inj.joysticks = {};
	inj.touches = {};
	inj.lastRumble.reset();
}

}// namespace owl::input
