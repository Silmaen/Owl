/**
 * @file GameLayer.h
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <owl.h>

#include <cstdint>
#include <string>

namespace example {

/**
 * @brief
 *  Plays the first scene of the game: what the Owl runner does, reduced to the scene, its scripts and the quit request.
 */
class GameLayer final : public owl::app::layer::Layer {
public:
	GameLayer(const GameLayer&) = delete;

	GameLayer(GameLayer&&) = delete;

	auto operator=(const GameLayer&) -> GameLayer& = delete;

	auto operator=(GameLayer&&) -> GameLayer& = delete;

	/**
	 * @brief
	 *  Constructor.
	 * @param[in] iFirstScene Scene to play, in the pack or in an asset folder.
	 * @param[in] iMaxFrames Frames the scene may take to quit, 0 for no limit; the game fails when it takes more.
	 */
	GameLayer(std::string iFirstScene, uint32_t iMaxFrames);

	~GameLayer() override = default;

	/**
	 * @brief
	 *  Load the first scene.
	 */
	void onAttach() override;

	/**
	 * @brief
	 *  Run one frame of the scene.
	 * @param[in] iTimeStep Frame time delta.
	 */
	void onUpdate(const owl::core::Timestep& iTimeStep) override;

private:
	/// Scene to play.
	std::string m_firstScene;
	/// Frames the scene may take to quit, 0 for no limit.
	uint32_t m_maxFrames;
	/// Frames played.
	uint32_t m_frames{0};
	/// The scene being played.
	owl::shared<owl::scene::Scene> m_scene;
};

}// namespace example
