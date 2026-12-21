/**
 * @file SunOcclusion_test.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <renderer/SunOcclusion.h>

#include <array>
#include <cmath>

using namespace owl;
using namespace owl::renderer;

namespace {
constexpr double g_sunRadius = 0.01;
const math::vec3d g_toSun{0.0, 0.0, 1.0};
}// namespace

TEST(SunOcclusion, NothingInTheWayLeavesTheSunWhole) {
	EXPECT_FLOAT_EQ(computeSunVisibility({0.0, 0.0, 0.0}, g_toSun, g_sunRadius, {}), 1.f);
	// A sphere beside the line of the sun, and one behind the eye.
	const std::array occluders{SunOccluder{.centre = {500.0, 0.0, 1000.0}, .radius = 10.0},
							   SunOccluder{.centre = {0.0, 0.0, -1000.0}, .radius = 500.0}};
	EXPECT_FLOAT_EQ(computeSunVisibility({0.0, 0.0, 0.0}, g_toSun, g_sunRadius, occluders), 1.f);
}

TEST(SunOcclusion, ABodyLargerThanTheSunHidesItWhole) {
	const std::array occluders{SunOccluder{.centre = {0.0, 0.0, 1000.0}, .radius = 100.0}};
	EXPECT_FLOAT_EQ(computeSunVisibility({0.0, 0.0, 0.0}, g_toSun, g_sunRadius, occluders), 0.f);
	EXPECT_FLOAT_EQ(computeSunVisibility({0.0, 0.0, 0.0}, g_toSun, 0.0, occluders), 0.f);
}

TEST(SunOcclusion, ASmallBodyDimsTheSunByItsArea) {
	// Half the angular radius of the sun, in front of its centre: a quarter of the disc.
	const double radius = 1000.0 * std::sin(g_sunRadius * 0.5);
	const std::array occluders{SunOccluder{.centre = {0.0, 0.0, 1000.0}, .radius = radius}};
	EXPECT_NEAR(computeSunVisibility({0.0, 0.0, 0.0}, g_toSun, g_sunRadius, occluders), 0.75f, 1e-3f);
}

TEST(SunOcclusion, APartialEclipseIsBetweenLightAndShadow) {
	// A body of the size of the sun, offset by its radius: about 39 % of the disc covered.
	const double radius = 1000.0 * std::sin(g_sunRadius);
	const std::array occluders{SunOccluder{.centre = {1000.0 * std::tan(g_sunRadius), 0.0, 1000.0}, .radius = radius}};
	const float visible = computeSunVisibility({0.0, 0.0, 0.0}, g_toSun, g_sunRadius, occluders);
	EXPECT_NEAR(visible, 0.609f, 0.01f);
}

TEST(SunOcclusion, AnEyeInsideTheBodyIsNotEclipsedByIt) {
	const std::array occluders{SunOccluder{.centre = {0.0, 0.0, 0.0}, .radius = 100.0}};
	EXPECT_FLOAT_EQ(computeSunVisibility({0.0, 0.0, 10.0}, g_toSun, g_sunRadius, occluders), 1.f);
}
