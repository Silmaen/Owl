/**
 * @file ScenePreload.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "scene/ScenePreload.h"

#include "app/EngineContext.h"
#include "core/Log.h"
#include "core/task/Scheduler.h"
#include "core/task/Task.h"
#include "data/assets/AssetReference.h"
#include "data/geometry/MeshLoader.h"
#include "renderer/MeshCache.h"
#include "renderer/RenderStack.h"
#include "renderer/Renderer.h"
#include "renderer/gpu/Framebuffer.h"
#include "renderer/gpu/RenderDevice.h"
#include "renderer/gpu/Texture.h"
#include "scene/Entity.h"
#include "scene/LevelTransition.h"
#include "scene/Scene.h"
#include "scene/SceneSerializer.h"
#include "scene/component/components.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace owl::scene {

// Written by the workers before their termination callbacks, read and changed on the main thread after them.
struct ScenePreload::State {
	std::string levelName;
	std::string sourceName;
	core::task::Scheduler* scheduler = nullptr;
	std::optional<ParsedScene> parsed;
	Stage stage = Stage::Reading;
	shared<Scene> scene;
	size_t planetCount = 0;
	size_t planetsBuilt = 0;
	size_t textureCount = 0;
	size_t meshCount = 0;
	size_t meshesRead = 0;
	// Off screen draws of the warm-up: how many, and what they are drawn with.
	uint32_t warmDraws = 0;
	bool warm = false;
	std::optional<std::chrono::steady_clock::time_point> warmingSince;
	bool settled = false;
	std::optional<renderer::RenderStack> stack;
	shared<renderer::gpu::Framebuffer> target;
	bool cancelled = false;
	std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
};

namespace {

// Off screen draws a level may take: a scene that never settles is still switched to.
constexpr uint32_t g_maxWarmDraws = 16;

// Longest warm-up, whatever the workers still make.
constexpr std::chrono::seconds g_maxWarmTime{30};

// Number of textures of a scene still decoding on the workers, and their total.
auto countTextures(const Scene& iScene) -> std::pair<size_t, size_t> {
	size_t pending = 0;
	size_t total = 0;
	const auto countOne = [&pending, &total](const shared<renderer::gpu::Texture2D>& iTexture) -> void {
		if (!iTexture)
			return;
		++total;
		if (iTexture->getLoadState() == renderer::gpu::LoadState::Pending)
			++pending;
	};
	for (const auto [entity, sprite]: iScene.view<const component::SpriteRenderer>().each()) countOne(sprite.texture);
	for (const auto [entity, sprite]: iScene.view<const component::AnimatedSpriteRenderer>().each())
		countOne(sprite.texture);
	for (const auto [entity, background]: iScene.view<const component::BackgroundTexture>().each())
		countOne(background.texture);
	for (const auto [entity, image]: iScene.view<const component::UiImage>().each()) countOne(image.texture);
	for (const auto [entity, window]: iScene.view<const component::UiWindow>().each())
		for (const auto& icon: {window.closeIcon, window.foldIcon, window.unfoldIcon}) countOne(icon);
	return {pending, total};
}

}// namespace

void ScenePreload::readAndParse(State& ioState, const std::vector<std::filesystem::path>& iRoots) {
	if (auto source = LevelTransition::readLevel(ioState.levelName, iRoots); source) {
		ioState.sourceName = source->sourceName;
		ioState.parsed = SceneSerializer::parseBuffer(source->bytes, source->sourceName);
	}
}

void ScenePreload::finishPlanet(State& ioState, const core::UUID iUuid,
								const shared<const renderer::PlanetSurface>& iSurface, const std::string& iKey) {
	++ioState.planetsBuilt;
	if (!ioState.scene || !iSurface)
		return;
	if (auto entity = ioState.scene->findEntityByUUID(iUuid); entity && entity.hasComponent<component::Planet>())
		std::ignore = entity.getComponent<component::Planet>().adoptSurface(iSurface, iKey);
}

void ScenePreload::build(const shared<State>& iState) {
	auto& state = *iState;
	if (!state.parsed || !state.parsed->valid) {
		if (!state.parsed)
			OWL_CORE_ERROR("ScenePreload: Level '{}' not found. Fix: check the path given to scene.preload.",
						   state.levelName)
		else
			OWL_CORE_ERROR("ScenePreload: Level '{}' is invalid: {}.", state.sourceName, state.parsed->error)
		state.stage = Stage::Failed;
		state.parsed.reset();
		return;
	}
	auto level = mkShared<Scene>();
	if (const auto loaded = SceneSerializer(level).applyParsed(*state.parsed); !loaded) {
		OWL_CORE_ERROR("ScenePreload: Level '{}' could not be loaded.", state.sourceName)
		state.stage = Stage::Failed;
		state.parsed.reset();
		return;
	}
	state.parsed.reset();
	state.scene = level;
	state.stage = Stage::Building;
	state.textureCount = countTextures(*level).second;
	loadMeshes(iState);
	struct Job {
		core::UUID uuid;
		std::string key;
		std::string graph;
		uint64_t seed;
		uint32_t resolution;
		bool distinctSides;
		uint32_t referenceResolution;
		renderer::PlanetSettings settings;
	};
	std::vector<Job> jobs;
	for (const auto [entity, planet]: level->view<const component::Planet>().each()) {
		jobs.push_back({.uuid = Entity{entity, level.get()}.getUUID(),
						.key = planet.getSurfaceKey(),
						.graph = planet.graph,
						.seed = planet.seed,
						.resolution = planet.heightResolution,
						.distinctSides = planet.distinctSides,
						.referenceResolution = planet.referenceResolution,
						.settings = planet.settings});
	}
	state.planetCount = jobs.size();
	for (auto& job: jobs) {
		if (state.scheduler == nullptr) {
			finishPlanet(state, job.uuid,
						 component::buildPlanetSurface(job.graph, job.seed, job.resolution, job.settings, {},
													   job.distinctSides, job.referenceResolution),
						 job.key);
			continue;
		}
		auto surface = mkShared<shared<const renderer::PlanetSurface>>();
		state.scheduler->pushTask(core::task::Task(
				[surface, job]() -> void {
					*surface = component::buildPlanetSurface(job.graph, job.seed, job.resolution, job.settings, {},
															 job.distinctSides, job.referenceResolution);
				},
				[iState, surface, uuid = job.uuid, key = job.key]() -> void {
					if (!iState->cancelled)
						finishPlanet(*iState, uuid, *surface, key);
				},
				[iState](const std::exception_ptr&) -> void {
					if (!iState->cancelled)
						++iState->planetsBuilt;
				}));
	}
}

void ScenePreload::loadMeshes(const shared<State>& iState) {
	auto* const context = iState->scene->getEngineContext();
	if (iState->scheduler == nullptr || context == nullptr)
		return;
	std::set<std::filesystem::path> paths;
	for (const auto [entity, mesh]: iState->scene->view<const component::MeshRenderer>().each())
		paths.insert(mesh.meshPath);
	for (const auto [entity, planet]: iState->scene->view<const component::Planet>().each())
		for (const auto& rule: planet.settings.scatter) paths.insert(rule.mesh);
	std::erase_if(paths, [context](const std::filesystem::path& iPath) -> bool {
		return !data::geometry::MeshLoader::isMeshAsset(iPath) || context->getMeshCache().find(iPath) != nullptr;
	});
	iState->meshCount = paths.size();
	for (const auto& path: paths) {
		auto prepared = mkShared<shared<const renderer::MeshCache::Prepared>>();
		iState->scheduler->pushTask(
				core::task::Task([prepared, path]() -> void { *prepared = renderer::MeshCache::prepare(path); },
								 [iState, prepared, path, context]() -> void {
									 if (iState->cancelled)
										 return;
									 ++iState->meshesRead;
									 context->getMeshCache().adopt(path, *prepared);
								 },
								 [iState](const std::exception_ptr&) -> void { ++iState->meshesRead; }));
	}
}

void ScenePreload::stepWarmUp(renderer::Renderer& ioRenderer, const math::vec2ui& iSize) {
	if (getStage() != Stage::Warming || iSize.x() == 0 || iSize.y() == 0)
		return;
	auto& state = *mp_state;
	auto& device = ioRenderer.getDevice();
	if (device.getPendingPipelineCount() > 0)
		return;
	if (!state.stack)
		state.stack.emplace(m_stackFactory(state.scene->getEnabledRenderers()));
	if (!state.target || state.target->getSpecification().size != iSize) {
		using Attachment = renderer::gpu::AttachmentSpecification;
		state.target = renderer::gpu::Framebuffer::create(
				device,
				{.size = iSize,
				 .attachments = {{.format = Attachment::Format::Surface, .tiling = Attachment::Tiling::Optimal},
								 {.format = Attachment::Format::RedInteger, .tiling = Attachment::Tiling::Optimal},
								 {.format = Attachment::Format::Depth32F, .tiling = Attachment::Tiling::Optimal}},
				 .samples = 1,
				 .swapChainTarget = false,
				 .debugName = "scene_warm_up"});
	}
	ioRenderer.swapRenderStack(*state.stack);
	device.setPipelineScheduler(state.scheduler);
	const bool made = state.scene->warmUp(*state.target);
	device.setPipelineScheduler(nullptr);
	ioRenderer.swapRenderStack(*state.stack);
	// Draws waiting for the ground of a planet do not count: it takes the workers seconds, not draws.
	if (made)
		++state.warmDraws;
	// A draw that found everything may be the first to reach what the last one skipped: two in a row are needed.
	const bool settled = made && device.getPendingPipelineCount() == 0;
	if (!state.warmingSince)
		state.warmingSince = std::chrono::steady_clock::now();
	state.warm = (settled && state.settled) || state.warmDraws >= g_maxWarmDraws ||
				 std::chrono::steady_clock::now() - *state.warmingSince > g_maxWarmTime;
	state.settled = settled;
	if (state.warm)
		state.target.reset();
}

ScenePreload::ScenePreload() = default;

ScenePreload::~ScenePreload() { cancel(); }

auto ScenePreload::levelKey(const std::string& iLevelName) -> std::string {
	return LevelTransition::resolveLevelName(data::assets::toAssetPath(iLevelName));
}

auto ScenePreload::start(const std::string& iLevelName, core::task::Scheduler* iScheduler) -> bool {
	if (iLevelName.empty()) {
		OWL_CORE_WARN("ScenePreload: No level given, nothing preloaded.")
		return false;
	}
	const auto key = levelKey(iLevelName);
	if (mp_state && mp_state->levelName == key && mp_state->stage != Stage::Failed)
		return true;
	cancel();
	auto state = mkShared<State>();
	state->levelName = key;
	state->scheduler = iScheduler;
	mp_state = state;
	OWL_CORE_DEBUG("ScenePreload: Preloading '{}'.", key)
	auto searchRoots = LevelTransition::getSearchRoots();
	if (iScheduler == nullptr) {
		readAndParse(*state, searchRoots);
		build(state);
		return true;
	}
	iScheduler->pushTask(
			core::task::Task([state, roots = std::move(searchRoots)]() -> void { readAndParse(*state, roots); },
							 [state]() -> void {
								 if (!state->cancelled)
									 build(state);
							 },
							 [state](const std::exception_ptr&) -> void {
								 if (state->cancelled)
									 return;
								 OWL_CORE_ERROR("ScenePreload: Reading level '{}' failed.", state->levelName)
								 state->stage = Stage::Failed;
							 }));
	return true;
}

auto ScenePreload::getStage() const -> Stage {
	if (!mp_state)
		return Stage::Idle;
	auto& state = *mp_state;
	if (state.stage == Stage::Building && state.planetsBuilt >= state.planetCount &&
		state.meshesRead >= state.meshCount && state.scene && countTextures(*state.scene).first == 0)
		state.stage = Stage::Warming;
	if (state.stage == Stage::Warming && (state.warm || !m_stackFactory)) {
		state.stage = Stage::Ready;
		OWL_CORE_DEBUG(
				"ScenePreload: Level '{}' ready in {:.1f} ms.", state.sourceName,
				std::chrono::duration<double, std::milli>{std::chrono::steady_clock::now() - state.started}.count())
	}
	return state.stage;
}

auto ScenePreload::getProgress() const -> float {
	switch (getStage()) {
		case Stage::Idle:
		case Stage::Failed:
		case Stage::Reading:
			return 0.f;
		case Stage::Ready:
			return 1.f;
		case Stage::Warming:
			return 0.9f;
		case Stage::Building:
			break;
	}
	const auto& state = *mp_state;
	// Reading and parsing count for half, the resources share the rest up to the warm-up.
	const auto [pending, total] = countTextures(*state.scene);
	const size_t steps = state.planetCount + state.meshCount + total;
	if (steps == 0)
		return 0.5f;
	const size_t done = std::min(state.planetsBuilt, state.planetCount) + state.meshesRead + (total - pending);
	return 0.5f + 0.4f * std::min(1.f, static_cast<float>(done) / static_cast<float>(steps));
}

auto ScenePreload::isOf(const std::string& iLevelName) const -> bool {
	return mp_state && !iLevelName.empty() && mp_state->levelName == levelKey(iLevelName);
}

auto ScenePreload::getLevelName() const -> const std::string& {
	static const std::string s_none;
	return mp_state ? mp_state->levelName : s_none;
}

auto ScenePreload::getSourceName() const -> const std::string& {
	static const std::string s_none;
	return mp_state ? mp_state->sourceName : s_none;
}

auto ScenePreload::take() -> shared<Scene> {
	if (!isReady())
		return nullptr;
	auto level = std::move(mp_state->scene);
	mp_state.reset();
	return level;
}

void ScenePreload::cancel() noexcept {
	if (!mp_state)
		return;
	mp_state->cancelled = true;
	mp_state.reset();
}

}// namespace owl::scene
