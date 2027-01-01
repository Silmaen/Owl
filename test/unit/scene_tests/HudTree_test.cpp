/**
 * @file HudTree_test.cpp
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
#include <math/vectors.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/UiInputSystem.h>
#include <scene/component/components.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

using namespace owl;
using scene::component::Canvas;
using scene::component::UiList;
using scene::component::UiRect;
using scene::component::UiTree;

namespace {

constexpr math::vec2ui g_viewport{800u, 600u};

class HudTreeTest : public ::testing::Test {
protected:
	void SetUp() override { core::Log::init(core::Log::Level::Off); }
	void TearDown() override { core::Log::invalidate(); }
};

auto node(const std::string& iText, const int32_t iDepth, const bool iExpanded) -> UiTree::Node {
	return UiTree::Node{.text = iText, .depth = iDepth, .expanded = iExpanded};
}

auto makeCanvas(scene::Scene& ioScene) -> scene::Entity {
	auto canvas = ioScene.createEntity("Canvas");
	canvas.addComponent<Canvas>().scaleMode = Canvas::ScaleMode::ConstantPixels;
	return canvas;
}

// A tree of 200 by 300 pixels at (100, 100): row N starts at y = 100 + 30 N, a level indents by 16 pixels.
auto addTree(scene::Scene& ioScene, const scene::Entity& iParent, const std::vector<UiTree::Node>& iNodes)
		-> scene::Entity {
	auto box = ioScene.createEntity("Tree");
	auto& rect = box.addComponent<UiRect>();
	rect.setAnchor(UiRect::Anchor::TopLeft);
	rect.pivot = {0.f, 0.f};
	rect.size = {200.f, 300.f};
	rect.anchorOffset = {100.f, 100.f};
	ioScene.setParent(box, iParent);
	auto& tree = box.addComponent<UiTree>();
	tree.nodes = iNodes;
	tree.rebuild(box.getComponent<UiList>());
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

}// namespace

TEST(HudTree, rowsSkipTheDescendantsOfFoldedNodes) {
	UiTree tree;
	tree.nodes = {node("A", 0, true), node("B", 1, true), node("C", 2, true), node("D", 1, true), node("E", 0, true)};
	tree.rebuildRows();
	EXPECT_EQ(tree.rows, (std::vector<size_t>{0, 1, 2, 3, 4}));
	EXPECT_TRUE(tree.setExpanded(1, false));
	EXPECT_FALSE(tree.setExpanded(1, false));
	tree.rebuildRows();
	EXPECT_EQ(tree.rows, (std::vector<size_t>{0, 1, 3, 4}));
	EXPECT_EQ(tree.nodeOfRow(2).value_or(size_t{99}), 3u);
	EXPECT_FALSE(tree.nodeOfRow(4).has_value());
	EXPECT_FALSE(tree.rowOfNode(2).has_value());
	EXPECT_EQ(tree.rowOfNode(4).value_or(size_t{99}), 3u);
}

TEST(HudTree, childrenAndParentsFollowTheDepths) {
	UiTree tree;
	tree.nodes = {node("A", 0, true), node("B", 1, true), node("C", 2, true), node("D", 1, true)};
	EXPECT_TRUE(tree.hasChildren(0));
	EXPECT_TRUE(tree.hasChildren(1));
	EXPECT_FALSE(tree.hasChildren(2));
	EXPECT_FALSE(tree.hasChildren(3));
	EXPECT_FALSE(tree.hasChildren(99));
	EXPECT_EQ(tree.parentOf(2).value_or(size_t{99}), 1u);
	EXPECT_EQ(tree.parentOf(3).value_or(size_t{99}), 0u);
	EXPECT_FALSE(tree.parentOf(0).has_value());
	EXPECT_FALSE(tree.parentOf(99).has_value());
}

TEST(HudTree, aDepthJumpStillMakesAChild) {
	UiTree tree;
	tree.nodes = {node("A", 0, true), node("Deep", 3, true), node("B", 1, true)};
	EXPECT_TRUE(tree.hasChildren(0));
	EXPECT_EQ(tree.parentOf(1).value_or(size_t{99}), 0u);
	EXPECT_EQ(tree.parentOf(2).value_or(size_t{99}), 0u);
	tree.rebuildRows();
	EXPECT_EQ(tree.rows, (std::vector<size_t>{0, 1, 2}));
}

TEST(HudTree, revealUnfoldsTheAncestorsOfANode) {
	UiTree tree;
	tree.nodes = {node("A", 0, false), node("B", 1, false), node("C", 2, true)};
	EXPECT_TRUE(tree.reveal(2));
	EXPECT_TRUE(tree.nodes[0].expanded);
	EXPECT_TRUE(tree.nodes[1].expanded);
	EXPECT_FALSE(tree.reveal(2));
	tree.rebuildRows();
	EXPECT_TRUE(tree.rowOfNode(2).has_value());
}

TEST_F(HudTreeTest, anArrowClickTogglesWithoutSelecting) {
	scene::Scene scn;
	scn.status = scene::Scene::Status::Playing;
	const auto canvas = makeCanvas(scn);
	auto box = addTree(scn, canvas, {node("Root", 0, true), node("Leaf", 1, true), node("Other", 0, true)});
	auto& tree = box.getComponent<UiTree>();
	auto& list = box.getComponent<UiList>();
	EXPECT_EQ(list.itemCount, 3u);
	click(scn, {104.f, 114.f});
	EXPECT_FALSE(tree.nodes[0].expanded);
	EXPECT_EQ(list.itemCount, 2u);
	EXPECT_EQ(list.selectedIndex, -1);
	click(scn, {104.f, 114.f});
	EXPECT_TRUE(tree.nodes[0].expanded);
	EXPECT_EQ(list.itemCount, 3u);
	EXPECT_EQ(list.selectedIndex, -1);
}

TEST_F(HudTreeTest, aClickElsewhereOnARowSelectsIt) {
	scene::Scene scn;
	scn.status = scene::Scene::Status::Playing;
	const auto canvas = makeCanvas(scn);
	auto box = addTree(scn, canvas, {node("Root", 0, true), node("Leaf", 1, true), node("Other", 0, true)});
	auto& tree = box.getComponent<UiTree>();
	click(scn, {160.f, 140.f});
	EXPECT_EQ(box.getComponent<UiList>().selectedIndex, 1);
	EXPECT_TRUE(tree.nodes[0].expanded);
}

TEST_F(HudTreeTest, rightAndLeftUnfoldStepInFoldAndReturn) {
	scene::Scene scn;
	scn.status = scene::Scene::Status::Playing;
	const auto canvas = makeCanvas(scn);
	auto box = addTree(scn, canvas, {node("Root", 0, false), node("Leaf", 1, true), node("Other", 0, true)});
	auto& tree = box.getComponent<UiTree>();
	auto& list = box.getComponent<UiList>();
	tap(scn, input::key::Down);
	list.select(0);
	tap(scn, input::key::Right);
	EXPECT_TRUE(tree.nodes[0].expanded);
	EXPECT_EQ(list.itemCount, 3u);
	EXPECT_EQ(list.selectedIndex, 0);
	tap(scn, input::key::Right);
	EXPECT_EQ(list.selectedIndex, 1);
	tap(scn, input::key::Left);
	EXPECT_EQ(list.selectedIndex, 0);
	tap(scn, input::key::Left);
	EXPECT_FALSE(tree.nodes[0].expanded);
	EXPECT_EQ(list.itemCount, 2u);
	EXPECT_EQ(list.selectedIndex, 0);
}

TEST_F(HudTreeTest, theSelectionFollowsItsNodeWhenRowsVanish) {
	scene::Scene scn;
	scn.status = scene::Scene::Status::Playing;
	const auto canvas = makeCanvas(scn);
	auto box = addTree(scn, canvas, {node("Root", 0, true), node("Leaf", 1, true), node("Other", 0, true)});
	auto& list = box.getComponent<UiList>();
	list.select(1);
	click(scn, {104.f, 114.f});
	EXPECT_EQ(list.selectedIndex, 0);
	click(scn, {104.f, 114.f});
	EXPECT_EQ(list.selectedIndex, 0);
}

TEST_F(HudTreeTest, theSelectionFollowsItsNodeWhenRowsAppear) {
	scene::Scene scn;
	scn.status = scene::Scene::Status::Playing;
	const auto canvas = makeCanvas(scn);
	auto box = addTree(scn, canvas, {node("Root", 0, false), node("Leaf", 1, true), node("Other", 0, true)});
	auto& tree = box.getComponent<UiTree>();
	auto& list = box.getComponent<UiList>();
	list.select(1);
	click(scn, {104.f, 114.f});
	EXPECT_EQ(list.itemCount, 3u);
	EXPECT_EQ(list.selectedIndex, 2);
	EXPECT_EQ(tree.nodeOfRow(2).value_or(size_t{99}), 2u);
}

TEST(HudTree, detailIconAndColourFollowTheirNodeThroughAFold) {
	UiTree tree;
	tree.nodes = {node("Root", 0, true), node("Leaf", 1, true), node("Other", 0, true)};
	tree.nodes[1].detail = "42";
	tree.nodes[1].icon = "icons/leaf.png";
	tree.nodes[1].color = math::vec4{1.f, 0.f, 0.f, 1.f};
	UiList list;
	tree.rebuild(list);
	ASSERT_EQ(list.rows.size(), 3u);
	EXPECT_EQ(list.rows[1].detail, "42");
	EXPECT_EQ(list.rows[1].iconReference, "icons/leaf.png");
	ASSERT_TRUE(list.rows[1].color.has_value());
	EXPECT_FLOAT_EQ(list.rows[1].color->x(), 1.f);
	EXPECT_FLOAT_EQ(list.rows[1].color->y(), 0.f);
	EXPECT_FALSE(list.rows[0].color.has_value());
	EXPECT_TRUE(list.rows[0].detail.empty());
	EXPECT_TRUE(list.rows[0].iconReference.empty());

	tree.setExpanded(0, false);
	tree.rebuild(list);
	ASSERT_EQ(list.rows.size(), 2u);
	EXPECT_EQ(list.rows[1].text, "Other");
	EXPECT_TRUE(list.rows[1].detail.empty());
	EXPECT_TRUE(list.rows[1].iconReference.empty());
	EXPECT_FALSE(list.rows[1].color.has_value());

	tree.setExpanded(0, true);
	tree.rebuild(list);
	ASSERT_EQ(list.rows.size(), 3u);
	EXPECT_EQ(list.rows[1].text, "Leaf");
	EXPECT_EQ(list.rows[1].detail, "42");
	EXPECT_EQ(list.rows[1].iconReference, "icons/leaf.png");
	ASSERT_TRUE(list.rows[1].color.has_value());
	EXPECT_FLOAT_EQ(list.rows[1].color->x(), 1.f);
	EXPECT_FLOAT_EQ(list.rows[1].color->y(), 0.f);
}

TEST(HudTree, updateRowChangesOneShownNodeOnly) {
	UiTree tree;
	tree.nodes = {node("Root", 0, true), node("Leaf", 1, true), node("Other", 0, true)};
	UiList list;
	tree.rebuild(list);
	tree.nodes[1].detail = "7";
	tree.nodes[2].detail = "8";
	tree.updateRow(1, list);
	EXPECT_EQ(list.rows[1].detail, "7");
	EXPECT_TRUE(list.rows[2].detail.empty());
	tree.setExpanded(0, false);
	tree.rebuild(list);
	tree.updateRow(1, list);// hidden by the fold: nothing changes
	EXPECT_EQ(list.rows[1].text, "Other");
	EXPECT_EQ(list.rows[1].detail, "8");
}

TEST(HudTree, iconFrameAndColourReachTheRow) {
	UiTree tree;
	tree.nodes = {node("Root", 0, true), node("Leaf", 1, true)};
	tree.nodes[1].icon = "icons/sheet.png";
	tree.nodes[1].iconFrame = 3;
	tree.nodes[1].iconColor = math::vec4{0.f, 1.f, 0.f, 1.f};
	UiList list;
	tree.rebuild(list);
	ASSERT_EQ(list.rows.size(), 2u);
	EXPECT_EQ(list.iconColumns, 1u);
	EXPECT_EQ(list.rows[0].iconFrame, 0u);
	EXPECT_FALSE(list.rows[0].iconColor.has_value());
	EXPECT_EQ(list.rows[1].iconFrame, 3u);
	ASSERT_TRUE(list.rows[1].iconColor.has_value());
	EXPECT_FLOAT_EQ(list.rows[1].iconColor->y(), 1.f);
}
