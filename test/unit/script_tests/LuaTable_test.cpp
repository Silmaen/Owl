/**
 * @file LuaTable_test.cpp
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
#include <script/ScriptInstance.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <variant>
#include <vector>

using namespace owl;
using scene::component::Canvas;
using scene::component::UiList;
using scene::component::UiRect;
using scene::component::UiTable;

namespace {

constexpr math::vec2ui g_viewport{800u, 600u};

class LuaTableTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		m_scene = mkShared<scene::Scene>();
		auto canvas = m_scene->createEntity("Canvas");
		canvas.addComponent<Canvas>().scaleMode = Canvas::ScaleMode::ConstantPixels;
		m_table = m_scene->createEntity("Table");
		auto& rect = m_table.addComponent<UiRect>();
		rect.setAnchor(UiRect::Anchor::TopLeft);
		rect.pivot = {0.f, 0.f};
		rect.size = {200.f, 160.f};
		rect.anchorOffset = {100.f, 100.f};
		m_scene->setParent(m_table, canvas);
		auto& list = m_table.addComponent<UiList>();
		list.rowHeight = 20.f;
		list.rowSpacing = 4.f;
		auto& table = m_table.addComponent<UiTable>();
		table.onSortCallback = "on_sorted";
		table.onSelectCallback = "on_picked";
	}

	void TearDown() override { core::Log::invalidate(); }

	void run(const std::string& iSource) const {
		const script::ScriptInstance instance;
		instance.setScene(m_scene.get());
		const std::vector<uint8_t> data{iSource.begin(), iSource.end()};
		ASSERT_TRUE(instance.createFromBuffer(data, "lua_table", 1));
		instance.onCreate();
	}

	[[nodiscard]] auto getInt(const std::string& iKey) const -> int64_t {
		const auto value = m_scene->getGameState().get(iKey);
		return value ? std::get<int64_t>(*value) : -1;
	}

	shared<scene::Scene> m_scene;
	scene::Entity m_table;
};

}// namespace

TEST_F(LuaTableTest, ScriptsFillSortAndSelectATable) {
	run("function on_create()\n"
		"  local t = scene.find_entity('Table')\n"
		"  ui.table_set_columns(t, {'Item', {title = 'Qty', weight = 2, align = 'right'}})\n"
		"  ui.table_set_rows(t, {{'Iron', 12}, {'Copper', 7}, {'Gold', 30}})\n"
		"  gamestate.set('count', ui.table_get_count(t))\n"
		"  ui.table_sort(t, 2, false)\n"
		"  local col, asc = ui.table_get_sort(t)\n"
		"  gamestate.set('col', col)\n"
		"  gamestate.set('asc', asc)\n"
		"  ui.table_select(t, 2)\n"
		"  gamestate.set('selected', ui.table_get_selected(t))\n"
		"  gamestate.set('list_selected', ui.list_get_selected(t))\n"
		"  ui.table_set_cell(t, 2, 2, 99)\n"
		"  local row = ui.table_get_row(t, 2)\n"
		"  gamestate.set('cell', row[2])\n"
		"  gamestate.set('first', ui.table_get_row(t, 1)[1])\n"
		"  gamestate.set('missing', ui.table_get_row(t, 9) == nil)\n"
		"end\n");
	EXPECT_EQ(getInt("count"), 3);
	EXPECT_EQ(getInt("col"), 2);
	EXPECT_FALSE(std::get<bool>(*m_scene->getGameState().get("asc")));
	EXPECT_EQ(getInt("selected"), 2);
	EXPECT_EQ(getInt("list_selected"), 3);
	EXPECT_EQ(std::get<std::string>(*m_scene->getGameState().get("cell")), "99");
	EXPECT_EQ(std::get<std::string>(*m_scene->getGameState().get("first")), "Iron");
	EXPECT_TRUE(std::get<bool>(*m_scene->getGameState().get("missing")));
	const auto& table = m_table.getComponent<UiTable>();
	EXPECT_EQ(table.columns.size(), 2u);
	EXPECT_EQ(table.columns[1].alignment, data::fonts::HorizontalAlignment::Right);
}

TEST_F(LuaTableTest, TheSortAndSelectionEventsReachTheScript) {
	const auto dir = std::filesystem::temp_directory_path() / "owl_lua_table_events";
	std::filesystem::create_directories(dir);
	const auto path = dir / "scene.lua";
	{
		std::ofstream file(path);
		file << "function on_sorted()\n"
				"  gamestate.set('sorted_column', _sort_column)\n"
				"  gamestate.set('sorted_ascending', _sort_ascending)\n"
				"end\n"
				"function on_picked()\n"
				"  gamestate.set('picked', _selected_row)\n"
				"end\n";
	}
	m_scene->getSceneScript().scriptPath = path.string();
	auto& table = m_table.getComponent<UiTable>();
	table.setRows({{"Iron", "12"}, {"Copper", "7"}, {"Gold", "30"}}, m_table.getComponent<UiList>());
	m_scene->status = scene::Scene::Status::Playing;
	m_scene->onStartRuntime();
	const auto press = [this](const math::vec2& iPoint) -> void {
		scene::UiInputSystem::update(m_scene.get(), g_viewport, iPoint, false, 0.f, {0.f, 0.f});
		scene::UiInputSystem::update(m_scene.get(), g_viewport, iPoint, true, 0.f, {0.f, 0.f});
		scene::UiInputSystem::update(m_scene.get(), g_viewport, iPoint, false, 0.f, {0.f, 0.f});
	};
	press({250.f, 110.f});
	EXPECT_EQ(getInt("sorted_column"), 2);
	EXPECT_TRUE(std::get<bool>(*m_scene->getGameState().get("sorted_ascending")));
	press({120.f, 135.f});
	EXPECT_EQ(getInt("picked"), 2);
	m_scene->onEndRuntime();
	std::filesystem::remove_all(dir);
}
