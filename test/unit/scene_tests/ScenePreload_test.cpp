/**
 * @file ScenePreload_test.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "DummyApp.h"
#include "testHelper.h"

#include <app/Application.h>
#include <app/EngineContext.h>
#include <core/Timestep.h>
#include <renderer/RenderStack.h>
#include <renderer/Renderer.h>
#include <scene/Entity.h>
#include <scene/GameState.h>
#include <scene/LevelLoader.h>
#include <scene/Scene.h>
#include <scene/ScenePreload.h>
#include <scene/SceneSerializer.h>
#include <scene/ScreenTransition.h>
#include <scene/component/Planet.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <thread>
#include <tuple>

using namespace owl;
using namespace owl::scene;

namespace {

auto hasEntity(const Scene& iScene, const std::string& iName) -> bool {
	return std::ranges::any_of(iScene.getAllEntities(),
							   [&iName](const Entity& iEntity) -> bool { return iEntity.getName() == iName; });
}

class ScenePreloadTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		m_dir = std::filesystem::temp_directory_path() / "owl_scene_preload";
		std::filesystem::create_directories(m_dir / "scenes");
		std::filesystem::create_directories(m_dir / "pcg");
		std::filesystem::copy_file(test::getTestAssetsPath("render_tests") / "pcg" / "render_planet_heights.owlpcg",
								   m_dir / "pcg" / "heights.owlpcg", std::filesystem::copy_options::overwrite_existing);
		const auto level = mkShared<Scene>();
		level->createEntity("Arrival");
		auto& planet = level->createEntity("World").addComponent<component::Planet>();
		planet.graph = "pcg/heights.owlpcg";
		planet.heightResolution = 64;
		planet.seed = 7;
		ASSERT_TRUE(SceneSerializer(level).serialize(m_dir / "scenes" / "next.owl"));
		mp_app = test::makeDummyApp("scenePreload");
		mp_app->addAssetDirectory({.title = "levels", .assetsPath = m_dir});
	}

	void TearDown() override {
		app::Application::invalidate();
		mp_app.reset();
		std::filesystem::remove_all(m_dir);
		core::Log::invalidate();
	}

	// Frames of the application's scheduler until the preload leaves its loading stages, as the game loop runs them.
	[[nodiscard]] auto runFrames(const ScenePreload& iPreload) const -> uint32_t {
		uint32_t frames = 0;
		const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds{30};
		while ((iPreload.getStage() == ScenePreload::Stage::Reading ||
				iPreload.getStage() == ScenePreload::Stage::Building) &&
			   std::chrono::steady_clock::now() < limit) {
			mp_app->getTaskScheduler().frame(core::Timestep{});
			++frames;
		}
		return frames;
	}

	std::filesystem::path m_dir;
	shared<app::Application> mp_app;
};

}// namespace

TEST_F(ScenePreloadTest, PreloadsOnTheWorkersFrameAfterFrame) {
	ScenePreload preload;
	EXPECT_EQ(preload.getStage(), ScenePreload::Stage::Idle);
	EXPECT_FLOAT_EQ(preload.getProgress(), 0.f);
	EXPECT_EQ(preload.take(), nullptr);
	ASSERT_TRUE(preload.start("next", &mp_app->getTaskScheduler()));
	EXPECT_TRUE(preload.isOf("next.owl"));
	EXPECT_TRUE(preload.isOf("next"));
	EXPECT_FALSE(preload.isOf("other"));
	EXPECT_EQ(preload.getLevelName(), "next.owl");
	EXPECT_FALSE(preload.isReady());
	EXPECT_GE(runFrames(preload), 1u);
	ASSERT_TRUE(preload.isReady());
	EXPECT_FLOAT_EQ(preload.getProgress(), 1.f);
	EXPECT_NE(preload.getSourceName().find("next.owl"), std::string::npos);
	const auto level = preload.take();
	ASSERT_NE(level, nullptr);
	EXPECT_EQ(preload.getStage(), ScenePreload::Stage::Idle);
	EXPECT_TRUE(hasEntity(*level, "Arrival"));
	// The height map was built by its worker: the planet finds its surface ready.
	for (auto [entity, planet]: level->view<component::Planet>().each()) {
		ASSERT_NE(planet.m_runtime.surface, nullptr);
		EXPECT_EQ(planet.m_runtime.surfaceKey, planet.getSurfaceKey());
		EXPECT_FALSE(planet.m_runtime.surface->getHeights().values.empty());
		EXPECT_EQ(planet.getSurface(), planet.m_runtime.surface);
	}
}

TEST_F(ScenePreloadTest, WithoutSchedulerEveryStepRunsAtOnce) {
	ScenePreload preload;
	EXPECT_FALSE(preload.start("", nullptr));
	ASSERT_TRUE(preload.start("scenes/next", nullptr));
	EXPECT_TRUE(preload.isReady());
	// The same level again keeps the preload.
	EXPECT_TRUE(preload.start("scenes/next.owl", nullptr));
	EXPECT_TRUE(preload.isReady());
	EXPECT_NE(preload.take(), nullptr);
}

TEST_F(ScenePreloadTest, AWarmedLevelIsReadyOnceDrawnOffScreen) {
	auto& renderer = mp_app->getEngineContext().getRenderer();
	const auto shownLayers = renderer.getRenderStack().getLayers().size();
	uint32_t stacksMade = 0;
	ScenePreload preload;
	preload.setWarmUp([&stacksMade](const renderer::EnabledRenderersConfig& iScene) -> renderer::RenderStack {
		++stacksMade;
		return renderer::RenderStack::buildFromConfig(renderer::RendererStackConfig::makeDefault(), iScene);
	});
	ASSERT_TRUE(preload.start("scenes/next", &mp_app->getTaskScheduler()));
	preload.stepWarmUp(renderer, {64, 64});
	EXPECT_EQ(stacksMade, 0u);
	std::ignore = runFrames(preload);
	ASSERT_EQ(preload.getStage(), ScenePreload::Stage::Warming);
	EXPECT_FALSE(preload.isReady());
	EXPECT_LT(preload.getProgress(), 1.f);
	for (uint32_t frame = 0; frame < 20 && !preload.isReady(); ++frame) preload.stepWarmUp(renderer, {64, 64});
	EXPECT_TRUE(preload.isReady());
	EXPECT_EQ(stacksMade, 1u);
	EXPECT_EQ(renderer.getRenderStack().getLayers().size(), shownLayers);
	const auto level = preload.take();
	ASSERT_TRUE(level);
	EXPECT_EQ(level->status, Scene::Status::Editing);
}

TEST_F(ScenePreloadTest, ProgressNeverDecreasesAndEndsAtOne) {
	auto& renderer = mp_app->getEngineContext().getRenderer();
	ScenePreload preload;
	preload.setWarmUp([](const renderer::EnabledRenderersConfig& iScene) -> renderer::RenderStack {
		return renderer::RenderStack::buildFromConfig(renderer::RendererStackConfig::makeDefault(), iScene);
	});
	ASSERT_TRUE(preload.start("scenes/next", &mp_app->getTaskScheduler()));
	float last = 0.f;
	const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds{30};
	while (!preload.isReady() && std::chrono::steady_clock::now() < limit) {
		mp_app->getTaskScheduler().frame(core::Timestep{});
		preload.stepWarmUp(renderer, {64, 64});
		const float progress = preload.getProgress();
		EXPECT_GE(progress, last);
		EXPECT_LE(progress, 1.f);
		last = progress;
	}
	ASSERT_TRUE(preload.isReady());
	EXPECT_FLOAT_EQ(preload.getProgress(), 1.f);
}

TEST_F(ScenePreloadTest, ASecondLoadOfALevelUsesItsRecordedTimes) {
	ScenePreload preload;
	ASSERT_TRUE(preload.start("scenes/next", &mp_app->getTaskScheduler()));
	// A first load has fixed shares: the file is read, so nothing is shown yet.
	EXPECT_FLOAT_EQ(preload.getProgress(), 0.f);
	std::ignore = runFrames(preload);
	ASSERT_TRUE(preload.isReady());
	std::ignore = preload.take();
	ASSERT_TRUE(preload.start("scenes/next", &mp_app->getTaskScheduler()));
	// No frame runs: the reading stays on, and its time of the last load is known, so its share is shown.
	std::this_thread::sleep_for(std::chrono::milliseconds{20});
	ASSERT_EQ(preload.getStage(), ScenePreload::Stage::Reading);
	EXPECT_GT(preload.getProgress(), 0.f);
	EXPECT_LT(preload.getProgress(), 1.f);
}

TEST_F(ScenePreloadTest, AMissingLevelFails) {
	ScenePreload preload;
	ASSERT_TRUE(preload.start("nowhere", &mp_app->getTaskScheduler()));
	std::ignore = runFrames(preload);
	EXPECT_EQ(preload.getStage(), ScenePreload::Stage::Failed);
	EXPECT_FLOAT_EQ(preload.getProgress(), 0.f);
	EXPECT_EQ(preload.take(), nullptr);
	preload.cancel();
	EXPECT_EQ(preload.getStage(), ScenePreload::Stage::Idle);
}

TEST_F(ScenePreloadTest, ACancelledPreloadIsNeverBuilt) {
	ScenePreload preload;
	ASSERT_TRUE(preload.start("next", &mp_app->getTaskScheduler()));
	preload.cancel();
	mp_app->getTaskScheduler().waitEmptyQueue();
	mp_app->getTaskScheduler().frame(core::Timestep{});
	EXPECT_EQ(preload.getStage(), ScenePreload::Stage::Idle);
	EXPECT_EQ(preload.take(), nullptr);
}

TEST_F(ScenePreloadTest, TheLevelLoaderTakesThePreloadedLevel) {
	app::EngineContext context;
	Scene current;
	current.setEngineContext(&context);
	current.getGameState().set("coins", int64_t{5});
	auto& preload = context.getScenePreload();
	ASSERT_TRUE(preload.start("next", &mp_app->getTaskScheduler()));
	current.teleportRequest = {.pending = true,
							   .levelName = "next",
							   .targetName = "Arrival",
							   .initialVelocity = {0.f, 0.f},
							   .rotationDelta = 0.f,
							   .applyMods = false};
	LevelLoader loader;
	ASSERT_TRUE(loader.start(current));
	// The loader waits for the preload, it never reads the level a second time.
	EXPECT_FALSE(loader.poll(current).has_value());
	EXPECT_TRUE(loader.isLoading());
	std::ignore = runFrames(preload);
	ASSERT_TRUE(preload.isReady());
	const auto result = loader.poll(current);
	ASSERT_TRUE(result.has_value());
	ASSERT_NE(result->scene, nullptr);
	EXPECT_TRUE(hasEntity(*result->scene, "Arrival"));
	EXPECT_EQ(result->targetName, "Arrival");
	EXPECT_EQ(result->scene->getGameState().get("coins"), std::optional<GameState::Value>{int64_t{5}});
	EXPECT_EQ(preload.getStage(), ScenePreload::Stage::Idle);
}

TEST_F(ScenePreloadTest, ALoadOfAnotherLevelReplacesThePreload) {
	app::EngineContext context;
	Scene current;
	current.setEngineContext(&context);
	ASSERT_TRUE(context.getScenePreload().start("next", nullptr));
	current.teleportRequest.pending = true;
	current.teleportRequest.levelName = "nowhere";
	LevelLoader loader;
	ASSERT_TRUE(loader.start(current));
	mp_app->getTaskScheduler().waitEmptyQueue();
	const auto result = loader.poll(current);
	ASSERT_TRUE(result.has_value());
	EXPECT_EQ(result->scene, nullptr);
	EXPECT_FALSE(context.getScenePreload().isOf("next"));
}

TEST(ScenePreloadTransition, TheLoadingPhaseWaitsForThePendingLoad) {
	ScreenTransition transition;
	transition.requestSceneLoad({.scenePath = "next",
								 .outType = ScreenTransition::Type::FadeOut,
								 .outDuration = 0.1f,
								 .inType = ScreenTransition::Type::FadeIn,
								 .inDuration = 0.1f,
								 .minHoldDuration = 0.f,
								 .color = {0.f, 0.f, 0.f, 1.f},
								 .loadingScreen = {}});
	transition.update(0.2f);
	ASSERT_EQ(transition.getPhase(), ScreenTransition::Phase::Loading);
	ASSERT_TRUE(transition.pendingLoadPath().has_value());
	transition.setLoadPending(true);
	EXPECT_TRUE(transition.isLoadPending());
	for (int frame = 0; frame < 10; ++frame) transition.update(0.1f);
	EXPECT_EQ(transition.getPhase(), ScreenTransition::Phase::Loading);
	transition.setLoadPending(false);
	transition.update(0.1f);
	EXPECT_EQ(transition.getPhase(), ScreenTransition::Phase::InAnim);
	transition.reset();
	EXPECT_FALSE(transition.isLoadPending());
}

TEST(PlanetSurfaceAdoption, AStaleSurfaceIsLeftOut) {
	component::Planet planet;
	planet.heightResolution = 32;
	const auto key = planet.getSurfaceKey();
	const auto surface =
			component::buildPlanetSurface(planet.graph, planet.seed, planet.heightResolution, planet.settings);
	ASSERT_NE(surface, nullptr);
	EXPECT_FALSE(planet.adoptSurface(nullptr, key));
	EXPECT_FALSE(planet.adoptSurface(surface, key + "x"));
	planet.seed = 3;
	EXPECT_FALSE(planet.adoptSurface(surface, key));
	planet.seed = 0;
	EXPECT_TRUE(planet.adoptSurface(surface, key));
	EXPECT_EQ(planet.getSurface(), surface);
}
