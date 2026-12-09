/**
 * @file Input.h
 * @author Silmaen
 * @date 06/12/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "input/InputDevice.h"

#include <cstddef>
#include <string>
#include <string_view>

namespace owl::input::glfw {
/**
 * @brief
 *  Specialization class for inputs using glfw.
 */
class OWL_API Input final : public InputDevice {
public:
	Input(const Input&) = delete;

	Input(Input&&) = delete;

	auto operator=(const Input&) -> Input& = delete;

	auto operator=(Input&&) -> Input& = delete;

	/**
	 * @brief
	 *  Poll a GLFW window.
	 * @param[in] iWindow The `GLFWwindow*` to poll (null polls nothing).
	 */
	explicit Input(void* iWindow);

	~Input() override = default;

	/**
	 * @brief
	 *  Keyboard pressed check, private implementation.
	 * @param[in] iKeycode The Key to check.
	 * @return True if pressed.
	 */
	auto isKeyPressed_impl(KeyCode iKeycode) -> bool override;

	/**
	 * @brief
	 *  Mouse button pressed check, private implementation.
	 * @param[in] iMouseCode Mouse button to check.
	 * @return True if pressed.
	 */
	auto isMouseButtonPressed_impl(MouseCode iMouseCode) -> bool override;

	/**
	 * @brief
	 *  Get mouse position, private implementation.
	 * @return Mouse Position.
	 */
	auto getMousePos_impl() -> math::vec2 override;

	/**
	 * @brief
	 *  Fill the keys, buttons and cursor held by the devices of the application window.
	 * @param[out] oState The state to fill.
	 */
	void readDevices_impl(InputState& oState) override;

	/**
	 * @brief
	 *  Gamepad state through `glfwGetGamepadState`, triggers rescaled to [0, 1].
	 * @param[in] iPad The gamepad slot (GLFW joystick id).
	 * @return The state; disconnected without a window or a mapped gamepad.
	 */
	auto getGamepadState_impl(std::size_t iPad) -> GamepadState override;

	/**
	 * @brief
	 *  Gamepad name through `glfwGetGamepadName`.
	 * @param[in] iPad The gamepad slot (GLFW joystick id).
	 * @return The name, empty when not a gamepad.
	 */
	auto getGamepadName_impl(std::size_t iPad) -> std::string override;

	/**
	 * @brief
	 *  Hand gamepad mappings to `glfwUpdateGamepadMappings`.
	 * @param[in] iMappings The mapping text.
	 * @return True if GLFW accepted them (GLFW must be initialised: a window exists).
	 */
	auto addGamepadMappings_impl(std::string_view iMappings) -> bool override;

private:
	/// The polled window (`GLFWwindow*`).
	void* mp_window = nullptr;
};

}// namespace owl::input::glfw
