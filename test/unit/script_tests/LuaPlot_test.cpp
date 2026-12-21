/**
 * @file LuaPlot_test.cpp
 * @author Silmaen
 * @date 21/12/2026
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
using scene::component::UiPlot;

namespace {

class LuaPlotTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		m_scene = mkShared<scene::Scene>();
		m_plot = m_scene->createEntity("Plot");
		m_plot.addComponent<UiPlot>().maxPoints = 4;
	}

	void TearDown() override { core::Log::invalidate(); }

	void run(const std::string& iSource) const {
		const script::ScriptInstance instance;
		instance.setScene(m_scene.get());
		const std::vector<uint8_t> data{iSource.begin(), iSource.end()};
		ASSERT_TRUE(instance.createFromBuffer(data, "lua_plot", 1));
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
	scene::Entity m_plot;
};

}// namespace

TEST_F(LuaPlotTest, ScriptsBuildAPlot) {
	run("function on_create()\n"
		"  local p = scene.find_entity('Plot')\n"
		"  local a = ui.plot_add_series(p, 'speed', 1, 0, 0)\n"
		"  local b = ui.plot_add_series(p)\n"
		"  gamestate.set('a', a)\n"
		"  gamestate.set('b', b)\n"
		"  ui.plot_set_points(p, a, {0, 1, 1, 3, 2, 5})\n"
		"  gamestate.set('count', ui.plot_get_count(p, a))\n"
		"  for i = 1, 6 do ui.plot_add_point(p, b, i, i * i) end\n"
		"  gamestate.set('capped', ui.plot_get_count(p, b))\n"
		"  local x0, x1, y0, y1 = ui.plot_get_range(p)\n"
		"  gamestate.set('x0', x0)\n"
		"  gamestate.set('x1', x1)\n"
		"  gamestate.set('y1', y1)\n"
		"  ui.plot_set_range(p, 0, 100, -5, 5)\n"
		"  local fixed0, fixed1 = ui.plot_get_range(p)\n"
		"  gamestate.set('fixed1', fixed1)\n"
		"  ui.plot_set_auto_range(p, true)\n"
		"  gamestate.set('missing', ui.plot_get_count(p, 9))\n"
		"end\n");
	EXPECT_EQ(getNumber("a"), 1.);
	EXPECT_EQ(getNumber("b"), 2.);
	EXPECT_EQ(getNumber("count"), 3.);
	EXPECT_EQ(getNumber("capped"), 4.);
	EXPECT_EQ(getNumber("x0"), 0.);
	EXPECT_EQ(getNumber("x1"), 6.);
	EXPECT_EQ(getNumber("y1"), 36.);
	EXPECT_EQ(getNumber("fixed1"), 100.);
	EXPECT_EQ(getNumber("missing"), 0.);
	const auto& plot = m_plot.getComponent<UiPlot>();
	ASSERT_EQ(plot.series.size(), 2u);
	EXPECT_EQ(plot.series[0].name, "speed");
	EXPECT_TRUE(plot.autoRange);
	EXPECT_FLOAT_EQ(plot.series[1].points.front().x(), 3.f);
	run("function on_create()\n  ui.plot_clear(scene.find_entity('Plot'))\nend\n");
	EXPECT_TRUE(m_plot.getComponent<UiPlot>().series.empty());
}
