/**
 * @file LuaHud_test.cpp
 * @author Silmaen
 * @date 15/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <app/EngineContext.h>
#include <core/Log.h>
#include <scene/Entity.h>
#include <scene/HudTheme.h>
#include <scene/Scene.h>
#include <scene/SceneSerializer.h>
#include <scene/component/components.h>
#include <script/EntityHandle.h>
#include <script/ScriptInstance.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <format>
#include <string>
#include <system_error>
#include <vector>

using namespace owl;
using namespace owl::script;

namespace {

/// A scene whose HUD holds the texts `Score` and `Both` (the scene holds its own `Both`), from a temporary `.owlhud`.
struct HudSceneFixture {
	HudSceneFixture() {
		path = std::filesystem::temp_directory_path() /
			   std::format("owl_lua_hud_{}.owlhud", std::chrono::steady_clock::now().time_since_epoch().count());
		const auto hud = mkShared<scene::Scene>();
		hud->createEntity("Score").addComponent<scene::component::UiText>().text = "0";
		hud->createEntity("Both").addComponent<scene::component::UiText>().text = "hud";
		EXPECT_TRUE(scene::SceneSerializer(hud, scene::DocumentKind::Hud).serialize(path));
		context.setDefaultHud(path.string());
		world->setEngineContext(&context);
		world->createEntity("Both").addComponent<scene::component::UiText>().text = "scene";
	}

	~HudSceneFixture() {
		std::error_code ec;
		std::filesystem::remove(path, ec);
	}

	HudSceneFixture(const HudSceneFixture&) = delete;
	HudSceneFixture(HudSceneFixture&&) = delete;
	auto operator=(const HudSceneFixture&) -> HudSceneFixture& = delete;
	auto operator=(HudSceneFixture&&) -> HudSceneFixture& = delete;

	std::filesystem::path path;
	app::EngineContext context;
	shared<scene::Scene> world = mkShared<scene::Scene>();
};

}// namespace

TEST(LuaHud, uiFindSearchesTheHudThenTheScene) {
	core::Log::init(core::Log::Level::Off);
	const HudSceneFixture fixture;
	const std::string script = "score = 0\nboth_text = ''\nmissing = -1\n"
							   "function on_create()\n"
							   "  score = ui.find('Score')\n"
							   "  ui.set_text(score, '42')\n"
							   "  both_text = ui.get_text(ui.find('Both'))\n"
							   "  missing = ui.find('Nope')\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(fixture.world.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "ui_find_test", 1));
	inst.onCreate();
	const auto score = inst.getPropertyInt("score");
	ASSERT_TRUE(score.has_value());
	EXPECT_NE(score.value(), 0);
	const auto widget = resolveEntityHandle(*fixture.world, static_cast<uint64_t>(score.value()));
	ASSERT_TRUE(widget.has_value());
	EXPECT_EQ(widget->getComponent<scene::component::UiText>().text, "42");
	EXPECT_EQ(inst.getPropertyString("both_text").value_or(""), "hud");
	EXPECT_EQ(inst.getPropertyInt("missing").value_or(-1), 0);
	core::Log::invalidate();
}

TEST(LuaHud, sceneFindEntityFallsBackToTheHud) {
	core::Log::init(core::Log::Level::Off);
	const HudSceneFixture fixture;
	const std::string script = "score = 0\nboth_text = ''\n"
							   "function on_create()\n"
							   "  score = scene.find_entity('Score')\n"
							   "  both_text = ui.get_text(scene.find_entity('Both'))\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(fixture.world.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "find_hud_test", 1));
	inst.onCreate();
	EXPECT_NE(inst.getPropertyInt("score").value_or(0), 0);
	EXPECT_EQ(inst.getPropertyString("both_text").value_or(""), "scene");
	core::Log::invalidate();
}

TEST(LuaHud, uiSetStyleNamesTheStyleOfEveryWidgetOfTheEntity) {
	core::Log::init(core::Log::Level::Off);
	const HudSceneFixture fixture;
	auto button = fixture.world->createEntity("Styled");
	button.addComponent<scene::component::UiButton>();
	button.addComponent<scene::component::UiText>();
	fixture.world->createEntity("Bare");
	const std::string script = "styled = false\nbare = true\n"
							   "function on_create()\n"
							   "  styled = ui.set_style(scene.find_entity('Styled'), 'button')\n"
							   "  bare = ui.set_style(scene.find_entity('Bare'), 'button')\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(fixture.world.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "set_style_test", 1));
	inst.onCreate();
	EXPECT_TRUE(inst.getPropertyBool("styled").value_or(false));
	EXPECT_FALSE(inst.getPropertyBool("bare").value_or(true));
	EXPECT_EQ(button.getComponent<scene::component::UiButton>().style.name, "button");
	EXPECT_EQ(button.getComponent<scene::component::UiText>().style.name, "button");
	core::Log::invalidate();
}

TEST(LuaHud, uiSetColorPaintsTheMainColourOfEachWidget) {
	core::Log::init(core::Log::Level::Off);
	const auto world = mkShared<scene::Scene>();
	auto label = world->createEntity("Label");
	label.addComponent<scene::component::UiText>().style.name = "text";
	auto gauge = world->createEntity("Gauge");
	gauge.addComponent<scene::component::UiPanel>();
	gauge.addComponent<scene::component::UiProgressBar>().style.name = "bar";
	auto icon = world->createEntity("Icon");
	icon.addComponent<scene::component::UiImage>();
	world->createEntity("Bare");
	const std::string script = "label = false\ngauge = false\nicon = false\nbare = true\n"
							   "function on_create()\n"
							   "  label = ui.set_color(scene.find_entity('Label'), 1, 0, 0)\n"
							   "  gauge = ui.set_color(scene.find_entity('Gauge'), 0, 1, 0, 0.5)\n"
							   "  icon = ui.set_color(scene.find_entity('Icon'), 0.2, 0.4, 0.6, 0.8)\n"
							   "  bare = ui.set_color(scene.find_entity('Bare'), 1, 1, 1)\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const ScriptInstance inst;
	inst.setScene(world.get());
	ASSERT_TRUE(inst.createFromBuffer(data, "set_color_test", 1));
	inst.onCreate();
	EXPECT_TRUE(inst.getPropertyBool("label").value_or(false));
	EXPECT_TRUE(inst.getPropertyBool("gauge").value_or(false));
	EXPECT_TRUE(inst.getPropertyBool("icon").value_or(false));
	EXPECT_FALSE(inst.getPropertyBool("bare").value_or(true));
	EXPECT_EQ(label.getComponent<scene::component::UiText>().color, (math::vec4{1.f, 0.f, 0.f, 1.f}));
	EXPECT_EQ(gauge.getComponent<scene::component::UiPanel>().backgroundColor, (math::vec4{0.f, 1.f, 0.f, 0.5f}));
	EXPECT_EQ(gauge.getComponent<scene::component::UiProgressBar>().fillColor, (math::vec4{0.f, 1.f, 0.f, 0.5f}));
	const auto tint = icon.getComponent<scene::component::UiImage>().tint;
	EXPECT_NEAR(tint.x(), 0.2f, 1e-6f);
	EXPECT_NEAR(tint.w(), 0.8f, 1e-6f);
	// A theme applied afterwards keeps the colours set by the script.
	scene::applyHudTheme(*world, scene::HudTheme::makeDefault());
	EXPECT_EQ(label.getComponent<scene::component::UiText>().color, (math::vec4{1.f, 0.f, 0.f, 1.f}));
	EXPECT_EQ(gauge.getComponent<scene::component::UiProgressBar>().fillColor, (math::vec4{0.f, 1.f, 0.f, 0.5f}));
	core::Log::invalidate();
}
