/**
 * @file SettingsManager_test.cpp
 * @author Silmaen
 * @date 14/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <app/Application.h>
#include <app/EngineContext.h>
#include <core/Core.h>
#include <core/Log.h>
#include <math/vectors.h>
#include <renderer/QualitySettings.h>
#include <renderer/Renderer.h>
#include <scene/SettingsManager.h>

#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <tuple>

using namespace owl;
using namespace owl::scene;

namespace {
struct SettingsGuard {
	SettingsGuard() {
		settings.setGameName("OwlSettingsTest_" +
							 std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
	}
	~SettingsGuard() {
		// Cleanup user settings file.
		const auto dir = settings.getUserDirectory();
		std::filesystem::remove_all(dir);
	}
	/// The settings under test (fresh for every test).
	SettingsManager settings;
};

}// namespace

TEST(SettingsManager, DefaultValues) {
	core::Log::init(core::Log::Level::Off);
	SettingsGuard guard;

	guard.settings.setDefault("speed", 8.0f);
	guard.settings.setDefault("lives", int64_t{3});

	const auto speed = guard.settings.get("speed");
	ASSERT_TRUE(speed.has_value());
	EXPECT_FLOAT_EQ(std::get<float>(speed.value()), 8.0f);

	const auto lives = guard.settings.getAs<int64_t>("lives");
	ASSERT_TRUE(lives.has_value());
	EXPECT_EQ(lives.value(), 3);

	EXPECT_FALSE(guard.settings.get("nonexistent").has_value());
	core::Log::invalidate();
}

TEST(SettingsManager, OverridesTakesPrecedence) {
	core::Log::init(core::Log::Level::Off);
	SettingsGuard guard;

	guard.settings.setDefault("volume", 1.0f);
	guard.settings.set("volume", 0.5f);

	const auto vol = guard.settings.getAs<float>("volume");
	ASSERT_TRUE(vol.has_value());
	EXPECT_FLOAT_EQ(vol.value(), 0.5f);

	EXPECT_TRUE(guard.settings.hasOverride("volume"));
	core::Log::invalidate();
}

TEST(SettingsManager, ResetToDefault) {
	core::Log::init(core::Log::Level::Off);
	SettingsGuard guard;

	guard.settings.setDefault("speed", 8.0f);
	guard.settings.set("speed", 12.0f);
	EXPECT_FLOAT_EQ(guard.settings.getAs<float>("speed").value(), 12.0f);

	guard.settings.resetToDefault("speed");
	EXPECT_FALSE(guard.settings.hasOverride("speed"));
	EXPECT_FLOAT_EQ(guard.settings.getAs<float>("speed").value(), 8.0f);
	core::Log::invalidate();
}

TEST(SettingsManager, ResetAllToDefaults) {
	core::Log::init(core::Log::Level::Off);
	SettingsGuard guard;

	guard.settings.setDefault("a", int64_t{1});
	guard.settings.set("a", int64_t{99});
	guard.settings.set("b", 3.14f);

	guard.settings.resetAllToDefaults();
	EXPECT_FALSE(guard.settings.hasOverride("a"));
	EXPECT_FALSE(guard.settings.hasOverride("b"));
	EXPECT_EQ(guard.settings.getAs<int64_t>("a").value(), 1);
	EXPECT_FALSE(guard.settings.get("b").has_value());// no default for b
	core::Log::invalidate();
}

TEST(SettingsManager, SaveLoadRoundTrip) {
	core::Log::init(core::Log::Level::Off);
	SettingsGuard guard;

	guard.settings.setDefault("default_only", 1.0f);
	guard.settings.set("volume", 0.75f);
	guard.settings.set("name", std::string("test"));
	guard.settings.set("fullscreen", true);
	guard.settings.set("score", int64_t{42});

	EXPECT_TRUE(guard.settings.saveUserSettings());

	// Clear overrides and reload.
	guard.settings.resetAllToDefaults();
	EXPECT_FALSE(guard.settings.hasOverride("volume"));

	guard.settings.loadUserSettings();
	EXPECT_FLOAT_EQ(guard.settings.getAs<float>("volume").value(), 0.75f);
	EXPECT_EQ(guard.settings.getAs<std::string>("name").value(), "test");
	EXPECT_EQ(guard.settings.getAs<bool>("fullscreen").value(), true);
	EXPECT_EQ(guard.settings.getAs<int64_t>("score").value(), 42);

	// Default-only key should still be accessible.
	EXPECT_FLOAT_EQ(guard.settings.getAs<float>("default_only").value(), 1.0f);
	core::Log::invalidate();
}

TEST(SettingsManager, GetWithFallback) {
	core::Log::init(core::Log::Level::Off);
	const SettingsGuard guard;

	const auto val = guard.settings.get("missing", 42.0f);
	EXPECT_FLOAT_EQ(std::get<float>(val), 42.0f);
	core::Log::invalidate();
}

TEST(SettingsManager, HasAndKeys) {
	core::Log::init(core::Log::Level::Off);
	SettingsGuard guard;

	guard.settings.setDefault("a", int64_t{1});
	guard.settings.set("b", 2.0f);

	EXPECT_TRUE(guard.settings.has("a"));
	EXPECT_TRUE(guard.settings.has("b"));
	EXPECT_FALSE(guard.settings.has("c"));

	const auto allKeys = guard.settings.keys();
	EXPECT_EQ(allKeys.size(), 2u);
	core::Log::invalidate();
}

TEST(SettingsManager, LoadDefaultsFromFile) {
	core::Log::init(core::Log::Level::Off);
	SettingsGuard guard;

	const auto dir = std::filesystem::temp_directory_path() / "owl_settings_test";
	std::filesystem::create_directories(dir);
	const auto path = dir / "game_settings.yml";
	{
		std::ofstream f(path);
		f << "GameSettings:\n"
		  << "  - key: player_speed\n"
		  << "    type: float\n"
		  << "    value: 10.0\n"
		  << "  - key: max_lives\n"
		  << "    type: int\n"
		  << "    value: 5\n";
	}

	guard.settings.loadDefaults(path);
	EXPECT_FLOAT_EQ(guard.settings.getAs<float>("player_speed").value(), 10.0f);
	EXPECT_EQ(guard.settings.getAs<int64_t>("max_lives").value(), 5);

	std::filesystem::remove_all(dir);
	core::Log::invalidate();
}

TEST(SettingsManager, LoadDefaultsNonexistentFile) {
	core::Log::init(core::Log::Level::Off);
	SettingsGuard guard;

	guard.settings.loadDefaults("/nonexistent/path.yml");
	EXPECT_TRUE(guard.settings.keys().empty());
	core::Log::invalidate();
}

TEST(SettingsManager, TypedGetMismatchReturnsNullopt) {
	core::Log::init(core::Log::Level::Off);
	SettingsGuard guard;

	guard.settings.set("val", int64_t{42});
	EXPECT_FALSE(guard.settings.getAs<float>("val").has_value());
	EXPECT_TRUE(guard.settings.getAs<int64_t>("val").has_value());
	core::Log::invalidate();
}

TEST(SettingsManager, EmptyGameNameFallback) {
	core::Log::init(core::Log::Level::Off);
	const SettingsManager settings;

	const auto dir = settings.getUserDirectory();
	EXPECT_NE(dir.string().find("OwlGame"), std::string::npos);

	std::filesystem::remove_all(dir);
	core::Log::invalidate();
}

namespace {
auto makeWindowApp() -> shared<app::Application> {
	core::Log::init(core::Log::Level::Off);
	return mkShared<app::Application>(app::AppParams{.args = nullptr,
													 .frameLogFrequency = 0,
													 .name = "settingsWindow",
													 .assetsPattern = "",
													 .icon = "",
													 .width = 0,
													 .height = 0,
													 .argCount = 0,
													 .renderer = renderer::gpu::RenderAPI::Type::Null,
													 .hasGui = false,
													 .useDebugging = false,
													 .isDummy = true});
}

void releaseWindowApp(shared<app::Application>& ioApp) {
	app::Application::invalidate();
	ioApp.reset();
	core::Log::invalidate();
}
}// namespace

TEST(SettingsManager, WindowSettingsLeaveAWindowTheGameDoesNotOwn) {
	auto application = makeWindowApp();
	SettingsGuard guard;
	auto& window = app::Application::get().getWindow();
	window.setSize(1600, 900);
	guard.settings.setDefault(SettingsManager::KeyResolutionWidth, int64_t{640});
	guard.settings.setDefault(SettingsManager::KeyResolutionHeight, int64_t{360});
	guard.settings.applyBuiltins();
	EXPECT_EQ(window.getSize(), (math::vec2ui{1600, 900}));
	releaseWindowApp(application);
}

TEST(SettingsManager, WindowSettingsApplyOnlyWhenTheyChange) {
	auto application = makeWindowApp();
	SettingsGuard guard;
	auto& window = app::Application::get().getWindow();
	guard.settings.setWindowOwned(true);
	EXPECT_TRUE(guard.settings.isWindowOwned());
	guard.settings.setDefault(SettingsManager::KeyResolutionWidth, int64_t{640});
	guard.settings.setDefault(SettingsManager::KeyResolutionHeight, int64_t{360});
	guard.settings.applyBuiltins();
	EXPECT_EQ(window.getSize(), (math::vec2ui{640, 360}));
	// The player resizes the window, then changes another setting: the window keeps its size.
	window.setSize(1000, 700);
	guard.settings.set(SettingsManager::KeyLanguage, std::string{"fr"});
	guard.settings.applyBuiltins();
	EXPECT_EQ(window.getSize(), (math::vec2ui{1000, 700}));
	guard.settings.set(SettingsManager::KeyResolutionWidth, int64_t{800});
	guard.settings.applyBuiltins();
	EXPECT_EQ(window.getSize(), (math::vec2ui{800, 360}));
	releaseWindowApp(application);
}

TEST(SettingsManager, FrameRateSettingsReachTheWindowAndTheLoop) {
	auto application = makeWindowApp();
	SettingsGuard guard;
	auto& app = app::Application::get();
	app.setFrameRateLimit(0);
	app.getWindow().setVSync(true);
	guard.settings.set(SettingsManager::KeyVSync, false);
	guard.settings.set(SettingsManager::KeyFrameRateLimit, int64_t{30});
	guard.settings.applyBuiltins();
	EXPECT_TRUE(app.getWindow().isVSync());
	EXPECT_EQ(app.getFrameRateLimit(), 0u);
	guard.settings.setWindowOwned(true);
	guard.settings.applyBuiltins();
	EXPECT_FALSE(app.getWindow().isVSync());
	EXPECT_EQ(app.getFrameRateLimit(), 30u);
	// A pace the game sets afterwards stays until the setting changes; a number is rounded, a negative is no limit.
	app.setFrameRateLimit(144);
	guard.settings.applyBuiltins();
	EXPECT_EQ(app.getFrameRateLimit(), 144u);
	guard.settings.set(SettingsManager::KeyFrameRateLimit, 59.6f);
	guard.settings.applyBuiltins();
	EXPECT_EQ(app.getFrameRateLimit(), 60u);
	guard.settings.set(SettingsManager::KeyFrameRateLimit, int64_t{-5});
	guard.settings.set(SettingsManager::KeyVSync, true);
	guard.settings.applyBuiltins();
	EXPECT_EQ(app.getFrameRateLimit(), 0u);
	EXPECT_TRUE(app.getWindow().isVSync());
	guard.settings.set(SettingsManager::KeyBackgroundFrameRateLimit, int64_t{15});
	guard.settings.applyBuiltins();
	EXPECT_EQ(app.getBackgroundFrameRateLimit(), 15u);
	app.setBackgroundFrameRateLimit(0);
	releaseWindowApp(application);
}

TEST(SettingsManager, BrightnessAndGammaReachTheRenderer) {
	auto application = makeWindowApp();
	SettingsGuard guard;
	auto& renderer = app::Application::get().getEngineContext().getRenderer();
	guard.settings.set(SettingsManager::KeyBrightness, 1.5f);
	guard.settings.set(SettingsManager::KeyGamma, int64_t{2});
	guard.settings.applyBuiltins();
	EXPECT_FLOAT_EQ(renderer.getDisplayAdjust().brightness, 1.5f);
	EXPECT_FLOAT_EQ(renderer.getDisplayAdjust().gamma, 2.f);
	guard.settings.set(SettingsManager::KeyBrightness, 9.f);
	guard.settings.applyBuiltins();
	EXPECT_FLOAT_EQ(renderer.getDisplayAdjust().brightness, 2.f);
	renderer.setDisplayAdjust({});
	releaseWindowApp(application);
}

TEST(SettingsManager, FrameRateSettingsArePersisted) {
	SettingsGuard guard;
	const std::string game =
			"OwlFrameRateRoundTrip_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
	guard.settings.setGameName(game);
	guard.settings.set(SettingsManager::KeyVSync, false);
	guard.settings.set(SettingsManager::KeyFrameRateLimit, int64_t{75});
	ASSERT_TRUE(guard.settings.saveUserSettings());
	SettingsManager reloaded;
	reloaded.setGameName(game);
	reloaded.loadUserSettings();
	EXPECT_EQ(reloaded.getAs<bool>(SettingsManager::KeyVSync), false);
	EXPECT_EQ(reloaded.getAs<int64_t>(SettingsManager::KeyFrameRateLimit), 75);
}

TEST(SettingsManager, QualityDefaultsToHighAndKeysOverrideThePreset) {
	SettingsGuard guard;
	EXPECT_EQ(guard.settings.readQuality(), renderer::QualitySettings{});
	guard.settings.set(SettingsManager::KeyQualityPreset, std::string{"low"});
	EXPECT_EQ(guard.settings.readQuality(), renderer::QualitySettings::fromPreset(renderer::QualityPreset::Low));
	guard.settings.set(SettingsManager::KeyQualityShadowScale, 1.f);
	const auto quality = guard.settings.readQuality();
	EXPECT_FLOAT_EQ(quality.shadowScale, 1.f);
	EXPECT_EQ(quality.maxCascades, 2u);
	EXPECT_EQ(quality.getPreset(), renderer::QualityPreset::Custom);
}

TEST(SettingsManager, QualityIsWrittenAndReadBack) {
	SettingsGuard guard;
	const std::string game =
			"OwlQualityRoundTrip_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
	guard.settings.setGameName(game);
	auto quality = renderer::QualitySettings::fromPreset(renderer::QualityPreset::Ultra);
	quality.lodBias = 1.5f;
	guard.settings.writeQuality(quality);
	EXPECT_EQ(guard.settings.getAs<std::string>(SettingsManager::KeyQualityPreset), "custom");
	EXPECT_EQ(guard.settings.readQuality(), quality);
	ASSERT_TRUE(guard.settings.saveUserSettings());
	SettingsManager reloaded;
	reloaded.setGameName(game);
	reloaded.loadUserSettings();
	EXPECT_EQ(reloaded.readQuality(), quality);
}

TEST(SettingsManager, TheTemporalAntiAliasingIsKeptOutsideThePresets) {
	SettingsGuard guard;
	EXPECT_FALSE(guard.settings.readQuality().temporalAntiAliasing);
	auto quality = renderer::QualitySettings::fromPreset(renderer::QualityPreset::Low);
	quality.temporalAntiAliasing = true;
	guard.settings.writeQuality(quality);
	EXPECT_EQ(guard.settings.getAs<std::string>(SettingsManager::KeyQualityPreset), "low");
	EXPECT_EQ(guard.settings.getAs<bool>(SettingsManager::KeyQualityTemporal), true);
	EXPECT_EQ(guard.settings.readQuality(), quality);
	EXPECT_EQ(guard.settings.readQuality().getPreset(), renderer::QualityPreset::Low);
}

TEST(SettingsManager, QualityReachesTheRendererOnApply) {
	auto application = makeWindowApp();
	SettingsGuard guard;
	guard.settings.set(SettingsManager::KeyQualityPreset, std::string{"medium"});
	guard.settings.applyBuiltins();
	EXPECT_EQ(app::Application::get().getEngineContext().getRenderer().getQuality(),
			  renderer::QualitySettings::fromPreset(renderer::QualityPreset::Medium));
	releaseWindowApp(application);
}
