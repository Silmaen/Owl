/**
 * @file Snapping_test.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <math/Snapping.h>

#include <numbers>

using namespace owl::math;

TEST(Snapping, AValueMovesToTheNearestGridLine) {
	EXPECT_FLOAT_EQ(snapToGrid(1.2f, 0.5f), 1.0f);
	EXPECT_FLOAT_EQ(snapToGrid(1.3f, 0.5f), 1.5f);
	EXPECT_FLOAT_EQ(snapToGrid(-1.3f, 0.5f), -1.5f);
	EXPECT_FLOAT_EQ(snapToGrid(1.2f, 0.5f, 0.25f), 1.25f);
	EXPECT_FLOAT_EQ(snapToGrid(1.234f, 0.f), 1.234f);
	EXPECT_FLOAT_EQ(snapToGrid(1.234f, -1.f), 1.234f);
}

TEST(Snapping, APointMovesToTheNearestNode) {
	const auto snapped = snapToGrid(vec3{1.1f, 2.6f, -0.4f}, 1.f, vec3{0.f, 0.f, 0.5f});
	EXPECT_FLOAT_EQ(snapped.x(), 1.f);
	EXPECT_FLOAT_EQ(snapped.y(), 3.f);
	EXPECT_FLOAT_EQ(snapped.z(), -0.5f);
}

TEST(Snapping, AnAngleMovesToTheNearestStep) {
	constexpr float step = std::numbers::pi_v<float> / 12.f;
	EXPECT_NEAR(snapAngle(0.30f, step), step, 1e-6f);
	EXPECT_NEAR(snapAngle(0.10f, step), 0.f, 1e-6f);
	EXPECT_NEAR(snapAngle(-0.30f, step), -step, 1e-6f);
	EXPECT_FLOAT_EQ(snapAngle(0.123f, 0.f), 0.123f);
}

TEST(Snapping, APointMovesOntoASurfaceAndLiftsAlongItsNormal) {
	const vec3 surfacePoint{0.f, 2.f, 0.f};
	const vec3 normal{0.f, 2.f, 0.f};
	const auto onSurface = snapToSurface(vec3{3.f, 5.f, -1.f}, surfacePoint, normal);
	EXPECT_FLOAT_EQ(onSurface.x(), 3.f);
	EXPECT_FLOAT_EQ(onSurface.y(), 2.f);
	EXPECT_FLOAT_EQ(onSurface.z(), -1.f);
	EXPECT_FLOAT_EQ(snapToSurface(vec3{3.f, 5.f, -1.f}, surfacePoint, normal, 0.5f).y(), 2.5f);
	EXPECT_EQ(snapToSurface(vec3{3.f, 5.f, -1.f}, surfacePoint, vec3{0.f, 0.f, 0.f}), (vec3{3.f, 5.f, -1.f}));
}
