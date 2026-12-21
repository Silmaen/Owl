/**
 * @file UiTable_test.cpp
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
#include <scene/ui/HudLayout.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

using namespace owl;
using scene::component::Canvas;
using scene::component::UiList;
using scene::component::UiRect;
using scene::component::UiTable;

namespace {

constexpr math::vec2ui g_viewport{800u, 600u};

class UiTableTest : public ::testing::Test {
protected:
	void SetUp() override { core::Log::init(core::Log::Level::Off); }
	void TearDown() override { core::Log::invalidate(); }
};

// A table at (100, 100), 200 x 160: a header of 28 pixels, then rows of 20 pixels 4 apart from y = 128.
auto makeTable(scene::Scene& ioScene) -> scene::Entity {
	auto canvas = ioScene.createEntity("Canvas");
	canvas.addComponent<Canvas>().scaleMode = Canvas::ScaleMode::ConstantPixels;
	auto widget = ioScene.createEntity("Table");
	auto& rect = widget.addComponent<UiRect>();
	rect.setAnchor(UiRect::Anchor::TopLeft);
	rect.pivot = {0.f, 0.f};
	rect.size = {200.f, 160.f};
	rect.anchorOffset = {100.f, 100.f};
	ioScene.setParent(widget, canvas);
	auto& list = widget.addComponent<UiList>();
	list.rowHeight = 20.f;
	list.rowSpacing = 4.f;
	auto& table = widget.addComponent<UiTable>();
	table.columns = {{.title = "Name", .weight = 1.f}, {.title = "Qty", .weight = 1.f}};
	table.setRows({{"Iron", "12"}, {"Copper", "7"}, {"gold", "30"}, {"Brass", "9"}}, list);
	return widget;
}

void play(scene::Scene& ioScene, const math::vec2& iPoint, const bool iPressed = false) {
	scene::UiInputSystem::update(&ioScene, g_viewport, iPoint, iPressed, 0.f, {0.f, 0.f});
}

void click(scene::Scene& ioScene, const math::vec2& iPoint) {
	play(ioScene, iPoint);
	play(ioScene, iPoint, true);
	play(ioScene, iPoint, false);
}

auto firstColumn(const UiTable& iTable) -> std::vector<std::string> {
	std::vector<std::string> names;
	for (size_t row = 0; row < iTable.rows.size(); ++row) names.push_back(iTable.getCell(row, 0));
	return names;
}

}// namespace

TEST_F(UiTableTest, AddingATableAddsItsList) {
	scene::Scene scn;
	auto entity = scn.createEntity("Table");
	entity.addComponent<UiTable>();
	EXPECT_TRUE(entity.hasComponent<UiList>());
}

TEST_F(UiTableTest, SortingOrdersTextWithoutCaseAndNumbersAsNumbers) {
	scene::Scene scn;
	auto table = makeTable(scn);
	auto& data = table.getComponent<UiTable>();
	auto& list = table.getComponent<UiList>();
	data.sortBy(0, true, list);
	EXPECT_EQ(firstColumn(data), (std::vector<std::string>{"Brass", "Copper", "gold", "Iron"}));
	data.sortBy(1, true, list);
	EXPECT_EQ(data.getCell(0, 1), "7");
	EXPECT_EQ(data.getCell(3, 1), "30");
	data.sortBy(1, false, list);
	EXPECT_EQ(data.getCell(0, 1), "30");
	data.sortBy(-1, true, list);
	EXPECT_EQ(firstColumn(data), (std::vector<std::string>{"Iron", "Copper", "gold", "Brass"}));
}

TEST_F(UiTableTest, TheSelectedRowFollowsTheSort) {
	scene::Scene scn;
	auto table = makeTable(scn);
	auto& data = table.getComponent<UiTable>();
	auto& list = table.getComponent<UiList>();
	EXPECT_TRUE(data.selectRow(2, list));
	EXPECT_EQ(list.selectedIndex, 2);
	data.sortBy(0, true, list);
	EXPECT_EQ(list.selectedIndex, 2);
	ASSERT_TRUE(data.getSelectedRow(list).has_value());
	EXPECT_EQ(*data.getSelectedRow(list), 2u);
	data.sortBy(1, true, list);
	EXPECT_EQ(list.selectedIndex, 3);
	EXPECT_EQ(*data.getSelectedRow(list), 2u);
	EXPECT_FALSE(data.selectRow(40, list) && list.selectedIndex >= 0);
}

TEST_F(UiTableTest, AHeaderClickSortsThenFlipsAndARowClickSelects) {
	scene::Scene scn;
	scn.status = scene::Scene::Status::Playing;
	auto table = makeTable(scn);
	const auto& data = table.getComponent<UiTable>();
	const auto& list = table.getComponent<UiList>();
	click(scn, {120.f, 110.f});
	EXPECT_EQ(data.sortColumn, 0);
	EXPECT_TRUE(data.sortAscending);
	EXPECT_EQ(data.getCell(0, 0), "Brass");
	click(scn, {120.f, 110.f});
	EXPECT_FALSE(data.sortAscending);
	EXPECT_EQ(data.getCell(0, 0), "Iron");
	click(scn, {250.f, 110.f});
	EXPECT_EQ(data.sortColumn, 1);
	EXPECT_EQ(data.getCell(0, 1), "7");
	click(scn, {120.f, 135.f});
	EXPECT_EQ(list.selectedIndex, 0);
	EXPECT_EQ(*data.getSelectedRow(list), 1u);
}

TEST_F(UiTableTest, AnUnsortableColumnIgnoresItsHeader) {
	scene::Scene scn;
	scn.status = scene::Scene::Status::Playing;
	auto table = makeTable(scn);
	auto& data = table.getComponent<UiTable>();
	data.columns[0].sortable = false;
	click(scn, {120.f, 110.f});
	EXPECT_EQ(data.sortColumn, -1);
}

TEST_F(UiTableTest, TheHeaderTakesRoomFromTheRows) {
	scene::Scene scn;
	auto table = makeTable(scn);
	auto& layout = scn.getHudLayout();
	layout.compute(scn, g_viewport, false);
	const auto* node = layout.findNode(static_cast<entt::entity>(table));
	ASSERT_NE(node, nullptr);
	const auto& scroll = layout.getScrolls()[node->scroll];
	EXPECT_FLOAT_EQ(scroll.headerHeight, 28.f);
	EXPECT_FLOAT_EQ(scroll.geometry.viewport.position.y(), 128.f);
	EXPECT_FLOAT_EQ(scroll.geometry.viewport.size.y(), 132.f);
}

TEST_F(UiTableTest, ColumnsSharetheWidthByWeight) {
	UiTable table;
	table.columns = {{.title = "a", .weight = 1.f}, {.title = "b", .weight = 3.f}};
	const auto edges = table.getColumnEdges(400.f);
	ASSERT_EQ(edges.size(), 3u);
	EXPECT_FLOAT_EQ(edges[0], 0.f);
	EXPECT_FLOAT_EQ(edges[1], 100.f);
	EXPECT_FLOAT_EQ(edges[2], 400.f);
}

TEST_F(UiTableTest, ATableRoundTripsThroughYaml) {
	const auto original = mkShared<scene::Scene>();
	auto table = makeTable(*original);
	auto& data = table.getComponent<UiTable>();
	data.columns[1].alignment = owl::data::fonts::HorizontalAlignment::Right;
	data.columns[1].sortable = false;
	data.headerHeight = 33.f;
	data.headerColor = {0.1f, 0.2f, 0.3f, 1.f};
	data.sortColumn = 0;
	data.sortAscending = false;
	data.onSortCallback = "on_sorted";
	data.onSelectCallback = "on_picked";
	const auto copy = scene::Scene::copy(original);
	const auto found = copy->findEntityByUUID(table.getUUID());
	ASSERT_TRUE(found);
	ASSERT_TRUE(found.hasComponent<UiTable>());
	const auto& loaded = found.getComponent<UiTable>();
	ASSERT_EQ(loaded.columns.size(), 2u);
	EXPECT_EQ(loaded.columns[0].title, "Name");
	EXPECT_EQ(loaded.columns[1].alignment, owl::data::fonts::HorizontalAlignment::Right);
	EXPECT_FALSE(loaded.columns[1].sortable);
	EXPECT_FLOAT_EQ(loaded.headerHeight, 33.f);
	EXPECT_FLOAT_EQ(loaded.headerColor.y(), 0.2f);
	EXPECT_EQ(loaded.sortColumn, 0);
	EXPECT_FALSE(loaded.sortAscending);
	EXPECT_EQ(loaded.onSortCallback, "on_sorted");
	EXPECT_EQ(loaded.onSelectCallback, "on_picked");
	ASSERT_EQ(loaded.rows.size(), 4u);
	EXPECT_EQ(loaded.rows[2][0], "gold");
	auto& list = found.getComponent<UiList>();
	scene::Scene::copy(copy);
	EXPECT_EQ(list.itemCount, 4u);
}
