/**
 * @file Joystick.h
 * @author Silmaen
 * @date 01/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"

#include <array>
#include <bitset>
#include <cstddef>

namespace owl::input {

/// Number of raw joystick slots (GLFW joystick ids 0 to 7).
inline constexpr std::size_t g_JoystickCount = 8;
/// Number of axes read on a raw joystick (a throttle or a flight stick may have many).
inline constexpr std::size_t g_JoystickAxisCount = 16;
/// Number of buttons read on a raw joystick.
inline constexpr std::size_t g_JoystickButtonCount = 32;

/**
 * @brief
 *  A device read as raw axes and buttons, whatever its mapping: joysticks, throttles, pedals.
 */
struct OWL_API JoystickState {
	/// Whether a device is plugged in this slot.
	bool connected = false;
	/// Axis values as the device reports them, in [-1, 1].
	std::array<float, g_JoystickAxisCount> axes{};
	/// Buttons held down.
	std::bitset<g_JoystickButtonCount> buttons;

	/**
	 * @brief
	 *  Value of an axis.
	 * @param[in] iAxis The axis index.
	 * @return The value; 0 for an index out of range.
	 */
	[[nodiscard]] auto getAxis(const std::size_t iAxis) const -> float {
		return iAxis < g_JoystickAxisCount ? axes[iAxis] : 0.f;
	}

	/**
	 * @brief
	 *  Whether a button is held down.
	 * @param[in] iButton The button index.
	 * @return True if held; false for an index out of range.
	 */
	[[nodiscard]] auto isButtonPressed(const std::size_t iButton) const -> bool {
		return iButton < g_JoystickButtonCount && buttons[iButton];
	}

	/**
	 * @brief
	 *  Set the value of an axis; an index out of range is ignored.
	 * @param[in] iAxis The axis index.
	 * @param[in] iValue The value.
	 */
	void setAxis(const std::size_t iAxis, const float iValue) {
		if (iAxis < g_JoystickAxisCount)
			axes[iAxis] = iValue;
	}

	/**
	 * @brief
	 *  Set the state of a button; an index out of range is ignored.
	 * @param[in] iButton The button index.
	 * @param[in] iPressed Whether the button is held.
	 */
	void setButton(const std::size_t iButton, const bool iPressed) {
		if (iButton < g_JoystickButtonCount)
			buttons[iButton] = iPressed;
	}
};

}// namespace owl::input
