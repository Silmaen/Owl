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
#include "math/vectors.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace owl::core::task {
class Scheduler;
}// namespace owl::core::task

namespace owl::renderer {
class PlanetSurface;
class Renderer;
class RenderStack;
struct EnabledRenderersConfig;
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
 * along these steps, evenly and never back; `isReady` tells when the level can be switched to. `LevelLoader` takes a
 * ready (or running) preload of the level it is asked for instead of loading it again, so `scene.load_scene` and
 * `scene.transition_to` switch to it at once.
 *
 * A host that draws (`setWarmUp`, the game runner) adds a last step: `stepWarmUp`, called in each of its frames, draws
 * the next level off screen until its graphics pipelines are created by the workers and its images are uploaded, so
 * that the first frames after the switch find them.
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
		Building,///< The entities are created; textures, meshes and planet height maps are built on the workers.
		Warming,///< The level is drawn off screen by `stepWarmUp`, its pipelines created on the workers.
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

	/// Makes the renderer stack a level is drawn with, from the renderers the level enables.
	using StackFactory = std::function<renderer::RenderStack(const renderer::EnabledRenderersConfig&)>;

	/**
	 * @brief
	 *  Add the `Warming` stage to the next preloads: the caller then calls `stepWarmUp` in each frame.
	 * @param[in] iFactory Makes the renderer stack of the level; empty to leave the stage out.
	 */
	void setWarmUp(StackFactory iFactory) { m_stackFactory = std::move(iFactory); }

	/**
	 * @brief
	 *  Draw the level off screen once when it is in the `Warming` stage and the workers are done with the last draw.
	 *  Call it inside a frame, after the current scene is drawn.
	 * @param[in,out] ioRenderer The renderer; its stack and its framebuffer are given back as they were.
	 * @param[in] iSize Size of the frame, in pixels.
	 */
	void stepWarmUp(renderer::Renderer& ioRenderer, const math::vec2ui& iSize);

	/**
	 * @brief
	 *  Get the step of the preload.
	 * @return The stage (`Ready` once every step before the switch is done).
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
	 *  Get the progress of the preload, the largest value returned since `start`.
	 *
	 * A level loaded before keeps the time of each stage of its last complete load: the stages share [0, 1) by these
	 * times and a running stage counts the time spent over its last time, at most 0.95 of its share. A first load
	 * uses fixed shares: Reading 0.1, Building 0.6 (0.9 without warm-up), Warming 0.3; Building counts the planets
	 * (20), meshes (4) and textures (1) built, Warming 80 % for the pipelines no longer pending and 20 % for the draws.
	 * @return 0 when idle or failed, 1 when ready, the progress in between.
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

	/**
	 * @brief
	 *  Read the mesh files of the level on the workers (main thread).
	 * @param[in] iState The state of the preload.
	 */
	static void loadMeshes(const shared<State>& iState);

	/// Durations of the stages of one complete load.
	struct StageDurations {
		/// Time spent reading and parsing the file.
		std::chrono::steady_clock::duration reading{};
		/// Time spent creating the entities and building their resources.
		std::chrono::steady_clock::duration building{};
		/// Time spent drawing the level off screen.
		std::chrono::steady_clock::duration warming{};
	};

	/// Makes the renderer stack of a level to warm up, empty without that stage.
	StackFactory m_stackFactory;
	/// The preload in flight.
	shared<State> mp_state;
	/// Stage durations of the last complete load of each level, by `levelKey`; kept across loads.
	mutable std::map<std::string, StageDurations> m_history;
};

}// namespace owl::scene
