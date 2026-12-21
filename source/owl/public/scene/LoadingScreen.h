/**
 * @file LoadingScreen.h
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "core/Timestep.h"
#include "math/vectors.h"

#include <string>

namespace owl::scene {
class Scene;
class ScreenTransition;

/**
 * @brief
 *  The loading screen of a scene transition: a scene (`.owl`) or a HUD (`.owlhud`) drawn and updated while the next
 *  scene loads.
 *
 * The host (runner, editor viewport) calls `update` once per frame after its scene: when the transition enters its
 * `Loading` phase with a request naming a loading screen, the screen is read and started (its scripts run, reading
 * `scene.get_load_progress()`); it is updated and drawn over the frame as long as that phase lasts, then stopped. The
 * transition draws no cover of its own meanwhile (`ScreenTransition::setLoadingScreenActive`). A HUD without camera is
 * drawn by the HUD pass alone. A screen that cannot be read leaves the plain cover of the transition.
 */
class OWL_API LoadingScreen final {
public:
	LoadingScreen(const LoadingScreen&) = delete;

	LoadingScreen(LoadingScreen&&) = delete;

	auto operator=(const LoadingScreen&) -> LoadingScreen& = delete;

	auto operator=(LoadingScreen&&) -> LoadingScreen& = delete;

	/**
	 * @brief
	 *  Default constructor: no screen.
	 */
	LoadingScreen();

	~LoadingScreen();

	/**
	 * @brief
	 *  Follow the transition: start, update and draw, or stop the loading screen it names.
	 * @param[in,out] ioTransition The screen transition of the engine context.
	 * @param[in] iTimeStep The time step of the frame.
	 * @param[in] iViewport The viewport size in pixels.
	 */
	void update(ScreenTransition& ioTransition, const core::Timestep& iTimeStep, const math::vec2ui& iViewport);

	/**
	 * @brief
	 *  Stop the screen now (end of Play, scene swap by the editor).
	 */
	void stop();

	/**
	 * @brief
	 *  Whether a loading screen runs.
	 * @return True while one is drawn.
	 */
	[[nodiscard]] auto isActive() const -> bool { return mp_scene != nullptr; }

	/**
	 * @brief
	 *  Get the scene of the loading screen.
	 * @return The scene, null when none runs.
	 */
	[[nodiscard]] auto getScene() const -> const shared<Scene>& { return mp_scene; }

	/**
	 * @brief
	 *  Read a loading screen: a scene file, or a HUD file loaded as a scene of its own.
	 * @param[in] iPath The asset path (`.owl` or `.owlhud`).
	 * @return The scene, not started; null when it cannot be read (the reason is logged).
	 */
	[[nodiscard]] static auto load(const std::string& iPath) -> shared<Scene>;

private:
	/// The running screen.
	shared<Scene> mp_scene;
	/// The screen of the current `Loading` phase was tried already (started, or failed to load).
	bool m_tried = false;
};

}// namespace owl::scene
