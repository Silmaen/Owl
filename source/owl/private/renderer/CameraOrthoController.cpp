/**
 * @file CameraOrthoController.cpp
 * @author Silmaen
 * @date 17/12/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "input/Input.h"
#include "renderer/CameraOrthoController.h"

#include <algorithm>
#include <cmath>

namespace owl::renderer {

namespace {
constexpr float g_HalfTurn{180.f};
constexpr float g_FullTurn{360.f};
constexpr float g_ZoomScroll{0.25f};

}// namespace

CameraOrthoController::CameraOrthoController(const float iAspectRatio, const bool iRotation)
	: m_aspectRatio{iAspectRatio},

	  m_camera(-m_aspectRatio * m_zoomLevel, m_aspectRatio * m_zoomLevel, -m_zoomLevel, m_zoomLevel),
	  m_rotation{iRotation} {}

void CameraOrthoController::onUpdate(const core::Timestep& iTimeStep) {
	OWL_PROFILE_FUNCTION()

	onGesture(input::Input::getGesture());
	const auto delta = iTimeStep.getSeconds();
	const auto angle = static_cast<double>(math::radians(m_cameraRotation));
	if (input::Input::isKeyPressed(input::key::A)) {
		m_cameraPosition.x() -= static_cast<float>(cos(angle)) * m_cameraTranslationSpeed * delta;
		m_cameraPosition.y() -= static_cast<float>(sin(angle)) * m_cameraTranslationSpeed * delta;
	} else if (input::Input::isKeyPressed(input::key::D)) {
		m_cameraPosition.x() += static_cast<float>(cos(angle)) * m_cameraTranslationSpeed * delta;
		m_cameraPosition.y() += static_cast<float>(sin(angle)) * m_cameraTranslationSpeed * delta;
	}
	if (input::Input::isKeyPressed(input::key::W)) {
		m_cameraPosition.x() += static_cast<float>(sin(angle)) * m_cameraTranslationSpeed * delta;
		m_cameraPosition.y() += static_cast<float>(cos(angle)) * m_cameraTranslationSpeed * delta;
	} else if (input::Input::isKeyPressed(input::key::S)) {
		m_cameraPosition.x() -= static_cast<float>(sin(angle)) * m_cameraTranslationSpeed * delta;
		m_cameraPosition.y() -= static_cast<float>(cos(angle)) * m_cameraTranslationSpeed * delta;
	}
	if (m_rotation) {
		if (input::Input::isKeyPressed(input::key::Q))
			m_cameraRotation += m_cameraRotationSpeed * delta;
		if (input::Input::isKeyPressed(input::key::E))
			m_cameraRotation -= m_cameraRotationSpeed * delta;
		if (m_cameraRotation > g_HalfTurn)
			m_cameraRotation -= g_FullTurn;
		else if (m_cameraRotation <= -g_HalfTurn)
			m_cameraRotation += g_FullTurn;
		m_camera.setRotation(m_cameraRotation);
	}
	m_camera.setPosition(m_cameraPosition);
	m_cameraTranslationSpeed = m_zoomLevel;
}

void CameraOrthoController::onEvent(event::Event& ioEvent) {
	OWL_PROFILE_FUNCTION()

	event::EventDispatcher dispatcher(ioEvent);
	dispatcher.dispatch<event::MouseScrolledEvent>(
			[this]<typename T0>(T0&& ioArgs) -> bool { return onMouseScrolled(std::forward<T0>(ioArgs)); });
	dispatcher.dispatch<event::WindowResizeEvent>(
			[this]<typename T0>(T0&& ioArgs) -> bool { return onWindowResized(std::forward<T0>(ioArgs)); });
}

auto CameraOrthoController::onMouseScrolled(const event::MouseScrolledEvent& iEvent) -> bool {
	OWL_PROFILE_FUNCTION()

	m_zoomLevel -= iEvent.getYOff() * g_ZoomScroll;
	m_zoomLevel = std::max(m_zoomLevel, g_ZoomScroll);
	m_camera.setProjection(-m_aspectRatio * m_zoomLevel, m_aspectRatio * m_zoomLevel, -m_zoomLevel, m_zoomLevel);
	return false;
}

auto CameraOrthoController::onWindowResized(const event::WindowResizeEvent& iEvent) -> bool {
	OWL_PROFILE_FUNCTION()

	onResize(iEvent.getSize());
	return false;
}

void CameraOrthoController::onGesture(const input::GestureState& iGesture) {
	if (!iGesture.active)
		return;
	if (iGesture.pinch > 1e-3f)
		m_zoomLevel = std::max(m_zoomLevel / iGesture.pinch, g_ZoomScroll);
	if (m_viewportHeight > 0.f) {
		const float worldPerPixel = 2.f * m_zoomLevel / m_viewportHeight;
		const auto angle = static_cast<double>(math::radians(m_cameraRotation));
		const float dx = -iGesture.pan.x() * worldPerPixel;
		const float dy = iGesture.pan.y() * worldPerPixel;
		m_cameraPosition.x() += dx * static_cast<float>(std::cos(angle)) + dy * static_cast<float>(std::sin(angle));
		m_cameraPosition.y() += dx * static_cast<float>(std::sin(angle)) + dy * static_cast<float>(std::cos(angle));
	}
	m_camera.setPosition(m_cameraPosition);
	m_camera.setProjection(-m_aspectRatio * m_zoomLevel, m_aspectRatio * m_zoomLevel, -m_zoomLevel, m_zoomLevel);
}

void CameraOrthoController::onResize(const math::vec2ui& iSize) {
	m_viewportHeight = static_cast<float>(iSize.y());
	m_aspectRatio = iSize.ratio();
	m_camera.setProjection(-m_aspectRatio * m_zoomLevel, m_aspectRatio * m_zoomLevel, -m_zoomLevel, m_zoomLevel);
}

}// namespace owl::renderer
