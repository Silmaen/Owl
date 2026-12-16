/**
 * @file CanvasView_test.cpp
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <gui/widgets/CanvasView.h>

#include <gtest/gtest.h>

#include <array>

using namespace owl::gui::widgets;

TEST(CanvasView, ScreenAndCanvasPointsRoundTrip) {
	CanvasView view;
	view.zoom = 1.5f;
	view.offset = {10.f, -20.f};
	const std::array origin{100.f, 50.f};
	const auto screen = view.toScreen(origin, {30.f, 40.f});
	const auto back = view.toCanvas(origin, screen);
	EXPECT_FLOAT_EQ(back[0], 30.f);
	EXPECT_FLOAT_EQ(back[1], 40.f);
	EXPECT_FLOAT_EQ(screen[0], 100.f + (30.f + 10.f) * 1.5f);
}

TEST(CanvasView, WheelZoomKeepsThePointUnderTheCursor) {
	CanvasView view;
	const std::array origin{0.f, 0.f};
	const std::array cursor{200.f, 120.f};
	const auto before = view.toCanvas(origin, cursor);
	view.zoomAt(origin, cursor, 2.f);
	EXPECT_GT(view.zoom, 1.f);
	const auto after = view.toCanvas(origin, cursor);
	EXPECT_NEAR(after[0], before[0], 1e-3f);
	EXPECT_NEAR(after[1], before[1], 1e-3f);
}

TEST(CanvasView, ZoomStaysInRange) {
	CanvasView view;
	view.zoomAt({0.f, 0.f}, {0.f, 0.f}, 100.f);
	EXPECT_FLOAT_EQ(view.zoom, CanvasView::maxZoom);
	view.zoomAt({0.f, 0.f}, {0.f, 0.f}, -100.f);
	EXPECT_FLOAT_EQ(view.zoom, CanvasView::minZoom);
}

TEST(CanvasView, PanMovesByScreenPixelsAtTheZoom) {
	CanvasView view;
	view.zoom = 2.f;
	view.offset = {0.f, 0.f};
	view.pan({10.f, -4.f});
	EXPECT_FLOAT_EQ(view.offset[0], 5.f);
	EXPECT_FLOAT_EQ(view.offset[1], -2.f);
}

TEST(CanvasView, FitCentresTheContentAndNeverMagnifies) {
	CanvasView view;
	view.fitTo({0.f, 0.f, 100.f, 50.f}, {800.f, 600.f});
	EXPECT_FLOAT_EQ(view.zoom, CanvasView::maxFitZoom);
	const auto centre = view.toScreen({0.f, 0.f}, {50.f, 25.f});
	EXPECT_NEAR(centre[0], 400.f, 1e-3f);
	EXPECT_NEAR(centre[1], 300.f, 1e-3f);
	view.fitTo({0.f, 0.f, 10000.f, 10000.f}, {800.f, 600.f});
	EXPECT_FLOAT_EQ(view.zoom, CanvasView::minFitZoom);
}

TEST(CanvasView, CenterOnKeepsTheZoom) {
	CanvasView view;
	view.zoom = 0.5f;
	view.centerOn({100.f, 100.f, 200.f, 200.f}, {400.f, 400.f});
	EXPECT_FLOAT_EQ(view.zoom, 0.5f);
	const auto centre = view.toScreen({0.f, 0.f}, {150.f, 150.f});
	EXPECT_NEAR(centre[0], 200.f, 1e-3f);
	EXPECT_NEAR(centre[1], 200.f, 1e-3f);
}
