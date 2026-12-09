/**
 * @file InputDevice.h
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "input/Input.h"

#include <cstddef>
#include <string>
#include <string_view>

namespace owl::input {

/**
 * @brief
 *  Device back-end of an `Input`: what the windowing back-end reads of the keyboard, the mouse and the gamepads.
 */
class InputDevice {
public:
	InputDevice(const InputDevice&) = delete;

	InputDevice(InputDevice&&) = delete;

	auto operator=(const InputDevice&) -> InputDevice& = delete;

	auto operator=(InputDevice&&) -> InputDevice& = delete;

	InputDevice() = default;

	virtual ~InputDevice();

	/**
	 * @brief
	 *  Keyboard pressed check.
	 * @param[in] iKeycode The key.
	 * @return True if pressed.
	 */
	virtual auto isKeyPressed_impl(KeyCode iKeycode) -> bool = 0;

	/**
	 * @brief
	 *  Mouse button pressed check.
	 * @param[in] iMouseCode The button.
	 * @return True if pressed.
	 */
	virtual auto isMouseButtonPressed_impl(MouseCode iMouseCode) -> bool = 0;

	/**
	 * @brief
	 *  Mouse position.
	 * @return The position in window pixels.
	 */
	virtual auto getMousePos_impl() -> math::vec2 = 0;

	/**
	 * @brief
	 *  Read every device into a state.
	 * @param[out] oState The state to fill.
	 */
	virtual void readDevices_impl(InputState& oState) = 0;

	/**
	 * @brief
	 *  State of a gamepad.
	 * @param[in] iPad The slot.
	 * @return The state.
	 */
	virtual auto getGamepadState_impl(std::size_t iPad) -> GamepadState = 0;

	/**
	 * @brief
	 *  Name of a gamepad.
	 * @param[in] iPad The slot.
	 * @return The name, empty without a gamepad.
	 */
	virtual auto getGamepadName_impl(std::size_t iPad) -> std::string = 0;

	/**
	 * @brief
	 *  Add SDL gamepad mappings.
	 * @param[in] iMappings The mapping text.
	 * @return True when the back-end took them.
	 */
	virtual auto addGamepadMappings_impl(std::string_view iMappings) -> bool = 0;

	/**
	 * @brief
	 *  Vibrate a gamepad or the device.
	 * @param[in] iRequest The vibration.
	 * @return True when the device vibrates.
	 */
	virtual auto rumble_impl([[maybe_unused]] const RumbleRequest& iRequest) -> bool { return false; }
};

}// namespace owl::input
