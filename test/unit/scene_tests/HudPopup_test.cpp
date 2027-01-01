/**
 * @file HudPopup_test.cpp
 * @author Silmaen
 * @date 31/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <input/ActionFrame.h>
#include <input/ActionMap.h>
#include <input/InputFrame.h>
#include <input/KeyCodes.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/UiInputSystem.h>
#include <scene/component/UiCheckbox.h>
#include <scene/component/UiDropdown.h>
#include <scene/component/UiRect.h>
#include <scene/component/components.h>
#include <scene/ui/HudPopup.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace owl;
using scene::component::Canvas;
using scene::component::UiCheckbox;
using scene::component::UiDropdown;
using scene::component::UiRect;
using scene::ui::UiPopup;

namespace {

constexpr math::vec2ui g_viewport{800u, 600u};

// A popup of `iCount` rows of 24 pixels at (100, 124), one row shown per 24 pixels of height.
auto makePopup(const size_t iCount, const int32_t iMaxVisible) -> UiPopup {
	UiPopup popup;
	popup.open = true;
	popup.items.assign(iCount, "row");
	popup.maxVisible = iMaxVisible;
	popup.rowHeight = 24.f;
	popup.position = {100.f, 124.f};
	popup.size = {120.f, static_cast<float>(std::min<size_t>(iCount, static_cast<size_t>(iMaxVisible))) * 24.f};
	return popup;
}

}// namespace

TEST(HudPopup, placeBelowTheAnchorWhenItFits) {
	const auto placed = scene::ui::placePopup({100.f, 100.f}, {120.f, 24.f}, {120.f, 72.f}, {800.f, 600.f});
	EXPECT_FLOAT_EQ(placed.x(), 100.f);
	EXPECT_FLOAT_EQ(placed.y(), 124.f);
}

TEST(HudPopup, placeAboveTheAnchorWhenNoRoomBelow) {
	const auto placed = scene::ui::placePopup({100.f, 560.f}, {120.f, 24.f}, {120.f, 72.f}, {800.f, 600.f});
	EXPECT_FLOAT_EQ(placed.y(), 488.f);
}

TEST(HudPopup, placeStaysInsideTheViewport) {
	const auto placed = scene::ui::placePopup({790.f, 50.f}, {20.f, 20.f}, {120.f, 72.f}, {800.f, 600.f});
	EXPECT_FLOAT_EQ(placed.x(), 680.f);
	EXPECT_FLOAT_EQ(placed.y(), 70.f);
}

TEST(HudPopup, rowAtFollowsTheScroll) {
	UiPopup popup = makePopup(5, 2);
	popup.scroll = 1;
	EXPECT_EQ(scene::ui::popupRowAt(popup, {110.f, 130.f}), std::optional<size_t>{1});
	EXPECT_EQ(scene::ui::popupRowAt(popup, {110.f, 160.f}), std::optional<size_t>{2});
	EXPECT_EQ(scene::ui::popupRowAt(popup, {110.f, 200.f}), std::nullopt);
	EXPECT_EQ(scene::ui::popupRowAt(popup, {90.f, 130.f}), std::nullopt);
	EXPECT_EQ(scene::ui::popupRowAt(popup, {110.f, 100.f}), std::nullopt);
}

TEST(HudPopup, hoverSkipsDisabledRowsAndWraps) {
	UiPopup popup = makePopup(4, 8);
	popup.enabledItems = {true, false, true, true};
	scene::ui::movePopupHover(popup, 1);
	EXPECT_EQ(popup.hover, 0);
	scene::ui::movePopupHover(popup, 1);
	EXPECT_EQ(popup.hover, 2);
	scene::ui::movePopupHover(popup, 1);
	EXPECT_EQ(popup.hover, 3);
	scene::ui::movePopupHover(popup, 1);
	EXPECT_EQ(popup.hover, 0);
	scene::ui::movePopupHover(popup, -1);
	EXPECT_EQ(popup.hover, 3);
}

TEST(HudPopup, hoverScrollsToKeepTheRowShown) {
	UiPopup popup = makePopup(10, 3);
	for (int step = 0; step < 4; ++step) scene::ui::movePopupHover(popup, 1);
	EXPECT_EQ(popup.hover, 3);
	EXPECT_EQ(popup.scroll, 1);
}

TEST(HudPopup, hoverClearsWhenNoRowIsEnabled) {
	UiPopup popup = makePopup(2, 8);
	popup.enabledItems = {false, false};
	scene::ui::movePopupHover(popup, 1);
	EXPECT_EQ(popup.hover, -1);
}

namespace {

class HudDropdownTest : public ::testing::Test {
protected:
	void SetUp() override { core::Log::init(core::Log::Level::Off); }
	void TearDown() override { core::Log::invalidate(); }
};

auto makeCanvas(scene::Scene& ioScene) -> scene::Entity {
	auto canvas = ioScene.createEntity("Canvas");
	canvas.addComponent<Canvas>().scaleMode = Canvas::ScaleMode::ConstantPixels;
	return canvas;
}

// A drop-down of 120 by 24 pixels with three options, its top left corner at `iPosition` in the canvas.
auto addDropdown(scene::Scene& ioScene, const scene::Entity& iParent, const math::vec2& iPosition) -> scene::Entity {
	auto box = ioScene.createEntity("Drop");
	auto& rect = box.addComponent<UiRect>();
	rect.setAnchor(UiRect::Anchor::TopLeft);
	rect.pivot = {0.f, 0.f};
	rect.size = {120.f, 24.f};
	rect.anchorOffset = iPosition;
	ioScene.setParent(box, iParent);
	box.addComponent<UiDropdown>().options = {"One", "Two", "Three"};
	return box;
}

// A check box of 120 by 24 pixels at `iPosition` in the canvas.
auto addCheckbox(scene::Scene& ioScene, const scene::Entity& iParent, const math::vec2& iPosition) -> scene::Entity {
	auto box = ioScene.createEntity("Music");
	auto& rect = box.addComponent<UiRect>();
	rect.setAnchor(UiRect::Anchor::TopLeft);
	rect.pivot = {0.f, 0.f};
	rect.size = {120.f, 24.f};
	rect.anchorOffset = iPosition;
	ioScene.setParent(box, iParent);
	box.addComponent<UiCheckbox>().label = "Music";
	return box;
}

// Mouse samples at the point: hovered, pressed, then released, so the middle one is a click there.
void click(scene::Scene& ioScene, const math::vec2& iPoint) {
	scene::UiInputSystem::update(&ioScene, g_viewport, iPoint, false);
	scene::UiInputSystem::update(&ioScene, g_viewport, iPoint, true);
	scene::UiInputSystem::update(&ioScene, g_viewport, iPoint, false);
}

// The actions of one frame in which a key just went down.
auto keyFrame(const input::KeyCode iKey) -> input::ActionFrame {
	input::InputFrame frame;
	frame.current.setKey(iKey, true);
	input::ActionFrame actions;
	actions.update(input::ActionMap::getDefault(), frame);
	return actions;
}

void tap(scene::Scene& ioScene, const input::KeyCode iKey) {
	scene::UiInputSystem::navigate(ioScene, g_viewport, keyFrame(iKey));
	scene::UiInputSystem::navigate(ioScene, g_viewport, input::ActionFrame{});
}

auto selectedOf(const scene::Entity& iDropdown) -> int32_t {
	return iDropdown.getComponent<UiDropdown>().selectedIndex;
}

// Open the list of the drop-down by a click on its box.
void openByClick(scene::Scene& ioScene) { click(ioScene, {110.f, 110.f}); }

}// namespace

TEST_F(HudDropdownTest, aClickOpensTheListAndAClickChoosesARow) {
	scene::Scene scn;
	scn.status = scene::Scene::Status::Playing;
	const auto canvas = makeCanvas(scn);
	auto drop = addDropdown(scn, canvas, {100.f, 100.f});
	openByClick(scn);
	EXPECT_TRUE(scn.getUiInputState().popup.open);
	EXPECT_EQ(scn.getUiInputState().popup.items.size(), 3U);
	click(scn, {110.f, 124.f + 24.f * 1.5f});
	EXPECT_FALSE(scn.getUiInputState().popup.open);
	EXPECT_EQ(selectedOf(drop), 1);
}

TEST_F(HudDropdownTest, aClickOutsideClosesWithoutChoosing) {
	scene::Scene scn;
	scn.status = scene::Scene::Status::Playing;
	const auto canvas = makeCanvas(scn);
	auto drop = addDropdown(scn, canvas, {100.f, 100.f});
	openByClick(scn);
	click(scn, {500.f, 500.f});
	EXPECT_FALSE(scn.getUiInputState().popup.open);
	EXPECT_EQ(selectedOf(drop), -1);
}

TEST_F(HudDropdownTest, aClickOutsideDoesNotReachTheWidgetUnderneath) {
	scene::Scene scn;
	scn.status = scene::Scene::Status::Playing;
	const auto canvas = makeCanvas(scn);
	auto drop = addDropdown(scn, canvas, {100.f, 100.f});
	auto box = addCheckbox(scn, canvas, {300.f, 300.f});
	openByClick(scn);
	click(scn, {310.f, 310.f});
	EXPECT_FALSE(scn.getUiInputState().popup.open);
	EXPECT_FALSE(box.getComponent<UiCheckbox>().checked);
	EXPECT_EQ(selectedOf(drop), -1);
}

TEST_F(HudDropdownTest, aDisabledDropdownStaysClosed) {
	scene::Scene scn;
	scn.status = scene::Scene::Status::Playing;
	const auto canvas = makeCanvas(scn);
	auto drop = addDropdown(scn, canvas, {100.f, 100.f});
	drop.getComponent<UiDropdown>().enabled = false;
	openByClick(scn);
	EXPECT_FALSE(scn.getUiInputState().popup.open);
	tap(scn, input::key::Down);
	tap(scn, input::key::Enter);
	EXPECT_FALSE(scn.getUiInputState().popup.open);
}

TEST_F(HudDropdownTest, theKeyboardOpensAndChoosesARow) {
	scene::Scene scn;
	scn.status = scene::Scene::Status::Playing;
	const auto canvas = makeCanvas(scn);
	auto drop = addDropdown(scn, canvas, {100.f, 100.f});
	tap(scn, input::key::Down);
	tap(scn, input::key::Enter);
	EXPECT_TRUE(scn.getUiInputState().popup.open);
	tap(scn, input::key::Down);
	tap(scn, input::key::Down);
	tap(scn, input::key::Enter);
	EXPECT_FALSE(scn.getUiInputState().popup.open);
	EXPECT_EQ(selectedOf(drop), 1);
}

TEST_F(HudDropdownTest, cancelClosesWithoutChoosing) {
	scene::Scene scn;
	scn.status = scene::Scene::Status::Playing;
	const auto canvas = makeCanvas(scn);
	auto drop = addDropdown(scn, canvas, {100.f, 100.f});
	openByClick(scn);
	tap(scn, input::key::Escape);
	EXPECT_FALSE(scn.getUiInputState().popup.open);
	EXPECT_EQ(selectedOf(drop), -1);
}

TEST_F(HudDropdownTest, aDestroyedOwnerClosesThePopup) {
	scene::Scene scn;
	scn.status = scene::Scene::Status::Playing;
	const auto canvas = makeCanvas(scn);
	auto drop = addDropdown(scn, canvas, {100.f, 100.f});
	openByClick(scn);
	ASSERT_TRUE(scn.getUiInputState().popup.open);
	scn.destroyEntity(drop);
	scene::UiInputSystem::update(&scn, g_viewport, {0.f, 0.f}, false);
	EXPECT_FALSE(scn.getUiInputState().popup.open);
}

TEST_F(HudDropdownTest, aClickOnADisabledMenuRowKeepsTheMenuOpen) {
	scene::Scene scn;
	scn.status = scene::Scene::Status::Playing;
	makeCanvas(scn);
	auto& popup = scn.getUiInputState().popup;
	popup = makePopup(2, 8);
	popup.enabledItems = {true, false};
	click(scn, {110.f, 160.f});
	EXPECT_TRUE(popup.open);
	click(scn, {110.f, 130.f});
	EXPECT_FALSE(popup.open);
}

namespace {

// A plain menu row of the text.
auto menuRow(const std::string& iText) -> scene::ui::UiMenuRow {
	scene::ui::UiMenuRow row;
	row.text = iText;
	return row;
}

// A menu row opening a submenu of two rows, `a` and `b`.
auto submenuRow(const std::string& iText) -> scene::ui::UiMenuRow {
	auto row = menuRow(iText);
	row.items = mkShared<std::vector<scene::ui::UiMenuRow>>(std::vector{menuRow("a"), menuRow("b")});
	return row;
}

// A menu of the rows at (100, 124), one row of 24 pixels each.
auto makeMenu(std::vector<scene::ui::UiMenuRow> iRows) -> UiPopup {
	UiPopup popup = makePopup(0, 8);
	scene::ui::setPopupRows(popup, std::move(iRows));
	popup.size = {120.f, 24.f * static_cast<float>(popup.items.size())};
	return popup;
}

}// namespace

TEST(HudPopup, setPopupRowsSkipsTheHeadersAndTheDisabledRows) {
	auto title = menuRow("Title");
	title.header = true;
	auto off = menuRow("Off");
	off.enabled = false;
	const auto popup = makeMenu({title, menuRow("Open"), off});
	EXPECT_EQ(popup.items.size(), 3U);
	EXPECT_EQ(popup.items[1], "Open");
	EXPECT_FALSE(scene::ui::isPopupRowEnabled(popup, 0));
	EXPECT_TRUE(scene::ui::isPopupRowEnabled(popup, 1));
	EXPECT_FALSE(scene::ui::isPopupRowEnabled(popup, 2));
}

TEST(HudPopup, openSubmenuPlacesItRightOfItsRow) {
	auto root = makeMenu({submenuRow("Open"), menuRow("Quit")});
	ASSERT_TRUE(scene::ui::openSubmenu(root, 0, 0, {800.f, 600.f}));
	ASSERT_EQ(root.submenus.size(), 1U);
	EXPECT_FLOAT_EQ(root.submenus[0].position.x(), 220.f);
	EXPECT_FLOAT_EQ(root.submenus[0].position.y(), 124.f);
	EXPECT_EQ(scene::ui::activePopup(root).items.size(), 2U);
}

TEST(HudPopup, openSubmenuFlipsToTheLeftWhenItDoesNotFitRight) {
	auto root = makeMenu({submenuRow("Open")});
	root.position = {700.f, 124.f};
	ASSERT_TRUE(scene::ui::openSubmenu(root, 0, 0, {800.f, 600.f}));
	EXPECT_FLOAT_EQ(root.submenus[0].position.x(), 580.f);
}

TEST(HudPopup, openSubmenuStaysInsideTheViewport) {
	auto root = makeMenu({menuRow("Quit"), submenuRow("Open")});
	root.position = {100.f, 570.f};
	ASSERT_TRUE(scene::ui::openSubmenu(root, 0, 1, {800.f, 600.f}));
	EXPECT_FLOAT_EQ(root.submenus[0].position.y(), 552.f);
}

TEST(HudPopup, openSubmenuIsANoOpForADisabledRowOrOneWithoutItems) {
	auto off = submenuRow("Off");
	off.enabled = false;
	auto root = makeMenu({off, menuRow("Quit")});
	EXPECT_FALSE(scene::ui::openSubmenu(root, 0, 0, {800.f, 600.f}));
	EXPECT_FALSE(scene::ui::openSubmenu(root, 0, 1, {800.f, 600.f}));
	EXPECT_TRUE(root.submenus.empty());
}

TEST(HudPopup, openingTheOpenSubmenuAgainKeepsIt) {
	auto root = makeMenu({submenuRow("Open")});
	ASSERT_TRUE(scene::ui::openSubmenu(root, 0, 0, {800.f, 600.f}));
	EXPECT_TRUE(scene::ui::openSubmenu(root, 0, 0, {800.f, 600.f}));
	EXPECT_EQ(root.submenus.size(), 1U);
}

TEST(HudPopup, closeSubmenusClosesTheDeeperLevelsOnly) {
	auto deep = submenuRow("Deep");
	auto root = makeMenu({menuRow("Open")});
	root.rows[0].items = mkShared<std::vector<scene::ui::UiMenuRow>>(std::vector{deep, menuRow("x")});
	ASSERT_TRUE(scene::ui::openSubmenu(root, 0, 0, {800.f, 600.f}));
	ASSERT_TRUE(scene::ui::openSubmenu(root, 1, 0, {800.f, 600.f}));
	ASSERT_EQ(root.submenus.size(), 2U);
	EXPECT_EQ(scene::ui::activePopup(root).items[0], "a");
	scene::ui::closeSubmenus(root, 1);
	ASSERT_EQ(root.submenus.size(), 1U);
	EXPECT_EQ(scene::ui::activePopup(root).items[0], "Deep");
	scene::ui::closeSubmenus(root, 0);
	EXPECT_TRUE(root.submenus.empty());
}

TEST_F(HudDropdownTest, aPointerOpensASubmenuAndChoosesItsLeaf) {
	scene::Scene scn;
	scn.status = scene::Scene::Status::Playing;
	makeCanvas(scn);
	auto& popup = scn.getUiInputState().popup;
	popup = makeMenu({submenuRow("Open"), menuRow("Quit")});
	click(scn, {110.f, 130.f});
	ASSERT_EQ(popup.submenus.size(), 1U);
	EXPECT_TRUE(popup.open);
	click(scn, {230.f, 160.f});
	EXPECT_FALSE(popup.open);
}

TEST_F(HudDropdownTest, aKeepOpenRowToggleItsCheckAndLeavesTheMenuOpen) {
	scene::Scene scn;
	scn.status = scene::Scene::Status::Playing;
	makeCanvas(scn);
	auto& popup = scn.getUiInputState().popup;
	auto sound = menuRow("Sound");
	sound.checked = false;
	sound.keepOpen = true;
	popup = makeMenu({sound, menuRow("Quit")});
	click(scn, {110.f, 130.f});
	EXPECT_TRUE(popup.open);
	ASSERT_TRUE(popup.rows[0].checked.has_value());
	EXPECT_TRUE(*popup.rows[0].checked);
	click(scn, {110.f, 130.f});
	EXPECT_TRUE(popup.open);
	EXPECT_FALSE(*popup.rows[0].checked);
}

TEST_F(HudDropdownTest, aCheckOfASubmenuIsKeptWhenItOpensAgain) {
	scene::Scene scn;
	scn.status = scene::Scene::Status::Playing;
	makeCanvas(scn);
	auto& popup = scn.getUiInputState().popup;
	auto view = submenuRow("View");
	view.items->front().checked = false;
	view.items->front().keepOpen = true;
	popup = makeMenu({view});
	click(scn, {110.f, 130.f});
	click(scn, {230.f, 130.f});
	scene::ui::closeSubmenus(popup, 0);
	ASSERT_TRUE(scene::ui::openSubmenu(popup, 0, 0, {800.f, 600.f}));
	EXPECT_EQ(popup.submenus[0].rows[0].checked, std::optional{true});
}

TEST_F(HudDropdownTest, theArrowKeysOpenAndCloseASubmenu) {
	scene::Scene scn;
	scn.status = scene::Scene::Status::Playing;
	makeCanvas(scn);
	auto& popup = scn.getUiInputState().popup;
	popup = makeMenu({submenuRow("Open"), menuRow("Quit")});
	popup.hover = 0;
	tap(scn, input::key::Right);
	ASSERT_EQ(popup.submenus.size(), 1U);
	EXPECT_EQ(scene::ui::activePopup(popup).hover, 0);
	tap(scn, input::key::Left);
	EXPECT_TRUE(popup.submenus.empty());
	tap(scn, input::key::Right);
	tap(scn, input::key::Escape);
	EXPECT_TRUE(popup.submenus.empty());
	EXPECT_TRUE(popup.open);
	tap(scn, input::key::Escape);
	EXPECT_FALSE(popup.open);
}

TEST(HudPopup, submenuWidensToItsLongestRow) {
	auto row = menuRow("Open");
	row.items = mkShared<std::vector<scene::ui::UiMenuRow>>(
			std::vector{menuRow("A row of a submenu whose text is much longer than the menu")});
	auto root = makeMenu({row});
	ASSERT_TRUE(scene::ui::openSubmenu(root, 0, 0, {800.f, 600.f}));
	const auto& child = root.submenus[0];
	EXPECT_GT(child.size.x(), root.size.x());
	EXPECT_FLOAT_EQ(child.size.x(), scene::ui::fittedPopupWidth(child));
}

TEST(HudPopup, submenuHonoursTheWidthOfItsRow) {
	auto row = menuRow("Open");
	row.items = mkShared<std::vector<scene::ui::UiMenuRow>>(std::vector{menuRow("a")});
	row.width = 300.f;
	auto root = makeMenu({row});
	ASSERT_TRUE(scene::ui::openSubmenu(root, 0, 0, {800.f, 600.f}));
	EXPECT_FLOAT_EQ(root.submenus[0].size.x(), 300.f);
}

TEST(HudPopup, shortRowsKeepTheWidthOfTheParent) {
	auto root = makeMenu({submenuRow("Open")});
	ASSERT_TRUE(scene::ui::openSubmenu(root, 0, 0, {800.f, 600.f}));
	EXPECT_FLOAT_EQ(root.submenus[0].size.x(), root.size.x());
}

TEST(HudPopup, submenuIsClampedToTheViewport) {
	auto row = menuRow("Open");
	row.items = mkShared<std::vector<scene::ui::UiMenuRow>>(std::vector{menuRow(std::string(200, 'w'))});
	auto root = makeMenu({row});
	ASSERT_TRUE(scene::ui::openSubmenu(root, 0, 0, {200.f, 600.f}));
	EXPECT_FLOAT_EQ(root.submenus[0].size.x(), 200.f);
	EXPECT_FLOAT_EQ(root.submenus[0].position.x(), 0.f);
}

TEST(HudPopup, checkedRowsReserveTheCheckSlot) {
	auto plain = makeMenu({menuRow("Item")});
	auto checked = makeMenu({menuRow("Item")});
	checked.rows[0].checked = true;
	EXPECT_FLOAT_EQ(scene::ui::popupTextLeft(plain), scene::ui::popupRowPadding);
	EXPECT_FLOAT_EQ(scene::ui::popupTextLeft(checked), scene::ui::popupRowPadding + checked.rowHeight * 0.6f);
}
