/**
 * @file HudCheckbox_test.cpp
 * @author Silmaen
 * @date 31/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "HudKit.h"
#include "testHelper.h"

#include <core/Log.h>
#include <input/KeyCodes.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/UiInputSystem.h>
#include <scene/component/components.h>

#include <string>

using namespace owl;
using namespace owl::test::hud;
using scene::component::Canvas;
using scene::component::UiCheckbox;
using scene::component::UiRect;

namespace {

class HudCheckboxTest : public ::testing::Test {
protected:
	void SetUp() override { core::Log::init(core::Log::Level::Off); }
	void TearDown() override { core::Log::invalidate(); }
};

// A check box of 120 by 24 pixels, its top left corner at `iPosition` in the canvas.
auto addCheckbox(scene::Scene& ioScene, const scene::Entity& iParent, const std::string& iName,
				 const math::vec2& iPosition) -> scene::Entity {
	auto box = ioScene.createEntity(iName);
	auto& rect = box.addComponent<UiRect>();
	rect.setAnchor(UiRect::Anchor::TopLeft);
	rect.pivot = {0.f, 0.f};
	rect.size = {120.f, 24.f};
	rect.anchorOffset = iPosition;
	ioScene.setParent(box, iParent);
	box.addComponent<UiCheckbox>().label = iName;
	return box;
}

// Mouse samples at the point: hovered, pressed, then released, so the middle one is a click there.
// The actions of one frame in which a key just went down.
auto focusName(scene::Scene& ioScene) -> std::string {
	const auto focus = scene::UiInputSystem::getFocus(ioScene);
	return focus ? focus.getName() : std::string{};
}

auto isChecked(const scene::Entity& iBox) -> bool { return iBox.getComponent<UiCheckbox>().checked; }

}// namespace

TEST_F(HudCheckboxTest, aClickInsideTogglesTheBox) {
	scene::Scene scn;
	scn.status = scene::Scene::Status::Playing;
	const auto canvas = makeCanvas(scn);
	auto box = addCheckbox(scn, canvas, "Music", {100.f, 100.f});
	click(scn, {110.f, 110.f});
	EXPECT_TRUE(isChecked(box));
	click(scn, {200.f, 118.f});
	EXPECT_FALSE(isChecked(box));
}

TEST_F(HudCheckboxTest, aClickOutsideLeavesTheBoxAlone) {
	scene::Scene scn;
	scn.status = scene::Scene::Status::Playing;
	const auto canvas = makeCanvas(scn);
	auto box = addCheckbox(scn, canvas, "Music", {100.f, 100.f});
	click(scn, {500.f, 500.f});
	EXPECT_FALSE(isChecked(box));
	EXPECT_FALSE(scene::UiInputSystem::getFocus(scn));
}

TEST_F(HudCheckboxTest, aDisabledBoxTakesNoClickAndNoFocus) {
	scene::Scene scn;
	scn.status = scene::Scene::Status::Playing;
	const auto canvas = makeCanvas(scn);
	auto box = addCheckbox(scn, canvas, "Music", {100.f, 100.f});
	box.getComponent<UiCheckbox>().enabled = false;
	click(scn, {110.f, 110.f});
	EXPECT_FALSE(isChecked(box));
	EXPECT_EQ(focusName(scn), "");
	tap(scn, input::key::Down);
	tap(scn, input::key::Enter);
	EXPECT_FALSE(isChecked(box));
}

TEST_F(HudCheckboxTest, aClickTakesTheFocus) {
	scene::Scene scn;
	scn.status = scene::Scene::Status::Playing;
	const auto canvas = makeCanvas(scn);
	addCheckbox(scn, canvas, "Music", {100.f, 100.f});
	click(scn, {110.f, 110.f});
	EXPECT_EQ(focusName(scn), "Music");
}

TEST_F(HudCheckboxTest, acceptTogglesTheFocusedBox) {
	scene::Scene scn;
	scn.status = scene::Scene::Status::Playing;
	const auto canvas = makeCanvas(scn);
	auto box = addCheckbox(scn, canvas, "Music", {100.f, 100.f});
	tap(scn, input::key::Down);
	EXPECT_EQ(focusName(scn), "Music");
	EXPECT_FALSE(isChecked(box));
	tap(scn, input::key::Enter);
	EXPECT_TRUE(isChecked(box));
	tap(scn, input::key::Enter);
	EXPECT_FALSE(isChecked(box));
}

TEST_F(HudCheckboxTest, aRadioGroupHasOneCheckedMember) {
	scene::Scene scn;
	scn.status = scene::Scene::Status::Playing;
	const auto canvas = makeCanvas(scn);
	auto low = addCheckbox(scn, canvas, "Low", {100.f, 100.f});
	auto high = addCheckbox(scn, canvas, "High", {100.f, 140.f});
	auto other = addCheckbox(scn, canvas, "Sound", {100.f, 180.f});
	low.getComponent<UiCheckbox>().group = "quality";
	high.getComponent<UiCheckbox>().group = "quality";
	click(scn, {110.f, 110.f});
	EXPECT_TRUE(isChecked(low));
	click(scn, {110.f, 150.f});
	EXPECT_FALSE(isChecked(low));
	EXPECT_TRUE(isChecked(high));
	click(scn, {110.f, 150.f});
	EXPECT_TRUE(isChecked(high));
	click(scn, {110.f, 190.f});
	EXPECT_TRUE(isChecked(other));
	EXPECT_TRUE(isChecked(high));
}
