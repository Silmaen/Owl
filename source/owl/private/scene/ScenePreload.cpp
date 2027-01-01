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
#include <array>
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
	// When each stage ended: the file is parsed, the resources are built, the level is ready.
	std::chrono::steady_clock::time_point readEnd{};
	std::chrono::steady_clock::time_point buildEnd{};
	std::chrono::steady_clock::time_point warmEnd{};
	// Pipelines still pending at the last warm-up step, and the most seen; none sampled before the first step.
	size_t pendingPipelines = 0;
	size_t maxPendingPipelines = 0;
	bool pipelinesSampled = false;
	// Largest progress returned since `start`.
	float progress = 0.f;
};

namespace {

// Off screen draws a level may take: a scene that never settles is still switched to.
constexpr uint32_t g_maxWarmDraws = 16;

// Longest warm-up, whatever the workers still make.
constexpr std::chrono::seconds g_maxWarmTime{30};

using Clock = std::chrono::steady_clock;

// Stage times and shares, in the order Reading, Building, Warming.
using StageTimes = std::array<Clock::duration, 3>;
using StageShares = std::array<float, 3>;

// Longest share of a running stage that its time reaches before it ends.
constexpr float g_maxTimedFraction = 0.95f;

// Weights of a planet, a mesh and a texture in the Building stage.
constexpr std::array<float, 3> g_buildWeights{20.f, 4.f, 1.f};

// Part of the Warming stage given to the pipelines still pending, the rest to the draws.
constexpr float g_pipelineWarmShare = 0.8f;

// Shares of a first load: the Building stage takes the Warming share when there is no warm-up.
auto firstLoadShares(const bool iWarmUp) -> StageShares {
	return iWarmUp ? StageShares{0.1f, 0.6f, 0.3f} : StageShares{0.1f, 0.9f, 0.f};
}

// Shares of the stages by their times in the last complete load, the first load's ones when there is none.
auto sharesOf(const StageTimes& iTimes, const bool iWarmUp) -> StageShares {
	const auto total = iTimes[0] + iTimes[1] + iTimes[2];
	if (total <= Clock::duration::zero())
		return firstLoadShares(iWarmUp);
	StageShares shares{};
	for (size_t i = 0; i < shares.size(); ++i)
		shares[i] = static_cast<float>(static_cast<double>(iTimes[i].count()) / static_cast<double>(total.count()));
	return shares;
}

// Share of a stage done by its time: the time spent over the last one, kept below its maximum until it ends.
auto timedFraction(const Clock::duration iElapsed, const Clock::duration iLast) -> float {
	if (iLast <= Clock::duration::zero())
		return 0.f;
	const auto ratio = static_cast<double>(iElapsed.count()) / static_cast<double>(iLast.count());
	return std::clamp(static_cast<float>(ratio), 0.f, g_maxTimedFraction);
}

// Share of the Building work done, planets, meshes and textures weighted; the whole when there is no work.
auto buildFraction(const std::array<size_t, 3>& iDone, const std::array<size_t, 3>& iTotal) -> float {
	double done = 0.0;
	double total = 0.0;
	for (size_t i = 0; i < g_buildWeights.size(); ++i) {
		done += static_cast<double>(g_buildWeights[i]) * static_cast<double>(iDone[i]);
		total += static_cast<double>(g_buildWeights[i]) * static_cast<double>(iTotal[i]);
	}
	return total > 0.0 ? static_cast<float>(done / total) : 1.f;
}

// Share of the Warming stage done: the pipelines no longer pending against the most seen, then the draws made.
auto warmFraction(const bool iSampled, const size_t iPending, const size_t iMaxPending, const uint32_t iDraws)
		-> float {
	float pipelines = 0.f;
	if (iSampled)
		pipelines = iMaxPending == 0 ? 1.f : 1.f - static_cast<float>(iPending) / static_cast<float>(iMaxPending);
	const float draws = std::min(1.f, static_cast<float>(iDraws) / static_cast<float>(g_maxWarmDraws));
	return g_pipelineWarmShare * pipelines + (1.f - g_pipelineWarmShare) * draws;
}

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
	state.readEnd = std::chrono::steady_clock::now();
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
	state.pendingPipelines = device.getPendingPipelineCount();
	state.maxPendingPipelines = std::max(state.maxPendingPipelines, state.pendingPipelines);
	state.pipelinesSampled = true;
	if (state.pendingPipelines > 0)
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
	const auto now = Clock::now();
	if (state.stage == Stage::Building && state.planetsBuilt >= state.planetCount &&
		state.meshesRead >= state.meshCount && state.scene && countTextures(*state.scene).first == 0) {
		state.stage = Stage::Warming;
		state.buildEnd = now;
	}
	if (state.stage == Stage::Warming && (state.warm || !m_stackFactory)) {
		state.stage = Stage::Ready;
		state.warmEnd = now;
		m_history[state.levelName] = {.reading = state.readEnd - state.started,
									  .building = state.buildEnd - state.readEnd,
									  .warming = state.warmEnd - state.buildEnd};
		OWL_CORE_DEBUG("ScenePreload: Level '{}' ready in {:.1f} ms.", state.sourceName,
					   std::chrono::duration<double, std::milli>{now - state.started}.count())
	}
	return state.stage;
}

auto ScenePreload::getProgress() const -> float {
	const auto stage = getStage();
	if (stage == Stage::Idle || stage == Stage::Failed)
		return 0.f;
	auto& state = *mp_state;
	if (stage == Stage::Ready) {
		state.progress = 1.f;
		return state.progress;
	}
	const bool warmUp = static_cast<bool>(m_stackFactory);
	const auto history = m_history.find(state.levelName);
	StageTimes last{};
	if (history != m_history.end())
		last = {history->second.reading, history->second.building, history->second.warming};
	const bool timed = std::ranges::any_of(
			last, [](const Clock::duration iTime) -> bool { return iTime > Clock::duration::zero(); });
	const auto shares = sharesOf(last, warmUp);
	const auto now = Clock::now();
	size_t current = 0;
	float inner = 0.f;
	switch (stage) {
		case Stage::Reading:
			inner = timed ? timedFraction(now - state.started, last[0]) : 0.f;
			break;
		case Stage::Building:
			{
				current = 1;
				const auto [pending, textures] = countTextures(*state.scene);
				inner = timed ? timedFraction(now - state.readEnd, last[1])
							  : buildFraction({std::min(state.planetsBuilt, state.planetCount),
											   std::min(state.meshesRead, state.meshCount), textures - pending},
											  {state.planetCount, state.meshCount, textures});
			}
			break;
		case Stage::Warming:
			current = 2;
			inner = timed ? timedFraction(now - state.buildEnd, last[2])
						  : warmFraction(state.pipelinesSampled, state.pendingPipelines, state.maxPendingPipelines,
										 state.warmDraws);
			break;
		case Stage::Idle:
		case Stage::Ready:
		case Stage::Failed:
			break;
	}
	float progress = 0.f;
	for (size_t i = 0; i < shares.size(); ++i) {
		if (i < current)
			progress += shares[i];
		else if (i == current)
			progress += shares[i] * inner;
	}
	state.progress = std::max(state.progress, progress);
	return state.progress;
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
