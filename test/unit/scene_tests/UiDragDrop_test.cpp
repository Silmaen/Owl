/**
 * @file UiDragDrop_test.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/UiInputSystem.h>
#include <scene/component/components.h>

#include <cstdint>
#include <string>
#include <vector>

using namespace owl;
using scene::component::Canvas;
using scene::component::UiDragDrop;
using scene::component::UiList;
using scene::component::UiRect;
using scene::component::UiTable;

namespace {

constexpr math::vec2ui g_viewport{800u, 600u};

class UiDragDropTest : public ::testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		m_scene = mkShared<scene::Scene>();
		m_scene->status = scene::Scene::Status::Playing;
		m_canvas = m_scene->createEntity("Canvas");
		m_canvas.addComponent<Canvas>().scaleMode = Canvas::ScaleMode::ConstantPixels;
	}

	void TearDown() override { core::Log::invalidate(); }

	auto addWidget(const std::string& iName, const math::vec2& iPosition, const math::vec2& iSize) -> scene::Entity {
		auto widget = m_scene->createEntity(iName);
		auto& rect = widget.addComponent<UiRect>();
		rect.setAnchor(UiRect::Anchor::TopLeft);
		rect.pivot = {0.f, 0.f};
		rect.size = iSize;
		rect.anchorOffset = iPosition;
		m_scene->setParent(widget, m_canvas);
		return widget;
	}

	// A table at (100, 100): rows of 20 pixels, 4 apart, from y = 128.
	auto addTable() -> scene::Entity {
		auto widget = addWidget("Table", {100.f, 100.f}, {200.f, 160.f});
		auto& list = widget.addComponent<UiList>();
		list.rowHeight = 20.f;
		list.rowSpacing = 4.f;
		list.reorderable = true;
		auto& table = widget.addComponent<UiTable>();
		table.columns = {{.title = "Name", .weight = 1.f}};
		table.setRows({{"Iron"}, {"Copper"}, {"Gold"}, {"Brass"}}, list);
		return widget;
	}

	void play(const math::vec2& iPoint, const bool iPressed) const {
		scene::UiInputSystem::update(m_scene.get(), g_viewport, iPoint, iPressed, 0.f, {0.f, 0.f});
	}

	// Press on a point, move to another and release there.
	void drag(const math::vec2& iFrom, const math::vec2& iTo) const {
		play(iFrom, false);
		play(iFrom, true);
		play({iFrom.x(), iFrom.y() + 12.f}, true);
		play(iTo, true);
		play(iTo, false);
	}

	shared<scene::Scene> m_scene;
	scene::Entity m_canvas;
};

}// namespace

TEST_F(UiDragDropTest, ARowDraggedOntoAnotherMovesTheRowOfATable) {
	auto table = addTable();
	const auto& data = table.getComponent<UiTable>();
	// Row 0 spans 128 to 148, row 2 spans 176 to 196.
	drag({120.f, 138.f}, {120.f, 186.f});
	ASSERT_EQ(data.rows.size(), 4u);
	EXPECT_EQ(data.getCell(0, 0), "Copper");
	EXPECT_EQ(data.getCell(1, 0), "Gold");
	EXPECT_EQ(data.getCell(2, 0), "Iron");
	EXPECT_EQ(table.getComponent<UiList>().selectedIndex, 2);
	EXPECT_FALSE(m_scene->getUiInputState().dragDropActive);
}

TEST_F(UiDragDropTest, AShortMoveIsAClickNotADrag) {
	auto table = addTable();
	const auto& data = table.getComponent<UiTable>();
	play({120.f, 138.f}, false);
	play({120.f, 138.f}, true);
	play({123.f, 140.f}, true);
	EXPECT_FALSE(m_scene->getUiInputState().dragDropActive);
	play({123.f, 140.f}, false);
	EXPECT_EQ(data.getCell(0, 0), "Iron");
	EXPECT_EQ(table.getComponent<UiList>().selectedIndex, 0);
}

TEST_F(UiDragDropTest, TheDragCarriesItsPayloadAndBlocksTheWorld) {
	auto source = addWidget("Chip", {400.f, 100.f}, {60.f, 60.f});
	auto& drop = source.addComponent<UiDragDrop>();
	drop.dragSource = true;
	drop.payload = "token";
	play({420.f, 120.f}, false);
	play({420.f, 120.f}, true);
	play({480.f, 220.f}, true);
	const auto& state = m_scene->getUiInputState();
	EXPECT_TRUE(state.dragDropActive);
	EXPECT_EQ(state.dragDropPayload, "token");
	EXPECT_TRUE(state.consuming);
	play({480.f, 220.f}, false);
	EXPECT_FALSE(state.dragDropActive);
}

TEST_F(UiDragDropTest, ANameIsThePayloadWithoutOne) {
	auto source = addWidget("Chip", {400.f, 100.f}, {60.f, 60.f});
	source.addComponent<UiDragDrop>().dragSource = true;
	play({420.f, 120.f}, false);
	play({420.f, 120.f}, true);
	play({480.f, 220.f}, true);
	EXPECT_EQ(m_scene->getUiInputState().dragDropPayload, "Chip");
}

TEST_F(UiDragDropTest, ATargetAcceptsTheRightPayload) {
	UiDragDrop target;
	EXPECT_FALSE(target.accepting("job"));
	target.dropTarget = true;
	EXPECT_TRUE(target.accepting("job"));
	target.accepts = "job";
	EXPECT_TRUE(target.accepting("job"));
	EXPECT_FALSE(target.accepting("gem"));
}

TEST_F(UiDragDropTest, TheComponentsRoundTripThroughYaml) {
	const auto original = mkShared<scene::Scene>();
	auto widget = original->createEntity("Slot");
	auto& drop = widget.addComponent<UiDragDrop>();
	drop.dragSource = true;
	drop.dropTarget = true;
	drop.payload = "gem";
	drop.accepts = "gem";
	drop.onDropCallback = "on_slot_drop";
	drop.ghostColor = {0.1f, 0.2f, 0.3f, 0.4f};
	auto& list = widget.addComponent<UiList>();
	list.reorderable = true;
	list.onReorderCallback = "on_moved";
	const auto copy = scene::Scene::copy(original);
	const auto found = copy->findEntityByUUID(widget.getUUID());
	ASSERT_TRUE(found);
	const auto& loaded = found.getComponent<UiDragDrop>();
	EXPECT_TRUE(loaded.dragSource);
	EXPECT_TRUE(loaded.dropTarget);
	EXPECT_EQ(loaded.payload, "gem");
	EXPECT_EQ(loaded.accepts, "gem");
	EXPECT_EQ(loaded.onDropCallback, "on_slot_drop");
	EXPECT_FLOAT_EQ(loaded.ghostColor.z(), 0.3f);
	EXPECT_TRUE(found.getComponent<UiList>().reorderable);
	EXPECT_EQ(found.getComponent<UiList>().onReorderCallback, "on_moved");
}
