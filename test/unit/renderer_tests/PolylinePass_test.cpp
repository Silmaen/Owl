/**
 * @file PolylinePass_test.cpp
 * @author Silmaen
 * @date 13/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <math/matrixCreation.h>
#include <renderer/utils/PolylinePass.h>

#include <cstdint>
#include <vector>

using namespace owl;
using namespace owl::renderer;

namespace {
// A camera at x = 1000 looking down -z.
auto viewAt(const float iX) -> math::mat4 {
	math::mat4 view = math::identity<float, 4>();
	view(0, 3) = -iX;
	return view;
}
}// namespace

TEST(PolylinePass, PointsAreMadeRelativeToTheCameraInDoublePrecision) {
	utils::PolylinePass pass;
	pass.begin(math::identity<float, 4>(), viewAt(1000.f));
	// Ten thousand kilometres away, a metre apart: float positions would merge them.
	const std::vector<math::vec3d> points{{1.0e7 + 1000.0, 0.0, 0.0}, {1.0e7 + 1001.0, 0.0, 0.0}};
	PolylineDrawSettings settings;
	settings.origin = {1.0e7, 0.0, 0.0};
	ASSERT_TRUE(pass.push(points, settings));
	const auto staged = pass.getStagedPoints();
	// Open line: one neighbour before, the points, one after.
	ASSERT_EQ(staged.size(), 4u);
	EXPECT_FLOAT_EQ(staged[1].x(), 0.f);
	EXPECT_FLOAT_EQ(staged[2].x(), 1.f);
	EXPECT_FLOAT_EQ(staged[0].x(), staged[1].x());
	EXPECT_FLOAT_EQ(staged[3].x(), staged[2].x());
}

TEST(PolylinePass, ClosedLineWrapsItsNeighbours) {
	utils::PolylinePass pass;
	pass.begin(math::identity<float, 4>(), math::identity<float, 4>());
	const std::vector<math::vec3d> square{{0.0, 0.0, 0.0}, {1.0, 0.0, 0.0}, {1.0, 1.0, 0.0}, {0.0, 1.0, 0.0}};
	PolylineDrawSettings settings;
	settings.closed = true;
	ASSERT_TRUE(pass.push(square, settings));
	const auto staged = pass.getStagedPoints();
	ASSERT_EQ(staged.size(), 7u);
	EXPECT_FLOAT_EQ(staged[0].y(), 1.f);// the last point, before the first
	EXPECT_FLOAT_EQ(staged[5].x(), 0.f);// the first point again
	EXPECT_FLOAT_EQ(staged[6].x(), 1.f);// then the second
}

TEST(PolylinePass, LocalPointsFollowTheModel) {
	utils::PolylinePass pass;
	pass.begin(math::identity<float, 4>(), math::identity<float, 4>());
	math::mat4 model = math::identity<float, 4>();
	model(1, 3) = 5.f;
	PolylineDrawSettings settings;
	settings.model = model;
	const std::vector<math::vec3d> points{{0.0, 0.0, 0.0}, {2.0, 0.0, 0.0}};
	ASSERT_TRUE(pass.push(points, settings));
	EXPECT_FLOAT_EQ(pass.getStagedPoints()[2].x(), 2.f);
	EXPECT_FLOAT_EQ(pass.getStagedPoints()[2].y(), 5.f);
}

TEST(PolylinePass, ShortLinesAreRefusedAndTheQueueRestartsEachFrame) {
	utils::PolylinePass pass;
	pass.begin(math::identity<float, 4>(), math::identity<float, 4>());
	const std::vector<math::vec3d> one{{0.0, 0.0, 0.0}};
	EXPECT_FALSE(pass.push(one, {}));
	const std::vector<math::vec3d> two{{0.0, 0.0, 0.0}, {1.0, 0.0, 0.0}};
	EXPECT_TRUE(pass.push(two, {}));
	EXPECT_EQ(pass.getQueuedCount(), 1u);
	pass.begin(math::identity<float, 4>(), math::identity<float, 4>());
	EXPECT_EQ(pass.getQueuedCount(), 0u);
	EXPECT_TRUE(pass.getStagedPoints().empty());
}

TEST(PolylinePass, TheMatrixFollowsTheClipSpaceOfTheDevice) {
	utils::PolylinePass pass;
	const auto projection = math::perspectiveReversedZ(1.f, 1.5f, 0.1f, 1000.f);
	pass.begin(projection, viewAt(1000.f));
	const math::mat4 openGl = pass.getViewProjection();
	pass.begin(projection, viewAt(1000.f), ClipSpace::Vulkan);
	const math::mat4 vulkan = pass.getViewProjection();
	for (uint8_t column = 0; column < 4; ++column) {
		EXPECT_FLOAT_EQ(vulkan(0, column), openGl(0, column));
		EXPECT_FLOAT_EQ(vulkan(1, column), -openGl(1, column));
		EXPECT_FLOAT_EQ(vulkan(2, column), openGl(2, column));
	}
	// The view translation stays out: the points are relative to the camera.
	EXPECT_FLOAT_EQ(openGl(0, 3), 0.f);
	EXPECT_FLOAT_EQ(openGl(1, 3), 0.f);
}

TEST(PolylinePass, DashesInWorldUnitsFollowTheLengthOfTheLine) {
	utils::PolylinePass pass;
	pass.begin(math::perspectiveReversedZ(1.f, 1.5f, 0.1f, 1000.f), math::identity<float, 4>());
	const std::vector<math::vec3d> points{{0.0, 0.0, -5.0}, {3.0, 0.0, -5.0}, {3.0, 4.0, -5.0}};
	PolylineDrawSettings settings;
	settings.dashLength = 1.5f;
	settings.gapLength = 0.5f;
	ASSERT_TRUE(pass.push(points, settings));
	const auto staged = pass.getStagedPoints();
	EXPECT_FLOAT_EQ(staged[1].w(), 0.f);
	EXPECT_FLOAT_EQ(staged[2].w(), 1.5f);
	EXPECT_FLOAT_EQ(staged[3].w(), 3.5f);
}

TEST(PolylinePass, DashesInPixelsFollowTheScreen) {
	utils::PolylinePass pass;
	pass.begin(math::perspectiveReversedZ(1.57079632679f, 1.f, 0.1f, 1000.f), math::identity<float, 4>());
	PolylineDrawSettings settings;
	settings.screenWidth = true;
	settings.viewportHeight = 200.f;
	settings.dashLength = 6.f;
	settings.gapLength = 4.f;
	// Half the height of the view at two depths: a hundred pixels each.
	const std::vector<math::vec3d> close{{0.0, 0.0, -1.0}, {0.0, 1.0, -1.0}};
	const std::vector<math::vec3d> far{{0.0, 0.0, -50.0}, {0.0, 50.0, -50.0}};
	// The far end lies behind the eye: the length stays finite.
	const std::vector<math::vec3d> behind{{0.0, 1.0, -5.0}, {0.0, 1.0, 5.0}};
	ASSERT_TRUE(pass.push(close, settings));
	ASSERT_TRUE(pass.push(far, settings));
	ASSERT_TRUE(pass.push(behind, settings));
	const auto staged = pass.getStagedPoints();
	EXPECT_NEAR(staged[2].w(), 10.f, 1e-3f);
	EXPECT_NEAR(staged[6].w(), 10.f, 1e-3f);
	EXPECT_GT(staged[10].w(), 0.f);
	EXPECT_LT(staged[10].w(), 1000.f);
}

TEST(PolylinePass, AClosedDashedLineHoldsWholePeriods) {
	utils::PolylinePass pass;
	pass.begin(math::identity<float, 4>(), math::identity<float, 4>());
	const std::vector<math::vec3d> square{{0.0, 0.0, 0.0}, {1.0, 0.0, 0.0}, {1.0, 1.0, 0.0}, {0.0, 1.0, 0.0}};
	PolylineDrawSettings settings;
	settings.closed = true;
	settings.dashLength = 0.4f;
	settings.gapLength = 0.3f;
	ASSERT_TRUE(pass.push(square, settings));
	EXPECT_FLOAT_EQ(pass.getStagedPoints()[5].w(), 6.f);
}
