/**
 * @file LevelLoader.h
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "Scene.h"
#include "core/Core.h"
#include "math/vectors.h"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace owl::scene {

/**
 * @brief
 *  Asynchronous load of the level a teleport asks for, the same for the runner and the editor.
 *
 * `start` takes the teleport request of the running scene and reads and parses the level on a worker of the
 * application's task scheduler (synchronously without an application); `poll`, on the main thread, builds the level
 * once the worker is done. The running scene keeps playing meanwhile, and a level that fails to load leaves it
 * running. A scene with an engine context loads through its `ScenePreload`: the entities are created in a frame of
 * the scheduler, the textures and the planet height maps built on the workers, and a level already preloaded is taken
 * as it is instead of being read again.
 */
class OWL_API LevelLoader final {
public:
	/**
	 * @brief
	 *  A level built by `poll`.
	 */
	struct Result {
		/// The new level, null when it could not be read or loaded (the reason is logged).
		shared<Scene> scene;
		/// Pack entry or file path the level was read from.
		std::string sourceName;
		/// Name of the entity the player arrives at.
		std::string targetName;
		/// Velocity of the player on arrival, in the frame of the target.
		math::vec2f velocity{0.f, 0.f};
	};

	LevelLoader(const LevelLoader&) = delete;

	LevelLoader(LevelLoader&&) = delete;

	auto operator=(const LevelLoader&) -> LevelLoader& = delete;

	auto operator=(LevelLoader&&) -> LevelLoader& = delete;

	/**
	 * @brief
	 *  Default constructor.
	 */
	LevelLoader();

	~LevelLoader();

	/**
	 * @brief
	 *  Start loading the level of the teleport request of a scene, and clear that request.
	 *
	 * A request that applies the mods mounts them first, so the level and its scripts come from them; with an empty
	 * level name it reloads `iCurrentLevel`.
	 * @param[in,out] ioCurrent The running scene.
	 * @param[in] iCurrentLevel The level the running scene was read from.
	 * @return True when a load started; false without a pending request or while a load is in flight.
	 */
	auto start(Scene& ioCurrent, const std::string& iCurrentLevel = {}) -> bool;

	/**
	 * @brief
	 *  Tell whether a load is in flight (started, not yet returned by `poll`).
	 * @return True while loading.
	 */
	[[nodiscard]] auto isLoading() const -> bool;

	/**
	 * @brief
	 *  Build the level once its worker is done (main thread).
	 * @param[in] iCurrent The running scene, whose game state the new level takes.
	 * @return The result once the load finished, nullopt while it runs or when nothing is loading.
	 */
	auto poll(const Scene& iCurrent) -> std::optional<Result>;

	/**
	 * @brief
	 *  Forget the load in flight: its worker finishes on its own and its level is never built.
	 */
	void cancel() noexcept;

private:
	/// State shared with the worker.
	struct State;

	/**
	 * @brief
	 *  Read and parse a level (worker side), then mark the state done.
	 * @param[in,out] ioState The state of the load.
	 * @param[in] iLevelName The level asked for.
	 * @param[in] iRoots The asset folders searched after the pack.
	 */
	static void readAndParse(State& ioState, const std::string& iLevelName,
							 const std::vector<std::filesystem::path>& iRoots);

	/**
	 * @brief
	 *  Poll a load taken from the preload of the engine context (main thread).
	 * @param[in] iCurrent The running scene, whose game state the new level takes.
	 * @return The result once the preload is ready or failed, nullopt while it runs.
	 */
	auto pollPreload(const Scene& iCurrent) -> std::optional<Result>;

	/// The load in flight.
	shared<State> mp_state;
};

}// namespace owl::scene
