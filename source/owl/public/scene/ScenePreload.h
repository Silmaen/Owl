/**
 * @file ScenePreload.h
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "core/UUID.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace owl::core::task {
class Scheduler;
}// namespace owl::core::task

namespace owl::renderer {
class PlanetSurface;
}// namespace owl::renderer

namespace owl::scene {
class Scene;

/**
 * @brief
 *  Load of the next level while the current one keeps running, then a switch to it without a frame stall.
 *
 * `start` reads, migrates and parses the level on a worker of the task scheduler; once parsed, the main thread
 * creates its entities (in the scheduler's `frame`, as any termination callback), the textures decode on the workers
 * (the async texture path, uploaded by the main thread), and the height map of every `Planet` is evaluated on a
 * worker of its own and handed to the planet, so that its first frame finds it built. `getProgress` grows from 0 to 1
 * along these steps; `isReady` tells when the level can be switched to. `LevelLoader` takes a ready (or running)
 * preload of the level it is asked for instead of loading it again, so `scene.load_scene` and `scene.transition_to`
 * switch to it at once.
 *
 * Without a scheduler every step runs at once in `start`. One preload at a time: a new `start` drops the previous one.
 */
class OWL_API ScenePreload final {
public:
	/**
	 * @brief
	 *  Step a preload is at.
	 */
	enum struct Stage : uint8_t {
		Idle,///< No preload.
		Reading,///< The file is read and parsed on a worker.
		Building,///< The entities are created; textures and planet height maps are built on the workers.
		Ready,///< The level can be switched to.
		Failed,///< The level could not be read or loaded (the reason is logged).
	};

	ScenePreload(const ScenePreload&) = delete;

	ScenePreload(ScenePreload&&) = delete;

	auto operator=(const ScenePreload&) -> ScenePreload& = delete;

	auto operator=(ScenePreload&&) -> ScenePreload& = delete;

	/**
	 * @brief
	 *  Default constructor: no preload.
	 */
	ScenePreload();

	~ScenePreload();

	/**
	 * @brief
	 *  Start preloading a level, dropping the previous preload unless it is the same level.
	 * @param[in] iLevelName The level, as `scene.load_scene` names it (the `.owl` extension may be left out).
	 * @param[in] iScheduler The scheduler running the workers; null to do every step now.
	 * @return False when the level name is empty.
	 */
	auto start(const std::string& iLevelName, core::task::Scheduler* iScheduler) -> bool;

	/**
	 * @brief
	 *  Get the step of the preload.
	 * @return The stage (`Ready` once the textures and the planet height maps are built).
	 */
	[[nodiscard]] auto getStage() const -> Stage;

	/**
	 * @brief
	 *  Tell whether the preloaded level can be switched to.
	 * @return True when ready.
	 */
	[[nodiscard]] auto isReady() const -> bool { return getStage() == Stage::Ready; }

	/**
	 * @brief
	 *  Get the progress of the preload.
	 * @return 0 when idle or failed, 1 when ready, the share of the steps done in between.
	 */
	[[nodiscard]] auto getProgress() const -> float;

	/**
	 * @brief
	 *  Tell whether a level name names the level of this preload.
	 * @param[in] iLevelName The level, as `scene.load_scene` names it.
	 * @return True when the preload (in any stage but `Idle`) is of that level.
	 */
	[[nodiscard]] auto isOf(const std::string& iLevelName) const -> bool;

	/**
	 * @brief
	 *  Get the level of the preload, as resolved (asset path with its `.owl` extension).
	 * @return The level, empty when idle.
	 */
	[[nodiscard]] auto getLevelName() const -> const std::string&;

	/**
	 * @brief
	 *  Get the pack entry or file the level was read from.
	 * @return The source, empty before it was read.
	 */
	[[nodiscard]] auto getSourceName() const -> const std::string&;

	/**
	 * @brief
	 *  Take the preloaded level and go back to idle.
	 * @return The level (not started), null unless ready.
	 */
	auto take() -> shared<Scene>;

	/**
	 * @brief
	 *  Drop the preload: its workers finish on their own and their results are never used.
	 */
	void cancel() noexcept;

	/**
	 * @brief
	 *  Key a level name is compared by: the asset path with the `.owl` extension.
	 * @param[in] iLevelName The level name.
	 * @return The key.
	 */
	[[nodiscard]] static auto levelKey(const std::string& iLevelName) -> std::string;

private:
	/// State shared with the workers.
	struct State;

	/**
	 * @brief
	 *  Read and parse the level (worker side).
	 * @param[in,out] ioState The state of the preload.
	 * @param[in] iRoots The asset folders searched after the pack.
	 */
	static void readAndParse(State& ioState, const std::vector<std::filesystem::path>& iRoots);

	/**
	 * @brief
	 *  Create the entities of the parsed level and start the planet workers (main thread).
	 * @param[in] iState The state of the preload.
	 */
	static void build(const shared<State>& iState);

	/**
	 * @brief
	 *  Hand a built surface to its planet (main thread).
	 * @param[in,out] ioState The state of the preload.
	 * @param[in] iUuid The planet entity.
	 * @param[in] iSurface The surface, null when its worker failed.
	 * @param[in] iKey The surface key of the planet when its worker started.
	 */
	static void finishPlanet(State& ioState, core::UUID iUuid, const shared<const renderer::PlanetSurface>& iSurface,
							 const std::string& iKey);

	/// The preload in flight.
	shared<State> mp_state;
};

}// namespace owl::scene
