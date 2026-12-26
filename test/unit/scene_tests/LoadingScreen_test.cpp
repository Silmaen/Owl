/**
 * @file LoadingScreen_test.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <app/Application.h>
#include <core/Timestep.h>
#include <scene/Entity.h>
#include <scene/LoadingScreen.h>
#include <scene/Scene.h>
#include <scene/SceneSerializer.h>
#include <scene/ScreenTransition.h>
#include <scene/component/components.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

using namespace owl;
using namespace owl::scene;

namespace {

constexpr math::vec2ui g_viewport{640u, 360u};

class LoadingScreenTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		m_dir = std::filesystem::temp_directory_path() / "owl_loading_screen";
		std::filesystem::create_directories(m_dir / "huds");
		const auto hud = mkShared<Scene>();
		auto canvas = hud->createEntity("LoadingCanvas");
		canvas.addComponent<component::Canvas>();
		auto bar = hud->createEntity("LoadingBar");
		bar.addComponent<component::UiRect>().size = {200.f, 20.f};
		bar.addComponent<component::UiProgressBar>();
		hud->setParent(bar, canvas);
		ASSERT_TRUE(SceneSerializer(hud, DocumentKind::Hud).serialize(m_dir / "huds" / "loading.owlhud"));
		mp_app = mkShared<app::Application>(app::AppParams{.args = nullptr,
														   .frameLogFrequency = 0,
														   .name = "loadingScreen",
														   .assetsPattern = "",
														   .icon = "",
														   .width = 0,
														   .height = 0,
														   .argCount = 0,
														   .renderer = renderer::gpu::RenderAPI::Type::Null,
														   .hasGui = false,
														   .useDebugging = false,
														   .isDummy = true});
		mp_app->addAssetDirectory({.title = "screens", .assetsPath = m_dir});
	}

	void TearDown() override {
		app::Application::invalidate();
		mp_app.reset();
		std::filesystem::remove_all(m_dir);
		core::Log::invalidate();
	}

	// A transition in its `Loading` phase, naming a loading screen.
	static void enterLoading(ScreenTransition& ioTransition, const std::string& iScreen) {
		ioTransition.requestSceneLoad({.scenePath = "next",
									   .outType = ScreenTransition::Type::FadeOut,
									   .outDuration = 0.1f,
									   .inType = ScreenTransition::Type::FadeIn,
									   .inDuration = 0.1f,
									   .minHoldDuration = 0.f,
									   .color = {0.f, 0.f, 0.f, 1.f},
									   .loadingScreen = iScreen});
		ioTransition.update(0.2f);
		ASSERT_EQ(ioTransition.getPhase(), ScreenTransition::Phase::Loading);
		ASSERT_TRUE(ioTransition.pendingLoadPath().has_value());
	}

	std::filesystem::path m_dir;
	shared<app::Application> mp_app;
};

}// namespace

TEST_F(LoadingScreenTest, AHudIsShownWhileTheTransitionLoads) {
	ScreenTransition transition;
	LoadingScreen screen;
	screen.update(transition, core::Timestep{}, g_viewport);
	EXPECT_FALSE(screen.isActive());
	enterLoading(transition, "huds/loading.owlhud");
	EXPECT_EQ(transition.getLoadingScreen(), "huds/loading.owlhud");
	screen.update(transition, core::Timestep{}, g_viewport);
	ASSERT_TRUE(screen.isActive());
	EXPECT_TRUE(transition.isLoadingScreenActive());
	const auto& shown = screen.getScene();
	ASSERT_NE(shown, nullptr);
	EXPECT_EQ(shown->status, Scene::Status::Playing);
	EXPECT_FALSE(shown->isDrawingTransition());
	EXPECT_EQ(shown->view<component::UiProgressBar>().size(), 1u);
	// The same screen keeps running frame after frame.
	screen.update(transition, core::Timestep{}, g_viewport);
	EXPECT_EQ(screen.getScene(), shown);
	// The transition leaves its loading phase: the screen stops.
	transition.setLoadPending(false);
	transition.update(0.05f);
	ASSERT_EQ(transition.getPhase(), ScreenTransition::Phase::InAnim);
	screen.update(transition, core::Timestep{}, g_viewport);
	EXPECT_FALSE(screen.isActive());
	EXPECT_FALSE(transition.isLoadingScreenActive());
}

TEST_F(LoadingScreenTest, AMissingScreenKeepsThePlainCover) {
	ScreenTransition transition;
	LoadingScreen screen;
	enterLoading(transition, "huds/nowhere.owlhud");
	screen.update(transition, core::Timestep{}, g_viewport);
	EXPECT_FALSE(screen.isActive());
	EXPECT_FALSE(transition.isLoadingScreenActive());
	EXPECT_EQ(LoadingScreen::load("huds/nowhere.owlhud"), nullptr);
}

TEST_F(LoadingScreenTest, StopEndsTheScreenAtOnce) {
	ScreenTransition transition;
	LoadingScreen screen;
	enterLoading(transition, "huds/loading.owlhud");
	screen.update(transition, core::Timestep{}, g_viewport);
	ASSERT_TRUE(screen.isActive());
	screen.stop();
	EXPECT_FALSE(screen.isActive());
	screen.stop();
}

TEST_F(LoadingScreenTest, TheLoadingScreenOfASceneRoundTrips) {
	const auto original = mkShared<Scene>();
	EXPECT_TRUE(original->getLoadingScreen().empty());
	EXPECT_TRUE(original->isDrawingTransition());
	original->setLoadingScreen("huds/loading.owlhud");
	const auto text = SceneSerializer(original).serializeToString();
	EXPECT_NE(text.find("LoadingScreen"), std::string::npos);
	const auto loaded = mkShared<Scene>();
	ASSERT_TRUE(SceneSerializer(loaded).deserializeFromBuffer(std::vector<uint8_t>{text.begin(), text.end()},
															  "round_trip"));
	EXPECT_EQ(loaded->getLoadingScreen(), "huds/loading.owlhud");
	EXPECT_EQ(Scene::copy(original)->getLoadingScreen(), "huds/loading.owlhud");
	const auto plain = SceneSerializer(mkShared<Scene>()).serializeToString();
	EXPECT_EQ(plain.find("LoadingScreen"), std::string::npos);
}

TEST_F(LoadingScreenTest, AnAbsoluteHudPathIsWrittenRelativeToItsAssetDirectory) {
	const auto original = mkShared<Scene>();
	original->setHudPath((m_dir / "huds" / "loading.owlhud").string());
	const auto text = SceneSerializer(original).serializeToString();
	EXPECT_NE(text.find("Hud: huds/loading.owlhud"), std::string::npos) << text;
	EXPECT_EQ(text.find(m_dir.string()), std::string::npos) << text;
}
