/**
 * @file Input.h
 * @author Silmaen
 * @date 06/12/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "input/Gamepad.h"
#include "input/InputFrame.h"
#include "input/KeyCodes.h"
#include "input/MouseCode.h"
#include "math/vectors.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

/**
 * @brief
 *  Windowing back-ends (declared here so `input` does not depend on the `window` module).
 */
namespace owl::window {
enum struct Type : uint8_t;
}// namespace owl::window

namespace owl::input {

class InputDevice;

namespace detail {
struct Injection;
}// namespace detail

/**
 * @brief
 *  A vibration asked of a gamepad or of the device.
 */
struct OWL_API RumbleRequest {
	/// Gamepad slot.
	std::size_t pad{0};
	/// Strength of the low-frequency motor, in [0, 1].
	float strong{0.f};
	/// Strength of the high-frequency motor, in [0, 1].
	float weak{0.f};
	/// Duration in milliseconds.
	uint32_t durationMs{0};
};

/**
 * @brief
 *  Input layer: polling of the device back-end (GLFW or Null) merged with the injected input.
 *
 * Injection lives here, not in the back-ends, so scenarios, tests and tools drive the game on any window type.
 */
class OWL_API Input final {
public:
	Input(const Input&) = delete;

	Input(Input&&) = delete;

	auto operator=(const Input&) -> Input& = delete;

	auto operator=(Input&&) -> Input& = delete;

	/**
	 * @brief
	 *  Open the input of a windowing back-end.
	 * @param[in] iType The windowing back-end (Null when the render module is not built).
	 * @param[in] iNativeWindow The native window the back-end polls (`GLFWwindow*` for GLFW), null otherwise.
	 */
	explicit Input(window::Type iType, void* iNativeWindow = nullptr);

	/**
	 * @brief
	 *  Open the Null input: injection only, no device.
	 */
	Input();

	~Input();

	/**
	 * @brief
	 *  The windowing back-end of the input.
	 * @return The back-end.
	 */
	[[nodiscard]] auto getType() const -> window::Type { return m_type; }

	/**
	 * @brief
	 *  Keyboard pressed check, live (device or injection): game code reads `scene::Scene::getInputFrame()`.
	 * @param[in] iKeycode The Key to check.
	 * @return True if pressed.
	 */
	[[nodiscard]] auto isKeyPressed(KeyCode iKeycode) const -> bool;

	/**
	 * @brief
	 *  Mouse button pressed check, live (device or injection).
	 * @param[in] iMouseCode Mouse button to check.
	 * @return True if pressed.
	 */
	[[nodiscard]] auto isMouseButtonPressed(MouseCode iMouseCode) const -> bool;

	/**
	 * @brief
	 *  Get mouse X position.
	 * @return Mouse X Position.
	 */
	[[nodiscard]] auto getMouseX() const -> float;

	/**
	 * @brief
	 *  Get mouse Y position.
	 * @return Mouse Y Position.
	 */
	[[nodiscard]] auto getMouseY() const -> float;

	/**
	 * @brief
	 *  Get mouse position.
	 * @return Mouse Position.
	 */
	[[nodiscard]] auto getMousePos() const -> math::vec2;

	/**
	 * @brief
	 *  Gamepad state, live: the injected state of the slot when there is one, else the device.
	 * @param[in] iPad The gamepad slot (0 to 15).
	 * @return The state; disconnected for a slot out of range or without a gamepad.
	 */
	[[nodiscard]] auto getGamepadState(std::size_t iPad) const -> GamepadState;

	/**
	 * @brief
	 *  Whether a gamepad is connected in a slot, live (device or injection).
	 * @param[in] iPad The gamepad slot.
	 * @return True if connected.
	 */
	[[nodiscard]] auto isGamepadConnected(std::size_t iPad) const -> bool;

	/**
	 * @brief
	 *  Name of the gamepad of a slot, from its mapping.
	 * @param[in] iPad The gamepad slot.
	 * @return The name, `Injected gamepad` for an injected slot, empty when not connected.
	 */
	[[nodiscard]] auto getGamepadName(std::size_t iPad) const -> std::string;

	/**
	 * @brief
	 *  Add gamepad mappings in the SDL_GameControllerDB format (one `GUID,name,mapping...` per line).
	 *
	 * On GLFW they go to `glfwUpdateGamepadMappings` (a mapping replaces the built-in one of the same GUID); the Null
	 * back-end only checks them.
	 * @param[in] iMappings The mapping text.
	 * @return True if at least one mapping line was found and accepted.
	 */
	auto addGamepadMappings(std::string_view iMappings) -> bool;

	/**
	 * @brief
	 *  Read a gamepad mapping file and add its mappings.
	 * @param[in] iFile The file (SDL_GameControllerDB format).
	 * @return True if the file was read and its mappings accepted.
	 */
	auto loadGamepadMappings(const std::filesystem::path& iFile) -> bool;

	/**
	 * @brief
	 *  Snapshot of the devices merged with the injected input; the wheel and the text are those of the current frame.
	 * @return The current input state.
	 */
	[[nodiscard]] auto readState() const -> InputState;

	/**
	 * @brief
	 *  Start a frame: the wheel offset and the text added since the previous call become those of this frame, and
	 *  the touches of the previous frame give the two-finger gesture.
	 *
	 * Called once per frame by `app::Application::run`, before the layers update.
	 */
	void beginFrame();

