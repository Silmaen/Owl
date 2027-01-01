/**
 * @file LevelLoader.cpp
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "scene/LevelLoader.h"

#include "app/Application.h"
#include "app/EngineContext.h"
#include "core/task/Task.h"
#include "scene/KeptScenes.h"
#include "scene/LevelTransition.h"
#include "scene/ScenePreload.h"
#include "scene/SceneSerializer.h"
#include "scene/ScreenTransition.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace owl::scene {

// Written by the worker before `done`, read on the main thread after it.
struct LevelLoader::State {
	std::optional<ParsedScene> parsed;
	std::string sourceName;
	std::string targetName;
	math::vec2f velocity{0.f, 0.f};
	std::atomic<bool> done{false};
	// The preload of the level, taken instead of a load of its own (main thread only).
	ScenePreload* preload = nullptr;
	// The level to take from the kept scenes, empty to load it (main thread only).
	std::string keptLevel;
	bool keepsCurrent = false;
};

LevelLoader::LevelLoader() = default;

LevelLoader::~LevelLoader() = default;

auto LevelLoader::isLoading() const -> bool { return mp_state != nullptr; }

void LevelLoader::cancel() noexcept { mp_state.reset(); }

auto LevelLoader::start(Scene& ioCurrent, const std::string& iCurrentLevel) -> bool {
	if (mp_state || !ioCurrent.teleportRequest.pending)
		return false;
	auto request = ioCurrent.teleportRequest;
	ioCurrent.teleportRequest.pending = false;
	ioCurrent.teleportRequest.keepCurrent = false;
	if (request.applyMods) {
		request.keepCurrent = false;
		ioCurrent.getKeptScenes()->clear();
		if (app::Application::instanced())
			std::ignore = app::Application::get().applyMods();
		if (request.levelName.empty())
			request.levelName = iCurrentLevel;
	}
	auto state = mkShared<State>();
	state->sourceName = LevelTransition::resolveLevelName(request.levelName);
	state->targetName = request.targetName;
	state->velocity = request.initialVelocity;
	state->keepsCurrent = request.keepCurrent;
	mp_state = state;
	if (const auto& kept = ioCurrent.getKeptScenes(); kept->isKept(request.levelName)) {
		if (!KeptScenes::isNetworked(ioCurrent)) {
			state->keptLevel = request.levelName;
			if (auto* context = ioCurrent.getEngineContext(); context != nullptr) {
				context->getScreenTransition().skipLoading();
				if (auto& preload = context->getScenePreload(); preload.isOf(request.levelName))
					preload.cancel();
			}
			return true;
		}
		OWL_CORE_WARN("LevelLoader: Level '{}' cannot resume in a network session, it is loaded anew.",
					  state->sourceName)
		std::ignore = kept->drop(request.levelName);
	}
	if (auto* context = ioCurrent.getEngineContext(); context != nullptr) {
		// Every load goes through the preload of the context: one already running for the level is taken as it is.
		auto& preload = context->getScenePreload();
		if (request.applyMods)
			preload.cancel();
		if (preload.isOf(request.levelName))
			OWL_CORE_DEBUG("LevelLoader: Level '{}' taken from its preload.", state->sourceName)
		if (preload.start(request.levelName, ioCurrent.getTaskScheduler())) {
			state->preload = &preload;
			return true;
		}
	}
	auto searchRoots = LevelTransition::getSearchRoots();
	if (!app::Application::instanced()) {
		readAndParse(*state, request.levelName, searchRoots);
		return true;
	}
	app::Application::get().getTaskScheduler().pushTask(
			core::task::Task([state, levelName = request.levelName,
							  roots = std::move(searchRoots)]() -> void { readAndParse(*state, levelName, roots); },
							 []() -> void {}));
	return true;
}

auto LevelLoader::poll(const Scene& iCurrent) -> std::optional<Result> {
	if (mp_state && !mp_state->keptLevel.empty())
		return takeKept(iCurrent);
	if (mp_state && mp_state->preload != nullptr)
		return pollPreload(iCurrent);
	if (!mp_state || !mp_state->done.load(std::memory_order_acquire))
		return std::nullopt;
	const auto state = std::move(mp_state);
	Result result{.scene = nullptr,
				  .sourceName = state->sourceName,
				  .targetName = state->targetName,
				  .velocity = state->velocity,
				  .keepsCurrent = state->keepsCurrent};
	if (!state->parsed) {
		OWL_CORE_ERROR("LevelTransition: Level '{}' not found."
					   " Fix: check the target scene of the teleport trigger, relative to the project folder.",
					   state->sourceName)
		return result;
	}
	using clk = std::chrono::steady_clock;
	const auto t0 = clk::now();
	result.scene = LevelTransition::loadLevel(*state->parsed, iCurrent);
	OWL_CORE_DEBUG("LevelLoader: Level '{}' built in {:.1f} ms.", state->sourceName,
				   std::chrono::duration<double, std::milli>{clk::now() - t0}.count())
	return result;
}

auto LevelLoader::pollPreload(const Scene& iCurrent) -> std::optional<Result> {
	auto& preload = *mp_state->preload;
	const auto stage = preload.getStage();
	if (stage != ScenePreload::Stage::Ready && stage != ScenePreload::Stage::Failed &&
		stage != ScenePreload::Stage::Idle)
		return std::nullopt;
	const auto state = std::move(mp_state);
	Result result{.scene = nullptr,
				  .sourceName = preload.getSourceName().empty() ? state->sourceName : preload.getSourceName(),
				  .targetName = state->targetName,
				  .velocity = state->velocity,
				  .keepsCurrent = state->keepsCurrent};
	result.scene = preload.take();
	if (!result.scene) {
		OWL_CORE_ERROR("LevelTransition: Level '{}' could not be preloaded. Fix: check the path given to the load.",
					   state->sourceName)
		preload.cancel();
		return result;
	}
	result.scene->getGameState() = iCurrent.getGameState();
	std::ignore = LevelTransition::carryPersistentEntities(iCurrent, result.scene);
	return result;
}

auto LevelLoader::takeKept(const Scene& iCurrent) -> Result {
	const auto state = std::move(mp_state);
	Result result{.scene = iCurrent.getKeptScenes()->take(state->keptLevel),
				  .sourceName = state->sourceName,
				  .targetName = state->targetName,
				  .velocity = state->velocity,
				  .keepsCurrent = state->keepsCurrent};
	if (!result.scene) {
		OWL_CORE_ERROR("LevelLoader: Level '{}' is no longer kept.", state->sourceName)
		return result;
	}
	result.sourceName = result.scene->getLevelName();
	result.scene->getGameState() = iCurrent.getGameState();
	std::ignore = LevelTransition::carryPersistentEntities(iCurrent, result.scene);
	OWL_CORE_DEBUG("LevelLoader: Level '{}' taken back from memory.", result.sourceName)
	return result;
}

void LevelLoader::leave(const shared<Scene>& iCurrent, const Result& iResult) {
	const auto kept = iCurrent->getKeptScenes();
	iCurrent->setKeptScenes(nullptr);
	iResult.scene->setKeptScenes(kept);
	if (!iResult.keepsCurrent || !kept->keep(iCurrent))
		iCurrent->onEndRuntime();
}

void LevelLoader::readAndParse(State& ioState, const std::string& iLevelName,
							   const std::vector<std::filesystem::path>& iRoots) {
	using clk = std::chrono::steady_clock;
	const auto t0 = clk::now();
	if (auto source = LevelTransition::readLevel(iLevelName, iRoots); source) {
		ioState.sourceName = source->sourceName;
		ioState.parsed = SceneSerializer::parseBuffer(source->bytes, source->sourceName);
		OWL_CORE_DEBUG("LevelLoader: Level '{}' read and parsed in {:.1f} ms ({} bytes).", ioState.sourceName,
					   std::chrono::duration<double, std::milli>{clk::now() - t0}.count(), source->bytes.size())
	}
	ioState.done.store(true, std::memory_order_release);
}

}// namespace owl::scene
