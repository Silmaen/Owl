/**
 * @file LevelLoader_test.cpp
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <app/Application.h>
#include <scene/GameState.h>
#include <scene/LevelLoader.h>
#include <scene/Scene.h>
#include <scene/SceneSerializer.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

using namespace owl;
using namespace owl::scene;

namespace {

auto hasEntity(const Scene& iScene, const std::string& iName) -> bool {
	return std::ranges::any_of(iScene.getAllEntities(),
							   [&iName](const Entity& iEntity) -> bool { return iEntity.getName() == iName; });
}

class LevelLoaderTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		m_dir = std::filesystem::temp_directory_path() / "owl_level_loader";
		std::filesystem::create_directories(m_dir / "scenes");
		const auto level = mkShared<Scene>();
		level->createEntity("Arrival");
		ASSERT_TRUE(SceneSerializer(level).serialize(m_dir / "scenes" / "next.owl"));
		mp_app = mkShared<app::Application>(app::AppParams{.args = nullptr,
														   .frameLogFrequency = 0,
														   .name = "levelLoader",
														   .assetsPattern = "",
														   .icon = "",
														   .width = 0,
														   .height = 0,
														   .argCount = 0,
														   .renderer = renderer::gpu::RenderAPI::Type::Null,
														   .hasGui = false,
														   .useDebugging = false,
														   .isDummy = true});
		mp_app->addAssetDirectory({.title = "levels", .assetsPath = m_dir});
	}

	void TearDown() override {
		app::Application::invalidate();
		mp_app.reset();
		std::filesystem::remove_all(m_dir);
		core::Log::invalidate();
	}

	// Run the worker of the load in flight, as a frame of the application does.
	void finishWorkers() const { mp_app->getTaskScheduler().waitEmptyQueue(); }

	std::filesystem::path m_dir;
	shared<app::Application> mp_app;
};

}// namespace

TEST_F(LevelLoaderTest, LoadsTheRequestedLevelOnAWorker) {
	Scene current;
	current.getGameState().set("coins", int64_t{3});
	LevelLoader loader;
	EXPECT_FALSE(loader.start(current));
	EXPECT_FALSE(loader.poll(current).has_value());
	current.teleportRequest = {.pending = true,
							   .levelName = "next",
							   .targetName = "Arrival",
							   .initialVelocity = {1.f, 2.f},
							   .rotationDelta = 0.f,
							   .applyMods = false};
	ASSERT_TRUE(loader.start(current));
	EXPECT_FALSE(current.teleportRequest.pending);
	EXPECT_TRUE(loader.isLoading());
	current.teleportRequest.pending = true;
	EXPECT_FALSE(loader.start(current));
	finishWorkers();
	const auto result = loader.poll(current);
	ASSERT_TRUE(result.has_value());
	EXPECT_FALSE(loader.isLoading());
	ASSERT_NE(result->scene, nullptr);
	EXPECT_TRUE(hasEntity(*result->scene, "Arrival"));
	EXPECT_EQ(result->targetName, "Arrival");
	EXPECT_EQ(result->velocity, (math::vec2f{1.f, 2.f}));
	EXPECT_NE(result->sourceName.find("next.owl"), std::string::npos);
	EXPECT_EQ(result->scene->getGameState().get("coins"), std::optional<GameState::Value>{int64_t{3}});
}

TEST_F(LevelLoaderTest, MissingLevelGivesAnEmptyResult) {
	Scene current;
	current.teleportRequest.pending = true;
	current.teleportRequest.levelName = "nowhere";
	LevelLoader loader;
	ASSERT_TRUE(loader.start(current));
	finishWorkers();
	const auto result = loader.poll(current);
	ASSERT_TRUE(result.has_value());
	EXPECT_EQ(result->scene, nullptr);
}

TEST_F(LevelLoaderTest, ACancelledLoadIsNeverBuilt) {
	Scene current;
	current.teleportRequest.pending = true;
	current.teleportRequest.levelName = "next";
	LevelLoader loader;
	ASSERT_TRUE(loader.start(current));
	loader.cancel();
	EXPECT_FALSE(loader.isLoading());
	finishWorkers();
	EXPECT_FALSE(loader.poll(current).has_value());
}

TEST_F(LevelLoaderTest, ModsWithoutALevelReloadTheCurrentOne) {
	Scene current;
	current.teleportRequest.pending = true;
	current.teleportRequest.applyMods = true;
	LevelLoader loader;
	ASSERT_TRUE(loader.start(current, "scenes/next.owl"));
	finishWorkers();
	const auto result = loader.poll(current);
	ASSERT_TRUE(result.has_value());
	ASSERT_NE(result->scene, nullptr);
	EXPECT_TRUE(hasEntity(*result->scene, "Arrival"));
}

TEST(LevelLoaderNoApplication, LoadsInPlace) {
	core::Log::init(core::Log::Level::Off);
	Scene current;
	current.teleportRequest.pending = true;
	current.teleportRequest.levelName = "absent";
	LevelLoader loader;
	ASSERT_TRUE(loader.start(current));
	const auto result = loader.poll(current);
	ASSERT_TRUE(result.has_value());
	EXPECT_EQ(result->scene, nullptr);
	core::Log::invalidate();
}
