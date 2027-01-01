/**
 * @file ScreenTransition.cpp
 * @author Silmaen
 * @date 10/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "math/elementaryFunctions.h"
#include "scene/ScreenTransition.h"

#include "renderer/Renderer.h"

#include "app/Application.h"
#include "data/fonts/FontLibrary.h"
#include "renderer/CameraOrtho.h"
#include "renderer/Renderer2D.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace owl::scene {


namespace {

auto isWipe(const ScreenTransition::Type iType) -> bool {
	switch (iType) {
		case ScreenTransition::Type::WipeLeft:
		case ScreenTransition::Type::WipeRight:
		case ScreenTransition::Type::WipeUp:
		case ScreenTransition::Type::WipeDown:
			return true;
		case ScreenTransition::Type::None:
		case ScreenTransition::Type::FadeIn:
		case ScreenTransition::Type::FadeOut:
			return false;
	}
	return false;
}

void renderOverlay(renderer::Renderer& ioRenderer, const ScreenTransition::Type iType, const float iProgress,
				   const math::vec4& iColor, const float iVw, const float iVh) {
	if (isWipe(iType)) {
		math::Transform bar;
		bar.scale() = {iVw, iVh, 1.f};
		float cx = iVw * 0.5f;
		float cy = iVh * 0.5f;
		switch (iType) {
			case ScreenTransition::Type::WipeLeft:
				cx -= iProgress * iVw;
				break;
			case ScreenTransition::Type::WipeRight:
				cx += iProgress * iVw;
				break;
			case ScreenTransition::Type::WipeUp:
				cy += iProgress * iVh;
				break;
			case ScreenTransition::Type::WipeDown:
				cy -= iProgress * iVh;
				break;
			case ScreenTransition::Type::None:
			case ScreenTransition::Type::FadeIn:
			case ScreenTransition::Type::FadeOut:
				break;// `isWipe` already filtered these out.
		}
		bar.translation() = {cx, cy, 0.9f};
		ioRenderer.get2D().drawQuad({.transform = bar, .color = iColor});
		return;
	}
	float alpha = 1.f;
	switch (iType) {
		case ScreenTransition::Type::FadeIn:
			alpha = 1.f - iProgress;
			break;
		case ScreenTransition::Type::FadeOut:
			alpha = iProgress;
			break;
		case ScreenTransition::Type::None:
		case ScreenTransition::Type::WipeLeft:
		case ScreenTransition::Type::WipeRight:
		case ScreenTransition::Type::WipeUp:
		case ScreenTransition::Type::WipeDown:
			break;
	}
	math::Transform fullscreen;
	fullscreen.translation() = {iVw * 0.5f, iVh * 0.5f, 0.9f};
	fullscreen.scale() = {iVw, iVh, 1.f};
	const math::vec4 tint{iColor.r(), iColor.g(), iColor.b(), iColor.a() * alpha};
	ioRenderer.get2D().drawQuad({.transform = fullscreen, .color = tint});
}

auto contrastColor(const math::vec4& iCover) -> math::vec4 {
	const float luma = 0.299f * iCover.r() + 0.587f * iCover.g() + 0.114f * iCover.b();
	return luma < 0.5f ? math::vec4{0.95f, 0.95f, 0.95f, 1.f} : math::vec4{0.05f, 0.05f, 0.05f, 1.f};
}

void renderLoadingScreen(renderer::Renderer& ioRenderer, const math::vec4& iColor, const float iElapsed,
						 const float iVw, const float iVh) {
	math::Transform fullscreen;
	fullscreen.translation() = {iVw * 0.5f, iVh * 0.5f, 0.9f};
	fullscreen.scale() = {iVw, iVh, 1.f};
	ioRenderer.get2D().drawQuad({.transform = fullscreen, .color = iColor});

	const auto fg = contrastColor(iColor);

	constexpr int kDotCount = 8;
	const float radius = std::min(iVw, iVh) * 0.05f;
	const float dotSize = radius * 0.35f;
	const float cx = iVw * 0.5f;
	const float cy = iVh * 0.5f + radius * 1.5f;
	const float headAngle = iElapsed * std::numbers::pi_v<float> * 2.f;
	for (int i = 0; i < kDotCount; ++i) {
		const float fraction = static_cast<float>(i) / static_cast<float>(kDotCount);
		const float angle = -fraction * 2.f * std::numbers::pi_v<float>;
		const float dotX = cx + radius * math::cos(angle);
		const float dotY = cy + radius * math::sin(angle);
		const float headOffset = std::fmod(static_cast<float>(i) - headAngle / (2.f * std::numbers::pi_v<float>),
										   static_cast<float>(kDotCount));
		const float wrapped = headOffset < 0.f ? headOffset + static_cast<float>(kDotCount) : headOffset;
		const float trailRatio = wrapped / static_cast<float>(kDotCount);
		const float alpha = 0.25f + 0.75f * (1.f - trailRatio);
		math::Transform dotTr;
		dotTr.translation() = {dotX, dotY, 0.91f};
		dotTr.scale() = {dotSize, dotSize, 1.f};
		const math::vec4 tint{fg.r(), fg.g(), fg.b(), fg.a() * alpha};
		ioRenderer.get2D().drawQuad({.transform = dotTr, .color = tint});
	}

	if (!app::Application::instanced())
		return;
	const auto font = app::Application::get().getFontLibrary().getDefaultFont();
	if (!font)
		return;
	math::Transform textTr;
	const float textHeight = std::min(iVw, iVh) * 0.04f;
	textTr.translation() = {cx, cy - radius * 2.5f - textHeight * 0.5f, 0.91f};
	textTr.scale() = {textHeight, textHeight, 1.f};
	ioRenderer.get2D().drawString({.transform = textTr, .text = "Loading", .font = font, .color = fg, .entityId = -1});
}

}// namespace

void ScreenTransition::play(const Type iType, const float iDuration, const math::vec4& iColor) {
	m_type = iType;
	m_duration = std::max(iDuration, 0.001f);
	m_elapsed = 0.f;
	m_color = iColor;
	if (m_phase == Phase::Idle)
		m_phase = (iType == Type::None) ? Phase::Idle : Phase::OutAnim;
}

void ScreenTransition::start(const Type iType, const float iDuration) {
	play(iType, iDuration, math::vec4{0.f, 0.f, 0.f, 1.f});
}

void ScreenTransition::requestSceneLoad(const SceneLoadRequest& iRequest) {
	m_request = iRequest;
	m_loadDispatched = false;
	m_loadingHeld = 0.f;
	m_phase = Phase::OutAnim;
	m_type = iRequest.outType;
	m_duration = std::max(iRequest.outDuration, 0.001f);
	m_elapsed = 0.f;
	m_color = iRequest.color;
}

void ScreenTransition::update(const float iDeltaTime) {
	switch (m_phase) {
		case Phase::Idle:
			return;
		case Phase::OutAnim:
			{
				if (m_type == Type::None) {
					// Direct `play(None, …)` was used — nothing to animate, drop straight to Idle.
					m_phase = Phase::Idle;
					return;
				}
				m_elapsed += iDeltaTime;
				if (m_elapsed >= m_duration) {
					if (m_request.has_value()) {
						m_phase = Phase::Loading;
						m_loadingHeld = 0.f;
					} else {
						// Primitive overlay: no orchestrator follow-up.
						m_type = Type::None;
						m_phase = Phase::Idle;
					}
				}
				return;
			}
		case Phase::Loading:
			{
				m_loadingHeld += iDeltaTime;
				if (!m_request.has_value())
					return;// awaiting host call — keep showing the loading screen.
				if (m_loadDispatched && !m_loadPending && m_loadingHeld >= m_request->minHoldDuration) {
					m_phase = Phase::InAnim;
					m_type = m_request->inType;
					m_duration = std::max(m_request->inDuration, 0.001f);
					m_elapsed = 0.f;
				}
				return;
			}
		case Phase::InAnim:
			{
				m_elapsed += iDeltaTime;
				if (m_elapsed >= m_duration) {
					m_phase = Phase::Idle;
					m_type = Type::None;
					m_request.reset();
					m_loadDispatched = false;
					m_loadingHeld = 0.f;
				}
				return;
			}
	}
}

void ScreenTransition::render(renderer::Renderer& ioRenderer, const float iViewportWidth,
							  const float iViewportHeight) const {
	if (m_phase == Phase::Idle)
		return;

	const renderer::CameraOrtho cam(0.f, iViewportWidth, 0.f, iViewportHeight);
	ioRenderer.get2D().beginScene(cam);

	switch (m_phase) {
		case Phase::Idle:
			break;
		case Phase::OutAnim:
		case Phase::InAnim:
			{
				const float progress = std::clamp(m_elapsed / m_duration, 0.f, 1.f);
				// A wipe uncovers the screen as it progresses, as a fade in does.
				const Type drawn = m_reducedMotion && isWipe(m_type) ? Type::FadeIn : m_type;
				renderOverlay(ioRenderer, drawn, progress, m_color, iViewportWidth, iViewportHeight);
				break;
			}
		case Phase::Loading:
			if (!m_loadingScreenActive)
				renderLoadingScreen(ioRenderer, m_color, m_loadingHeld, iViewportWidth, iViewportHeight);
			break;
	}

	ioRenderer.get2D().endScene();
}

auto ScreenTransition::isActive() const -> bool { return m_phase != Phase::Idle; }

auto ScreenTransition::getProgress() const -> float {
	switch (m_phase) {
		case Phase::Idle:
			return 1.f;
		case Phase::OutAnim:
		case Phase::InAnim:
			return m_duration <= 0.f ? 1.f : std::clamp(m_elapsed / m_duration, 0.f, 1.f);
		case Phase::Loading:
			if (m_request.has_value() && m_request->minHoldDuration > 0.f)
				return std::clamp(m_loadingHeld / m_request->minHoldDuration, 0.f, 1.f);
			return 1.f;
	}
	return 1.f;
}

auto ScreenTransition::getType() const -> Type { return m_type; }

auto ScreenTransition::getColor() const -> const math::vec4& { return m_color; }

auto ScreenTransition::getPhase() const -> Phase { return m_phase; }

auto ScreenTransition::pendingLoadPath() -> std::optional<std::string> {
	if (m_phase != Phase::Loading || !m_request.has_value() || m_loadDispatched)
		return std::nullopt;
	m_loadDispatched = true;
	return m_request->scenePath;
}

void ScreenTransition::reset() {
	m_type = Type::None;
	m_duration = 0.f;
	m_elapsed = 0.f;
	m_color = math::vec4{0.f, 0.f, 0.f, 1.f};
	m_phase = Phase::Idle;
	m_request.reset();
	m_loadDispatched = false;
	m_loadingHeld = 0.f;
	m_loadPending = false;
	m_loadingScreenActive = false;
}

auto ScreenTransition::getLoadingScreen() const -> const std::string& {
	static const std::string s_none;
	return m_request ? m_request->loadingScreen : s_none;
}

void ScreenTransition::skipLoading() {
	if (!m_request)
		return;
	m_request->loadingScreen.clear();
	m_request->minHoldDuration = 0.f;
}

}// namespace owl::scene
