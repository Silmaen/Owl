/**
 * @file UiPlot_test.cpp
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

#include <cstddef>
#include <cstdint>
#include <vector>

using namespace owl;
using scene::component::UiPlot;

namespace {

class UiPlotTest : public ::testing::Test {
protected:
	void SetUp() override { core::Log::init(core::Log::Level::Off); }
	void TearDown() override { core::Log::invalidate(); }
};

}// namespace

TEST_F(UiPlotTest, AutomaticAxesFollowThePoints) {
	UiPlot plot;
	const auto first = plot.addSeries("a", {1.f, 0.f, 0.f, 1.f});
	const auto second = plot.addSeries("b", {0.f, 1.f, 0.f, 1.f});
	ASSERT_TRUE(plot.setPoints(first, {{0.f, 2.f}, {4.f, -1.f}}));
	ASSERT_TRUE(plot.addPoint(second, {10.f, 5.f}));
	const auto [xMin, xMax, yMin, yMax] = plot.getRange();
	EXPECT_FLOAT_EQ(xMin, 0.f);
	EXPECT_FLOAT_EQ(xMax, 10.f);
	EXPECT_FLOAT_EQ(yMin, -1.f);
	EXPECT_FLOAT_EQ(yMax, 5.f);
	EXPECT_FALSE(plot.setPoints(7, {}));
	EXPECT_FALSE(plot.addPoint(7, {0.f, 0.f}));
}

TEST_F(UiPlotTest, AFlatOrEmptyRangeIsWidened) {
	UiPlot plot;
	auto range = plot.getRange();
	EXPECT_LT(range[0], range[1]);
	EXPECT_LT(range[2], range[3]);
	const auto line = plot.addSeries("flat", {1.f, 1.f, 1.f, 1.f});
	plot.setPoints(line, {{3.f, 7.f}, {3.f, 7.f}});
	range = plot.getRange();
	EXPECT_FLOAT_EQ(range[0], 2.5f);
	EXPECT_FLOAT_EQ(range[1], 3.5f);
	EXPECT_FLOAT_EQ(range[2], 6.5f);
	EXPECT_FLOAT_EQ(range[3], 7.5f);
}

TEST_F(UiPlotTest, AFixedRangeFramesThePlot) {
	UiPlot plot;
	plot.autoRange = false;
	plot.xRange = {0.f, 6.f};
	plot.yRange = {-2.f, 2.f};
	const auto line = plot.addSeries("a", {1.f, 1.f, 1.f, 1.f});
	plot.setPoints(line, {{100.f, 100.f}});
	const auto range = plot.getRange();
	EXPECT_FLOAT_EQ(range[1], 6.f);
	EXPECT_FLOAT_EQ(range[2], -2.f);
}

TEST_F(UiPlotTest, TheLatestPointsAreKept) {
	UiPlot plot;
	plot.maxPoints = 3;
	const auto line = plot.addSeries("a", {1.f, 1.f, 1.f, 1.f});
	for (int i = 0; i < 10; ++i) plot.addPoint(line, {static_cast<float>(i), 0.f});
	ASSERT_EQ(plot.series[line].points.size(), 3u);
	EXPECT_FLOAT_EQ(plot.series[line].points.front().x(), 7.f);
	plot.setPoints(line, {{0.f, 0.f}, {1.f, 0.f}, {2.f, 0.f}, {3.f, 0.f}, {4.f, 0.f}});
	EXPECT_EQ(plot.series[line].points.size(), 3u);
	EXPECT_FLOAT_EQ(plot.series[line].points.front().x(), 2.f);
}

TEST_F(UiPlotTest, TicksAreEvenlySpaced) {
	const auto ticks = UiPlot::getTicks(0.f, 10.f, 5);
	ASSERT_EQ(ticks.size(), 6u);
	EXPECT_FLOAT_EQ(ticks[1], 2.f);
	EXPECT_FLOAT_EQ(ticks[5], 10.f);
	EXPECT_EQ(UiPlot::getTicks(1.f, 2.f, 0).size(), 2u);
}

TEST_F(UiPlotTest, ASegmentIsClippedToTheRectangle) {
	const math::vec2 low{0.f, 0.f};
	const math::vec2 high{10.f, 10.f};
	math::vec2 from{-5.f, 5.f};
	math::vec2 to{15.f, 5.f};
	ASSERT_TRUE(UiPlot::clipSegment(from, to, low, high));
	EXPECT_FLOAT_EQ(from.x(), 0.f);
	EXPECT_FLOAT_EQ(to.x(), 10.f);
	EXPECT_FLOAT_EQ(from.y(), 5.f);
	from = {2.f, 3.f};
	to = {4.f, 6.f};
	ASSERT_TRUE(UiPlot::clipSegment(from, to, low, high));
	EXPECT_FLOAT_EQ(from.x(), 2.f);
	EXPECT_FLOAT_EQ(to.y(), 6.f);
	from = {-5.f, -5.f};
	to = {-1.f, 20.f};
	EXPECT_FALSE(UiPlot::clipSegment(from, to, low, high));
	from = {-5.f, 15.f};
	to = {15.f, -5.f};
	ASSERT_TRUE(UiPlot::clipSegment(from, to, low, high));
	EXPECT_NEAR(from.x(), 0.f, 1e-4f);
	EXPECT_NEAR(from.y(), 10.f, 1e-4f);
	EXPECT_NEAR(to.x(), 10.f, 1e-4f);
}

TEST_F(UiPlotTest, APlotRoundTripsThroughYaml) {
	const auto original = mkShared<scene::Scene>();
	auto widget = original->createEntity("Plot");
	auto& plot = widget.addComponent<UiPlot>();
	const auto line = plot.addSeries("speed", {0.1f, 0.2f, 0.3f, 1.f});
	plot.series[line].width = 4.f;
	plot.setPoints(line, {{0.f, 1.f}, {1.f, 2.f}, {2.f, 4.f}});
	plot.autoRange = false;
	plot.xRange = {0.f, 5.f};
	plot.yRange = {-1.f, 9.f};
	plot.xTicks = 7;
	plot.yTicks = 3;
	plot.xLabel = "time";
	plot.yLabel = "m/s";
	plot.fontSize = 15.f;
	plot.showGrid = false;
	plot.showLegend = false;
	plot.maxPoints = 50;
	plot.axisColor = {0.9f, 0.8f, 0.7f, 1.f};
	const auto copy = scene::Scene::copy(original);
	const auto found = copy->findEntityByUUID(widget.getUUID());
	ASSERT_TRUE(found);
	ASSERT_TRUE(found.hasComponent<UiPlot>());
	const auto& loaded = found.getComponent<UiPlot>();
	ASSERT_EQ(loaded.series.size(), 1u);
	EXPECT_EQ(loaded.series[0].name, "speed");
	EXPECT_FLOAT_EQ(loaded.series[0].width, 4.f);
	ASSERT_EQ(loaded.series[0].points.size(), 3u);
	EXPECT_FLOAT_EQ(loaded.series[0].points[2].y(), 4.f);
	EXPECT_FALSE(loaded.autoRange);
	EXPECT_FLOAT_EQ(loaded.yRange.x(), -1.f);
	EXPECT_EQ(loaded.xTicks, 7u);
	EXPECT_EQ(loaded.yTicks, 3u);
	EXPECT_EQ(loaded.xLabel, "time");
	EXPECT_EQ(loaded.yLabel, "m/s");
	EXPECT_FLOAT_EQ(loaded.fontSize, 15.f);
	EXPECT_FALSE(loaded.showGrid);
	EXPECT_FALSE(loaded.showLegend);
	EXPECT_EQ(loaded.maxPoints, 50u);
	EXPECT_FLOAT_EQ(loaded.axisColor.y(), 0.8f);
}
