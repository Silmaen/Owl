/**
 * @file BindingCapture.cpp
 * @author Silmaen
 * @date 15/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "input/BindingCapture.h"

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

auto BindingCapture::feed(const InputState& iState) -> std::optional<ActionBinding> {
	if (!m_armed)
		return std::nullopt;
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
	for (std::size_t code = 0; code < g_KeyCount; ++code) {
		if (iState.keys[code] && !m_ignoredKeys[code]) {
			m_armed = false;
			return makeBinding(BindingSource::Key, code);
		}
	}
	for (std::size_t code = 0; code < g_MouseButtonCount; ++code) {
		if (iState.mouseButtons[code] && !m_ignoredMouse[code]) {
			m_armed = false;
			return makeBinding(BindingSource::MouseButton, code);
		}
	}
	for (std::size_t pad = 0; pad < g_GamepadCount; ++pad) {
		const auto& state = iState.gamepads[pad];
		if (!state.connected)
			continue;
		for (std::size_t code = 0; code < g_GamepadButtonCount; ++code) {
			if (state.buttons[code] && !m_ignoredPadButtons[pad][code]) {
				m_armed = false;
				return makeBinding(BindingSource::GamepadButton, code);
			}
		}
		for (std::size_t axis = 0; axis < g_GamepadAxisCount; ++axis) {
			if (std::abs(state.axes[axis]) < axisThreshold || m_ignoredPadAxes[pad][axis])
				continue;
			m_armed = false;
			const auto isStick = axis < static_cast<std::size_t>(gamepad::LeftTrigger);
			if (isStick && m_kind == ActionKind::Vector)
				return makeBinding(BindingSource::GamepadStick, axis < 2 ? 0 : 1);
			return makeBinding(BindingSource::GamepadAxis, axis);
		}
	}
	for (std::size_t slot = 0; slot < g_JoystickCount; ++slot) {
		const auto& state = iState.joysticks[slot];
		if (!state.connected)
			continue;
		for (std::size_t code = 0; code < g_JoystickButtonCount; ++code) {
			if (state.buttons[code] && !m_ignoredJoystickButtons[slot][code]) {
				m_armed = false;
				return makeBinding(BindingSource::JoystickButton, code);
			}
		}
		for (std::size_t axis = 0; axis < g_JoystickAxisCount; ++axis) {
			if (std::abs(state.axes[axis] - m_joystickRest[slot][axis]) < axisThreshold)
				continue;
			m_armed = false;
			return makeBinding(BindingSource::JoystickAxis, axis);
		}
	}
	return std::nullopt;
}

}// namespace owl::input
