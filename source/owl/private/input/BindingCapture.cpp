/**
 * @file BindingCapture.cpp
 * @author Silmaen
 * @date 15/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "input/BindingCapture.h"

#include <bitset>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace owl::input {

namespace {

auto makeBinding(const BindingSource iSource, const std::size_t iCode) -> ActionBinding {
	ActionBinding binding;
	binding.source = iSource;
	binding.code = static_cast<uint16_t>(iCode);
	return binding;
}

template<std::size_t N>
auto firstNewBit(const std::bitset<N>& iPressed, const std::bitset<N>& iIgnored) -> std::optional<std::size_t> {
	for (std::size_t code = 0; code < N; ++code) {
		if (iPressed[code] && !iIgnored[code])
			return code;
	}
	return std::nullopt;
}

}// namespace

void BindingCapture::begin(const InputState& iBaseline, const ActionKind iKind) {
	m_armed = true;
	m_kind = iKind;
	m_ignoredKeys = iBaseline.keys;
	m_ignoredMouse = iBaseline.mouseButtons;
	for (std::size_t pad = 0; pad < g_GamepadCount; ++pad) {
		const auto& state = iBaseline.gamepads[pad];
		m_ignoredPadButtons[pad] = state.buttons;
		m_ignoredPadAxes[pad].reset();
		for (std::size_t axis = 0; axis < g_GamepadAxisCount; ++axis)
			m_ignoredPadAxes[pad][axis] = std::abs(state.axes[axis]) >= axisRelease;
	}
	for (std::size_t slot = 0; slot < g_JoystickCount; ++slot) {
		m_ignoredJoystickButtons[slot] = iBaseline.joysticks[slot].buttons;
		m_joystickRest[slot] = iBaseline.joysticks[slot].axes;
	}
}

void BindingCapture::releaseIgnored(const InputState& iState) {
	m_ignoredKeys &= iState.keys;
	m_ignoredMouse &= iState.mouseButtons;
	for (std::size_t pad = 0; pad < g_GamepadCount; ++pad) {
		const auto& state = iState.gamepads[pad];
		m_ignoredPadButtons[pad] &= state.buttons;
		for (std::size_t axis = 0; axis < g_GamepadAxisCount; ++axis) {
			if (std::abs(state.axes[axis]) < axisRelease)
				m_ignoredPadAxes[pad][axis] = false;
		}
	}
	for (std::size_t slot = 0; slot < g_JoystickCount; ++slot)
		m_ignoredJoystickButtons[slot] &= iState.joysticks[slot].buttons;
}

auto BindingCapture::scanGamepad(const std::size_t iPad, const GamepadState& iState) const
		-> std::optional<ActionBinding> {
	if (!iState.connected)
		return std::nullopt;
	if (const auto code = firstNewBit(iState.buttons, m_ignoredPadButtons[iPad]))
		return makeBinding(BindingSource::GamepadButton, *code);
	for (std::size_t axis = 0; axis < g_GamepadAxisCount; ++axis) {
		if (std::abs(iState.axes[axis]) < axisThreshold || m_ignoredPadAxes[iPad][axis])
			continue;
		const auto isStick = axis < static_cast<std::size_t>(gamepad::LeftTrigger);
		if (isStick && m_kind == ActionKind::Vector)
			return makeBinding(BindingSource::GamepadStick, axis < 2 ? 0 : 1);
		return makeBinding(BindingSource::GamepadAxis, axis);
	}
	return std::nullopt;
}

auto BindingCapture::scanJoystick(const std::size_t iSlot, const JoystickState& iState) const
		-> std::optional<ActionBinding> {
	if (!iState.connected)
		return std::nullopt;
	if (const auto code = firstNewBit(iState.buttons, m_ignoredJoystickButtons[iSlot]))
		return makeBinding(BindingSource::JoystickButton, *code);
	for (std::size_t axis = 0; axis < g_JoystickAxisCount; ++axis) {
		if (std::abs(iState.axes[axis] - m_joystickRest[iSlot][axis]) < axisThreshold)
			continue;
		return makeBinding(BindingSource::JoystickAxis, axis);
	}
	return std::nullopt;
}

auto BindingCapture::scan(const InputState& iState) const -> std::optional<ActionBinding> {
	if (const auto code = firstNewBit(iState.keys, m_ignoredKeys))
		return makeBinding(BindingSource::Key, *code);
	if (const auto code = firstNewBit(iState.mouseButtons, m_ignoredMouse))
		return makeBinding(BindingSource::MouseButton, *code);
	for (std::size_t pad = 0; pad < g_GamepadCount; ++pad) {
		if (auto binding = scanGamepad(pad, iState.gamepads[pad]))
			return binding;
	}
	for (std::size_t slot = 0; slot < g_JoystickCount; ++slot) {
		if (auto binding = scanJoystick(slot, iState.joysticks[slot]))
			return binding;
	}
	return std::nullopt;
}

auto BindingCapture::feed(const InputState& iState) -> std::optional<ActionBinding> {
	if (!m_armed)
		return std::nullopt;
	releaseIgnored(iState);
	auto binding = scan(iState);
	if (binding)
		m_armed = false;
	return binding;
}

}// namespace owl::input
