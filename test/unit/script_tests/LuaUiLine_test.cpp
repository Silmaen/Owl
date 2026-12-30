/**
 * @file LuaUiLine_test.cpp
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/component/components.h>
#include <script/ScriptInstance.h>

#include <cstdint>
#include <string>
#include <variant>
#include <vector>

using namespace owl;
using scene::component::UiLine;
using scene::component::UiLineEnd;
using scene::component::UiRect;

namespace {

class LuaUiLineTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		m_scene = mkShared<scene::Scene>();
		m_line = m_scene->createEntity("Line");
		m_line.addComponent<UiLine>();
		m_widget = m_scene->createEntity("Widget");
		m_widget.addComponent<UiRect>();
		m_world = m_scene->createEntity("World");
	}

	void TearDown() override { core::Log::invalidate(); }

	void run(const std::string& iSource) const {
		const script::ScriptInstance instance;
		instance.setScene(m_scene.get());
		const std::vector<uint8_t> data{iSource.begin(), iSource.end()};
		ASSERT_TRUE(instance.createFromBuffer(data, "lua_line", 1));
		instance.onCreate();
	}

	[[nodiscard]] auto getNumber(const std::string& iKey) const -> double {
		const auto value = m_scene->getGameState().get(iKey);
		if (!value)
			return -1.;
		if (const auto* integer = std::get_if<int64_t>(&*value); integer != nullptr)
			return static_cast<double>(*integer);
		return static_cast<double>(std::get<float>(*value));
	}

	shared<scene::Scene> m_scene;
	scene::Entity m_line;
	scene::Entity m_widget;
	scene::Entity m_world;
};

}// namespace

TEST_F(LuaUiLineTest, SetsAndReadsPoints) {
	run("function on_create()\n"
		"  local l = scene.find_entity('Line')\n"
		"  gamestate.set('ok', ui.set_points(l, {0, 0, 10, 20, 30, 40}) and 1 or 0)\n"
		"  local points = ui.get_points(l)\n"
		"  gamestate.set('count', #points)\n"
		"  gamestate.set('last_y', points[6])\n"
		"  gamestate.set('missing', ui.set_points(scene.find_entity('Widget'), {1, 2}) and 1 or 0)\n"
		"end\n");
	EXPECT_EQ(getNumber("ok"), 1.);
	EXPECT_EQ(getNumber("count"), 6.);
	EXPECT_EQ(getNumber("last_y"), 40.);
	EXPECT_EQ(getNumber("missing"), 0.);
	const auto& line = m_line.getComponent<UiLine>();
	ASSERT_EQ(line.points.size(), 3u);
	EXPECT_FLOAT_EQ(line.points[1].y(), 20.f);
}

TEST_F(LuaUiLineTest, AttachesAndDetachesEnds) {
	run("function on_create()\n"
		"  local l = scene.find_entity('Line')\n"
		"  gamestate.set('widget', ui.line_attach(l, 'start', scene.find_entity('Widget'), 1, 0.5) and 1 or 0)\n"
		"  gamestate.set('entity', ui.line_attach(l, 'end', scene.find_entity('World'), 0, 2, 3) and 1 or 0)\n"
		"  gamestate.set('bad', ui.line_attach(l, 'middle', scene.find_entity('World')) and 1 or 0)\n"
		"  ui.line_detach(l, 'start')\n"
		"end\n");
	EXPECT_EQ(getNumber("widget"), 1.);
	EXPECT_EQ(getNumber("entity"), 1.);
	EXPECT_EQ(getNumber("bad"), 0.);
	const auto& line = m_line.getComponent<UiLine>();
	EXPECT_FALSE(line.start.isAttached());
	EXPECT_EQ(line.end.attach, UiLineEnd::Attach::Entity);
	EXPECT_EQ(line.end.target, m_world.getUUID());
	EXPECT_FLOAT_EQ(line.end.offset.y(), 2.f);
	EXPECT_FLOAT_EQ(line.end.offset.z(), 3.f);
}