	/**
	 * @brief
	 *  Two-finger gesture of the current frame (pinch and pan since the previous frame), computed by `beginFrame()`.
	 * @return The gesture, inactive without two fingers held across both frames.
	 */
	[[nodiscard]] auto getGesture() const -> GestureState;

	/**
	 * @brief
	 *  Whether the cursor of the current frame is driven by a finger rather than a mouse, computed by `beginFrame()`.
	 * @return True when the pointer is a touch screen.
	 */
	[[nodiscard]] auto isTouchPointer() const -> bool;

	/**
	 * @brief
	 *  Add a wheel offset to the current frame interval (scroll events, injection).
	 * @param[in] iOffset The offset (x horizontal, y vertical).
	 */
	void addWheel(const math::vec2& iOffset);

	/**
	 * @brief
	 *  Add typed characters to the current frame interval (character events of the window, injection).
	 * @param[in] iText The characters, in UTF-8.
	 */
	void addText(std::string_view iText);

	/**
	 * @brief
	 *  Simulate key toggle, on any back-end: the key reads as held until toggled again or reset.
	 * @param[in] iKeycode the key to press/release.
	 */
	void injectKey(KeyCode iKeycode);

	/**
	 * @brief
	 *  Simulate mouse key toggle, on any back-end.
	 * @param[in] iMouseCode the key to press/release.
	 */
	void injectMouseButton(MouseCode iMouseCode);

	/**
	 * @brief
	 *  Simulate mouse movement, on any back-end: the injected position replaces the device one until reset.
	 * @param[in] iMousePos The new mouse pos.
	 */
	void injectMousePos(const math::vec2& iMousePos);

	/**
	 * @brief
	 *  Simulate the wheel offset of the current frame, on any back-end: it replaces the frame wheel until the next
	 *  `beginFrame()`.
	 * @param[in] iOffset The offset (x horizontal, y vertical).
	 */
	void injectWheel(const math::vec2& iOffset);

	/**
	 * @brief
	 *  Simulate a gamepad button toggle, on any back-end; the slot then reads as an injected, connected gamepad.
	 * @param[in] iPad The gamepad slot.
	 * @param[in] iButton The button to press/release.
	 */
	void injectGamepadButton(std::size_t iPad, GamepadButton iButton);

	/**
	 * @brief
	 *  Simulate a gamepad axis value, on any back-end; the slot then reads as an injected, connected gamepad.
	 * @param[in] iPad The gamepad slot.
	 * @param[in] iAxis The axis.
	 * @param[in] iValue The raw value (sticks in [-1, 1], triggers in [0, 1]).
	 */
	void injectGamepadAxis(std::size_t iPad, GamepadAxis iAxis, float iValue);

	/**
	 * @brief
	 *  Replace the state of a gamepad slot, on any back-end (a disconnected state hides the device).
	 * @param[in] iPad The gamepad slot.
	 * @param[in] iState The injected state.
	 */
	void injectGamepad(std::size_t iPad, const GamepadState& iState);

	/**
	 * @brief
	 *  Vibrate a gamepad, or the device itself on a phone or a tablet.
	 *
	 * The request is always recorded (`getLastRumble()`), whatever the back-end can do: GLFW has no vibration API, so
	 * a desktop gamepad does not vibrate; Android gives a haptic pulse.
	 * @param[in] iPad The gamepad slot.
	 * @param[in] iStrong Strength of the low-frequency motor, clamped to [0, 1].
	 * @param[in] iWeak Strength of the high-frequency motor, clamped to [0, 1].
	 * @param[in] iDurationMs Duration in milliseconds.
	 * @return True when the device vibrated.
	 */
	auto rumble(std::size_t iPad, float iStrong, float iWeak, uint32_t iDurationMs) -> bool;

	/**
	 * @brief
	 *  Last vibration asked through `rumble()`, kept until `resetInjection()`.
	 * @return The request, nothing when none was asked.
	 */
	[[nodiscard]] auto getLastRumble() const -> std::optional<RumbleRequest>;

	/**
	 * @brief
	 *  Replace the state of a raw joystick slot, on any back-end (a disconnected state hides the device).
	 * @param[in] iSlot The joystick slot.
	 * @param[in] iState The injected state.
	 */
	void injectJoystick(std::size_t iSlot, const JoystickState& iState);

	/**
	 * @brief
	 *  Put a finger on the touch screen or move it, on any back-end: the injected slot replaces the device one.
	 * @param[in] iSlot The touch slot (0 to 9).
	 * @param[in] iPosition The position in the window, in pixels.
	 */
	void injectTouch(std::size_t iSlot, const math::vec2& iPosition);

	/**
	 * @brief
	 *  Lift an injected finger; the slot reads as the device again.
	 * @param[in] iSlot The touch slot.
	 */
	void injectTouchRelease(std::size_t iSlot);

	/**
	 * @brief
	 *  Clear the previously defined injections (keys, buttons, cursor, gamepads, touches).
	 */
	void resetInjection();

private:
	/// The windowing back-end.
	window::Type m_type;
	/// The device back-end (null when there is none).
	uniq<InputDevice> mp_device;
	/// The injected input, merged with the device.
	uniq<detail::Injection> mp_injection;
};

}// namespace owl::input
