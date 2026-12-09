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
#include "core/task/Task.h"
#include "scene/LevelTransition.h"
#include "scene/SceneSerializer.h"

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
	if (request.applyMods) {
		if (app::Application::instanced())
			std::ignore = app::Application::get().applyMods();
		if (request.levelName.empty())
			request.levelName = iCurrentLevel;
	}
	auto state = mkShared<State>();
	state->sourceName = LevelTransition::resolveLevelName(request.levelName);
	state->targetName = request.targetName;
	state->velocity = request.initialVelocity;
	mp_state = state;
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
	if (!mp_state || !mp_state->done.load(std::memory_order_acquire))
		return std::nullopt;
	const auto state = std::move(mp_state);
	Result result{.scene = nullptr,
				  .sourceName = state->sourceName,
				  .targetName = state->targetName,
				  .velocity = state->velocity};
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
