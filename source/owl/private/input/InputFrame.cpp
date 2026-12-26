/**
 * @file InputFrame.cpp
 * @author Silmaen
 * @date 14/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "input/InputFrame.h"

#include <cstddef>

namespace owl::input {

void InputSampler::reset(const InputState& iState) {
	m_latest = iState;
	m_latest.wheel = {0.f, 0.f};
	m_latest.text.clear();
	m_pending = m_latest;
	m_observedSinceTick = false;
}

void InputSampler::observe(const InputState& iFrame) {
	if (m_observedSinceTick) {
		m_pending.keys |= iFrame.keys;
		m_pending.mouseButtons |= iFrame.mouseButtons;
		m_pending.cursor = iFrame.cursor;
		m_pending.wheel += iFrame.wheel;
		m_pending.text += iFrame.text;
		for (std::size_t pad = 0; pad < g_GamepadCount; ++pad) {
			auto& pending = m_pending.gamepads[pad];
			const auto& frame = iFrame.gamepads[pad];
			pending.buttons |= frame.buttons;
			pending.axes = frame.axes;
			pending.connected = frame.connected;
		}
		for (std::size_t slot = 0; slot < g_JoystickCount; ++slot) {
			auto& pending = m_pending.joysticks[slot];
			const auto& frame = iFrame.joysticks[slot];
			pending.buttons |= frame.buttons;
			pending.axes = frame.axes;
			pending.connected = frame.connected;
		}
		for (std::size_t slot = 0; slot < g_TouchCount; ++slot) {
			auto& pending = m_pending.touches[slot];
			const auto& frame = iFrame.touches[slot];
			if (frame.active || !pending.active)
				pending = frame;
		}
	} else {
		m_pending = iFrame;
	}
	m_latest = iFrame;
	m_observedSinceTick = true;
}

auto InputSampler::take() -> InputState {
	InputState tick = m_pending;
	m_pending = m_latest;
	m_pending.wheel = {0.f, 0.f};
	m_pending.text.clear();
	m_observedSinceTick = false;
	return tick;
}

}// namespace owl::input
