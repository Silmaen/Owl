/**
 * @file CameraOrthoController.h
 * @author Silmaen
 * @date 17/12/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Timestep.h"
#include "event/AppEvent.h"
#include "event/MouseEvent.h"
#include "input/Touch.h"
#include "renderer/CameraOrtho.h"

namespace owl::renderer {
/**
 * @brief
 *  Class For controlling ortho camera.
 */
class OWL_API CameraOrthoController final {
public:
	/**
	 * @brief
	 *  Copy constructor.
	 */
	CameraOrthoController(const CameraOrthoController&) = default;

	/**
	 * @brief
	 *  Move constructor.
	 */
	CameraOrthoController(CameraOrthoController&&) = default;

	/**
	 * @brief
	 *  Copy assignment operator.
	 * @return A reference to this object.
	 */
	auto operator=(const CameraOrthoController&) -> CameraOrthoController& = default;

	/**
	 * @brief
	 *  Move assignment operator.
	 * @return A reference to this object.
	 */
	auto operator=(CameraOrthoController&&) -> CameraOrthoController& = default;

	/**
	 * @brief
	 *  Constructor.
	 * @param[in] iAspectRatio Camera's aspect ratio.
	 * @param[in] iRotation Camera's rotation.
	 */
	explicit CameraOrthoController(float iAspectRatio, bool iRotation = false);

	/**
	 * @brief
	 *  Destructor.
	 */
	~CameraOrthoController() = default;

	/**
	 * @brief
	 *  Frame function.
	 * @param[in] iTimeStep Time step.
	 */
	void onUpdate(const core::Timestep& iTimeStep);

	/**
	 * @brief
	 *  Event Management.
	 * @param[in,out] ioEvent The received event.
	 */
	void onEvent(event::Event& ioEvent);

	/**
	 * @brief
	 *  Action when view port is resized.
	 * @param[in] iSize New size.
	 */
	void onResize(const math::vec2ui& iSize);

	/**
	 * @brief
	 *  Zoom and move with a two-finger gesture: the pinch scales the view, the pan drags the world with the fingers.
	 * @param[in] iGesture The gesture of the frame.
	 */
	void onGesture(const input::GestureState& iGesture);

	/**
	 * @brief
	 *  Access to the camera.
	 * @return The camera.
	 */
	auto getCamera() -> renderer::CameraOrtho& { return m_camera; }

	/**
	 * @brief
	 *  Access to the camera.
	 * @return The camera.
	 */
	[[nodiscard]] auto getCamera() const -> const renderer::CameraOrtho& { return m_camera; }

	/**
	 * @brief
	 *  Access to the zoom level.
	 * @return The Zoom level.
	 */
	[[nodiscard]] auto getZoomLevel() const -> float { return m_zoomLevel; }

	/**
	 * @brief
	 *  Define the new zoom level.
	 * @param[in] iLevel The new level.
	 */
	void setZoomLevel(const float iLevel) { m_zoomLevel = iLevel; }

private:
	/**
	 * @brief
	 *  Action on mouse scroll.
	 * @param[in] iEvent The Mouse event.
	 * @return True if treated.
	 */
	auto onMouseScrolled(const event::MouseScrolledEvent& iEvent) -> bool;

	/**
	 * @brief
	 *  Action on window resize.
	 * @param[in] iEvent The Window resize event.
	 * @return True if treated.
	 */
	auto onWindowResized(const event::WindowResizeEvent& iEvent) -> bool;

	/// Aspect ratio of the camera.
	float m_aspectRatio;
	/// Camera's zoom level.
	float m_zoomLevel{1.0f};
	/// Height of the viewport in pixels, 0 until the first resize.
	float m_viewportHeight{0.f};
	/// The camera.
	renderer::CameraOrtho m_camera;
	/// if camera's rotation allowed.
	bool m_rotation;
	/// Camera's position in the world.
	math::vec3 m_cameraPosition = {0.0f, 0.0f, 0.0f};
	/// Camera's rotation in degrees, in the anti-clockwise direction.
	float m_cameraRotation{0.0f};

	/// Camera's Translation speed.
	float m_cameraTranslationSpeed{5.0f};
	/// Camera's Rotation Speed.
	float m_cameraRotationSpeed{180.0f};
};
}// namespace owl::renderer
