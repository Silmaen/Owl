/**
 * @file UiInputSystem_test.cpp
 * @author Silmaen
 * @date 07/05/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <app/EngineContext.h>
#include <core/Log.h>
#include <input/Input.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/UiInputSystem.h>
#include <scene/component/components.h>
#include <sound/SoundSystem.h>
#include <sound/null/SoundAPI.h>
#include <window/Window.h>

#include <filesystem>

using namespace owl;

namespace {

class UiInputSystemTest : public ::testing::Test {
protected:
	void SetUp() override { core::Log::init(core::Log::Level::Off); }
	void TearDown() override { core::Log::invalidate(); }
};

auto makeButton(scene::Scene& iScene, const scene::Entity& iCanvas, const math::vec2& iCenter, const math::vec2& iSize)
		-> scene::Entity {
	auto ent = iScene.createEntity("button");
	auto& rect = ent.addComponent<scene::component::UiRect>();
	rect.setAnchor(scene::component::UiRect::Anchor::TopLeft);
	rect.pivot = {0.5f, 0.5f};
	rect.size = iSize;
	rect.anchorOffset = iCenter;// the centred pivot sits on the top-left anchor plus the offset
	ent.addComponent<scene::component::UiButton>();
	iScene.setParent(ent, iCanvas);
	return ent;
}

}// namespace

TEST_F(UiInputSystemTest, NullSceneDoesNothing) {
	scene::UiInputSystem::update(nullptr, {800u, 600u}, {10.f, 10.f}, false);
	const scene::Scene untouched;
	EXPECT_FALSE(scene::UiInputSystem::isUIConsuming(untouched));
}

TEST_F(UiInputSystemTest, NotPlayingDoesNothing) {
	scene::Scene scn;
	auto canvas = scn.createEntity("Canvas");
	canvas.addComponent<scene::component::Canvas>().scaleMode = scene::component::Canvas::ScaleMode::ConstantPixels;
	auto button = makeButton(scn, canvas, {100.f, 100.f}, {80.f, 40.f});
	// status defaults to Editing; UiInputSystem only runs in Playing.
	scene::UiInputSystem::update(&scn, {800u, 600u}, {100.f, 100.f}, false);
	EXPECT_FALSE(scene::UiInputSystem::isUIConsuming(scn));
	EXPECT_EQ(button.getComponent<scene::component::UiButton>().state, scene::component::UiButton::State::Normal);
}

TEST_F(UiInputSystemTest, ButtonHoverPressClick) {
	scene::Scene scn;
	scn.status = scene::Scene::Status::Playing;
	auto canvas = scn.createEntity("Canvas");
	canvas.addComponent<scene::component::Canvas>().scaleMode = scene::component::Canvas::ScaleMode::ConstantPixels;
	auto button = makeButton(scn, canvas, {100.f, 100.f}, {80.f, 40.f});

	// Hover only — no press.
	scene::UiInputSystem::update(&scn, {800u, 600u}, {100.f, 100.f}, false);
	EXPECT_TRUE(scene::UiInputSystem::isUIConsuming(scn));
	EXPECT_EQ(button.getComponent<scene::component::UiButton>().state, scene::component::UiButton::State::Hovered);

	// Press while hovered.
	scene::UiInputSystem::update(&scn, {800u, 600u}, {100.f, 100.f}, true);
	EXPECT_EQ(button.getComponent<scene::component::UiButton>().state, scene::component::UiButton::State::Pressed);

	// Move outside while still pressed → Normal (not consuming).
	scene::UiInputSystem::update(&scn, {800u, 600u}, {500.f, 500.f}, true);
	EXPECT_FALSE(scene::UiInputSystem::isUIConsuming(scn));
	EXPECT_EQ(button.getComponent<scene::component::UiButton>().state, scene::component::UiButton::State::Normal);
}

TEST_F(UiInputSystemTest, DisabledButtonIgnoresPointer) {
	scene::Scene scn;
	scn.status = scene::Scene::Status::Playing;
	auto canvas = scn.createEntity("Canvas");
	canvas.addComponent<scene::component::Canvas>().scaleMode = scene::component::Canvas::ScaleMode::ConstantPixels;
	auto button = makeButton(scn, canvas, {100.f, 100.f}, {80.f, 40.f});
	button.getComponent<scene::component::UiButton>().state = scene::component::UiButton::State::Disabled;

	scene::UiInputSystem::update(&scn, {800u, 600u}, {100.f, 100.f}, true);
	EXPECT_FALSE(scene::UiInputSystem::isUIConsuming(scn));
	EXPECT_EQ(button.getComponent<scene::component::UiButton>().state, scene::component::UiButton::State::Disabled);
}

TEST_F(UiInputSystemTest, SliderUpdatesValueWhenDragged) {
	scene::Scene scn;
	scn.status = scene::Scene::Status::Playing;
	auto canvas = scn.createEntity("Canvas");
	canvas.addComponent<scene::component::Canvas>().scaleMode = scene::component::Canvas::ScaleMode::ConstantPixels;
	auto sliderEnt = scn.createEntity("slider");
	auto& rect = sliderEnt.addComponent<scene::component::UiRect>();
	rect.setAnchor(scene::component::UiRect::Anchor::TopLeft);
	rect.pivot = {0.5f, 0.5f};
	rect.size = {200.f, 20.f};
	rect.anchorOffset = {200.f, 100.f};// center at (200, 100)
	auto& slider = sliderEnt.addComponent<scene::component::UiSlider>();
	slider.minValue = 0.f;
	slider.maxValue = 100.f;
	slider.value = 0.f;
	scn.setParent(sliderEnt, canvas);

	// Click left edge → value≈0.
	scene::UiInputSystem::update(&scn, {800u, 600u}, {100.f, 100.f}, true);
	EXPECT_NEAR(sliderEnt.getComponent<scene::component::UiSlider>().value, 0.f, 0.5f);

	// Drag to right edge → value≈100.
	scene::UiInputSystem::update(&scn, {800u, 600u}, {300.f, 100.f}, true);
	EXPECT_NEAR(sliderEnt.getComponent<scene::component::UiSlider>().value, 100.f, 0.5f);

	// Hover but not pressed: no value change but consuming.
	scene::UiInputSystem::update(&scn, {800u, 600u}, {200.f, 100.f}, false);
	EXPECT_TRUE(scene::UiInputSystem::isUIConsuming(scn));
}

TEST_F(UiInputSystemTest, HiddenChildIsSkipped) {
	scene::Scene scn;
	scn.status = scene::Scene::Status::Playing;
	auto canvas = scn.createEntity("Canvas");
	canvas.addComponent<scene::component::Canvas>().scaleMode = scene::component::Canvas::ScaleMode::ConstantPixels;
	auto button = makeButton(scn, canvas, {100.f, 100.f}, {80.f, 40.f});
	button.getComponent<scene::component::Visibility>().gameVisible = false;

	scene::UiInputSystem::update(&scn, {800u, 600u}, {100.f, 100.f}, true);
	EXPECT_FALSE(scene::UiInputSystem::isUIConsuming(scn));
	EXPECT_EQ(button.getComponent<scene::component::UiButton>().state, scene::component::UiButton::State::Normal);
}

TEST_F(UiInputSystemTest, HiddenCanvasSkipsAllChildren) {
	scene::Scene scn;
	scn.status = scene::Scene::Status::Playing;
	auto canvas = scn.createEntity("Canvas");
	canvas.addComponent<scene::component::Canvas>().scaleMode = scene::component::Canvas::ScaleMode::ConstantPixels;
	canvas.getComponent<scene::component::Visibility>().gameVisible = false;
	auto button = makeButton(scn, canvas, {100.f, 100.f}, {80.f, 40.f});

	scene::UiInputSystem::update(&scn, {800u, 600u}, {100.f, 100.f}, true);
	EXPECT_FALSE(scene::UiInputSystem::isUIConsuming(scn));
	EXPECT_EQ(button.getComponent<scene::component::UiButton>().state, scene::component::UiButton::State::Normal);
}

TEST_F(UiInputSystemTest, HoverStateIsPerScene) {
	scene::Scene hovered;
	hovered.status = scene::Scene::Status::Playing;
	auto canvas = hovered.createEntity("Canvas");
	canvas.addComponent<scene::component::Canvas>().scaleMode = scene::component::Canvas::ScaleMode::ConstantPixels;
	makeButton(hovered, canvas, {100.f, 100.f}, {80.f, 40.f});
	scene::Scene idle;
	idle.status = scene::Scene::Status::Playing;
	scene::UiInputSystem::update(&hovered, {800u, 600u}, {100.f, 100.f}, true);
	scene::UiInputSystem::update(&idle, {800u, 600u}, {100.f, 100.f}, false);
	EXPECT_TRUE(scene::UiInputSystem::isUIConsuming(hovered));
	EXPECT_FALSE(scene::UiInputSystem::isUIConsuming(idle));
	EXPECT_TRUE(hovered.getUiInputState().wasPressed);
	EXPECT_FALSE(idle.getUiInputState().wasPressed);
	scene::UiInputSystem::reset(hovered);
	EXPECT_FALSE(scene::UiInputSystem::isUIConsuming(hovered));
}

TEST_F(UiInputSystemTest, TopmostButtonTakesTheMouse) {
	scene::Scene scn;
	scn.status = scene::Scene::Status::Playing;
	auto canvas = scn.createEntity("Canvas");
	canvas.addComponent<scene::component::Canvas>().scaleMode = scene::component::Canvas::ScaleMode::ConstantPixels;
	auto below = makeButton(scn, canvas, {100.f, 100.f}, {80.f, 40.f});
	auto above = makeButton(scn, canvas, {110.f, 100.f}, {80.f, 40.f});
	// A label drawn over the top button does not steal the mouse.
	auto label = scn.createEntity("label");
	label.addComponent<scene::component::UiRect>().size = {80.f, 40.f};
	scn.setParent(label, above);

	scene::UiInputSystem::update(&scn, {800u, 600u}, {105.f, 100.f}, false);
	EXPECT_TRUE(scene::UiInputSystem::isUIConsuming(scn));
	EXPECT_EQ(above.getComponent<scene::component::UiButton>().state, scene::component::UiButton::State::Hovered);
	EXPECT_EQ(below.getComponent<scene::component::UiButton>().state, scene::component::UiButton::State::Normal);
}

TEST_F(UiInputSystemTest, HitTestFollowsTheCanvasScale) {
	scene::Scene scn;
	scn.status = scene::Scene::Status::Playing;
	auto canvas = scn.createEntity("Canvas");
	auto& canvasComponent = canvas.addComponent<scene::component::Canvas>();
	canvasComponent.referenceResolution = {400.f, 300.f};
	canvasComponent.scaleMode = scene::component::Canvas::ScaleMode::ScaleWithHeight;
	auto button = makeButton(scn, canvas, {100.f, 100.f}, {80.f, 40.f});

	// At 800 x 600 the reference pixels double: the button centre is at (200, 200), its width 160.
	scene::UiInputSystem::update(&scn, {800u, 600u}, {270.f, 200.f}, false);
	EXPECT_EQ(button.getComponent<scene::component::UiButton>().state, scene::component::UiButton::State::Hovered);
	scene::UiInputSystem::update(&scn, {800u, 600u}, {100.f, 100.f}, false);
	EXPECT_EQ(button.getComponent<scene::component::UiButton>().state, scene::component::UiButton::State::Normal);
}

TEST_F(UiInputSystemTest, ReusesTheLayoutOfTheDrawnFrame) {
	scene::Scene scn;
	scn.status = scene::Scene::Status::Playing;
	auto canvas = scn.createEntity("Canvas");
	canvas.addComponent<scene::component::Canvas>().scaleMode = scene::component::Canvas::ScaleMode::ConstantPixels;
	auto button = makeButton(scn, canvas, {100.f, 100.f}, {80.f, 40.f});
	auto& layout = scn.getHudLayout();
	layout.compute(scn, {800u, 600u}, false);
	const auto computed = layout.getComputeCount();

	scene::UiInputSystem::update(&scn, {800u, 600u}, {100.f, 100.f}, false);
	EXPECT_EQ(layout.getComputeCount(), computed);
	EXPECT_EQ(button.getComponent<scene::component::UiButton>().state, scene::component::UiButton::State::Hovered);
	// No frame drawn since: the next update lays the HUD out itself.
	scene::UiInputSystem::update(&scn, {800u, 600u}, {100.f, 100.f}, false);
	EXPECT_EQ(layout.getComputeCount(), computed + 1);
}

TEST_F(UiInputSystemTest, FingerReachesASmallButtonAMouseMisses) {
	app::EngineContext context;
	scene::Scene scn;
	scn.setEngineContext(&context);
	scn.status = scene::Scene::Status::Playing;
	auto canvas = scn.createEntity("Canvas");
	canvas.addComponent<scene::component::Canvas>().scaleMode = scene::component::Canvas::ScaleMode::ConstantPixels;
	auto button = makeButton(scn, canvas, {100.f, 100.f}, {80.f, 20.f});
	const math::vec2 nearMiss{100.f, 120.f};

	scene::UiInputSystem::update(&scn, {800u, 600u}, nearMiss, true);
	EXPECT_EQ(button.getComponent<scene::component::UiButton>().state, scene::component::UiButton::State::Normal);

	context.getInput().injectTouch(0, nearMiss);
	context.getInput().beginFrame();
	scene::UiInputSystem::update(&scn, {800u, 600u}, nearMiss, true);
	EXPECT_EQ(button.getComponent<scene::component::UiButton>().state, scene::component::UiButton::State::Pressed);
	context.getInput().resetInjection();
}

TEST_F(UiInputSystemTest, NoHoverOnceTheFingerIsUp) {
	app::EngineContext context;
	scene::Scene scn;
	scn.setEngineContext(&context);
	scn.status = scene::Scene::Status::Playing;
	auto canvas = scn.createEntity("Canvas");
	canvas.addComponent<scene::component::Canvas>().scaleMode = scene::component::Canvas::ScaleMode::ConstantPixels;
	auto button = makeButton(scn, canvas, {100.f, 100.f}, {80.f, 40.f});

	context.getInput().injectTouch(0, {100.f, 100.f});
	context.getInput().beginFrame();
	scene::UiInputSystem::update(&scn, {800u, 600u}, {100.f, 100.f}, true);
	EXPECT_EQ(button.getComponent<scene::component::UiButton>().state, scene::component::UiButton::State::Pressed);
	context.getInput().injectTouchRelease(0);
	scene::UiInputSystem::update(&scn, {800u, 600u}, {100.f, 100.f}, false);
	EXPECT_EQ(button.getComponent<scene::component::UiButton>().state, scene::component::UiButton::State::Normal);
}

TEST_F(UiInputSystemTest, MouseStillHoversWithoutAFinger) {
	app::EngineContext context;
	scene::Scene scn;
	scn.setEngineContext(&context);
	scn.status = scene::Scene::Status::Playing;
	auto canvas = scn.createEntity("Canvas");
	canvas.addComponent<scene::component::Canvas>().scaleMode = scene::component::Canvas::ScaleMode::ConstantPixels;
	auto button = makeButton(scn, canvas, {100.f, 100.f}, {80.f, 40.f});
	context.getInput().beginFrame();
	scene::UiInputSystem::update(&scn, {800u, 600u}, {100.f, 100.f}, false);
	EXPECT_EQ(button.getComponent<scene::component::UiButton>().state, scene::component::UiButton::State::Hovered);
}

TEST_F(UiInputSystemTest, ButtonClickPlaysItsSound) {
	app::EngineContext context;
	auto& audio = context.getSound();
	audio.init();
	auto stub = audio.createData(std::filesystem::path{});
	audio.getSoundLibrary().add("click.wav", stub);
	const auto* backend = dynamic_cast<const sound::null::SoundAPI*>(audio.getBackend());
	ASSERT_NE(backend, nullptr);
	scene::Scene scn;
	scn.setEngineContext(&context);
	scn.status = scene::Scene::Status::Playing;
	auto canvas = scn.createEntity("Canvas");
	canvas.addComponent<scene::component::Canvas>().scaleMode = scene::component::Canvas::ScaleMode::ConstantPixels;
	auto button = makeButton(scn, canvas, {100.f, 100.f}, {80.f, 40.f});
	button.getComponent<scene::component::UiButton>().clickSound = "click.wav";

	// Hovering alone is silent, the press plays the cue once.
	scene::UiInputSystem::update(&scn, {800u, 600u}, {100.f, 100.f}, false);
	EXPECT_EQ(backend->getSourceCount(), 0u);
	scene::UiInputSystem::update(&scn, {800u, 600u}, {100.f, 100.f}, true);
	EXPECT_EQ(backend->getSourceCount(), 1u);
	scene::UiInputSystem::update(&scn, {800u, 600u}, {100.f, 100.f}, true);
	EXPECT_EQ(backend->getSourceCount(), 1u);
}

TEST_F(UiInputSystemTest, ButtonWithoutClickSoundIsSilent) {
	app::EngineContext context;
	context.getSound().init();
	const auto* backend = dynamic_cast<const sound::null::SoundAPI*>(context.getSound().getBackend());
	ASSERT_NE(backend, nullptr);
	scene::Scene scn;
	scn.setEngineContext(&context);
	scn.status = scene::Scene::Status::Playing;
	auto canvas = scn.createEntity("Canvas");
	canvas.addComponent<scene::component::Canvas>().scaleMode = scene::component::Canvas::ScaleMode::ConstantPixels;
	makeButton(scn, canvas, {100.f, 100.f}, {80.f, 40.f});
	scene::UiInputSystem::update(&scn, {800u, 600u}, {100.f, 100.f}, false);
	scene::UiInputSystem::update(&scn, {800u, 600u}, {100.f, 100.f}, true);
	EXPECT_EQ(backend->getSourceCount(), 0u);
}

TEST_F(UiInputSystemTest, SliderValueChangePlaysItsSound) {
	app::EngineContext context;
	auto& audio = context.getSound();
	audio.init();
	auto stub = audio.createData(std::filesystem::path{});
	audio.getSoundLibrary().add("tick.wav", stub);
	const auto* backend = dynamic_cast<const sound::null::SoundAPI*>(audio.getBackend());
	ASSERT_NE(backend, nullptr);
	scene::Scene scn;
	scn.setEngineContext(&context);
	scn.status = scene::Scene::Status::Playing;
	auto canvas = scn.createEntity("Canvas");
	canvas.addComponent<scene::component::Canvas>().scaleMode = scene::component::Canvas::ScaleMode::ConstantPixels;
	auto sliderEnt = scn.createEntity("slider");
	auto& rect = sliderEnt.addComponent<scene::component::UiRect>();
	rect.setAnchor(scene::component::UiRect::Anchor::TopLeft);
	rect.pivot = {0.5f, 0.5f};
	rect.size = {200.f, 20.f};
	rect.anchorOffset = {200.f, 100.f};
	auto& slider = sliderEnt.addComponent<scene::component::UiSlider>();
	slider.maxValue = 100.f;
	slider.clickSound = "tick.wav";
	scn.setParent(sliderEnt, canvas);

	scene::UiInputSystem::update(&scn, {800u, 600u}, {210.f, 100.f}, true);
	EXPECT_EQ(backend->getSourceCount(), 1u);
	// The same value again changes nothing.
	scene::UiInputSystem::update(&scn, {800u, 600u}, {210.f, 100.f}, true);
	EXPECT_EQ(backend->getSourceCount(), 1u);
	// A drag within a notch (a twentieth of the range) changes the value silently, crossing one clicks.
	scene::UiInputSystem::update(&scn, {800u, 600u}, {211.f, 100.f}, true);
	EXPECT_EQ(backend->getSourceCount(), 1u);
	EXPECT_GT(slider.value, 55.f);
	scene::UiInputSystem::update(&scn, {800u, 600u}, {221.f, 100.f}, true);
	EXPECT_EQ(backend->getSourceCount(), 2u);
}
