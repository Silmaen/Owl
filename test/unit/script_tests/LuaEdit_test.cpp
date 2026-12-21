/**
 * @file LuaEdit_test.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <scene/Scene.h>
#include <script/ScriptInstance.h>

#include <cstdint>
#include <string>
#include <variant>
#include <vector>

using namespace owl;

namespace {

class LuaEditTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		m_scene = mkShared<scene::Scene>();
	}

	void TearDown() override { core::Log::invalidate(); }

	void run(const std::string& iSource) const {
		const script::ScriptInstance instance;
		instance.setScene(m_scene.get());
		const std::vector<uint8_t> data{iSource.begin(), iSource.end()};
		ASSERT_TRUE(instance.createFromBuffer(data, "lua_edit", 1));
		instance.onCreate();
	}

	[[nodiscard]] auto getInt(const std::string& iKey) const -> int64_t {
		const auto value = m_scene->getGameState().get(iKey);
		return value ? std::get<int64_t>(*value) : -1;
	}

	shared<scene::Scene> m_scene;
};

}// namespace

TEST_F(LuaEditTest, EditsAreAppliedRevertedAndAppliedAgainByTheirFunctions) {
	run("function on_create()\n"
		"  local n = 0\n"
		"  edit.apply('add', function() n = n + 5 end, function() n = n - 5 end)\n"
		"  gamestate.set('after_apply', n)\n"
		"  edit.undo()\n"
		"  gamestate.set('after_undo', n)\n"
		"  gamestate.set('redo_name', edit.redo_name())\n"
		"  edit.redo()\n"
		"  gamestate.set('after_redo', n)\n"
		"  gamestate.set('can_redo', edit.can_redo())\n"
		"  local u, r = edit.count()\n"
		"  gamestate.set('undo_count', u)\n"
		"  gamestate.set('redo_count', r)\n"
		"end\n");
	EXPECT_EQ(getInt("after_apply"), 5);
	EXPECT_EQ(getInt("after_undo"), 0);
	EXPECT_EQ(getInt("after_redo"), 5);
	EXPECT_EQ(getInt("undo_count"), 1);
	EXPECT_EQ(getInt("redo_count"), 0);
	EXPECT_FALSE(std::get<bool>(*m_scene->getGameState().get("can_redo")));
	EXPECT_EQ(std::get<std::string>(*m_scene->getGameState().get("redo_name")), "add");
}

TEST_F(LuaEditTest, AGroupAndARecordedEditUndoTogether) {
	run("function on_create()\n"
		"  local log = ''\n"
		"  edit.begin_group('both')\n"
		"  edit.apply('a', function() log = log .. 'a' end, function() log = log .. 'A' end)\n"
		"  edit.record('b', function() log = log .. 'b' end, function() log = log .. 'B' end)\n"
		"  edit.end_group()\n"
		"  edit.undo()\n"
		"  gamestate.set('log', log)\n"
		"  gamestate.set('name', edit.undo_name())\n"
		"  gamestate.set('can', edit.can_undo())\n"
		"  edit.set_depth(1)\n"
		"  edit.clear()\n"
		"  gamestate.set('cleared', edit.can_redo())\n"
		"end\n");
	EXPECT_EQ(std::get<std::string>(*m_scene->getGameState().get("log")), "aBA");
	EXPECT_TRUE(std::get<std::string>(*m_scene->getGameState().get("name")).empty());
	EXPECT_FALSE(std::get<bool>(*m_scene->getGameState().get("can")));
	EXPECT_FALSE(std::get<bool>(*m_scene->getGameState().get("cleared")));
}

TEST_F(LuaEditTest, SnappingMovesPointsAnglesAndSurfaces) {
	run("function on_create()\n"
		"  local x, y, z = edit.snap_grid(1.2, 2.7, -0.4, 0.5)\n"
		"  gamestate.set('grid', x .. ',' .. y .. ',' .. z)\n"
		"  gamestate.set('angle', edit.snap_angle(0.7, 0.5))\n"
		"  local sx, sy, sz = edit.snap_surface(3, 5, 1, 0, 2, 0, 0, 1, 0, 0.5)\n"
		"  gamestate.set('surface', sx .. ',' .. sy .. ',' .. sz)\n"
		"  gamestate.set('no_mesh', edit.pick_mesh(10, 10) == nil)\n"
		"end\n");
	EXPECT_EQ(std::get<std::string>(*m_scene->getGameState().get("grid")), "1,2.5,-0.5");
	EXPECT_NEAR(std::get<float>(*m_scene->getGameState().get("angle")), 0.5f, 1e-5f);
	EXPECT_EQ(std::get<std::string>(*m_scene->getGameState().get("surface")), "3,2.5,1");
	EXPECT_TRUE(std::get<bool>(*m_scene->getGameState().get("no_mesh")));
}
