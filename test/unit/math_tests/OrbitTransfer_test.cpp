/**
 * @file OrbitTransfer_test.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <math/OrbitTransfer.h>

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>

using namespace owl::math;

namespace {

constexpr double g_EarthMu = 398600.4418;

auto circular(const double iRadius, const double iAngle, const double iMu) -> OrbitState {
	const double speed = std::sqrt(iMu / iRadius);
	return {.position = {iRadius * std::cos(iAngle), iRadius * std::sin(iAngle), 0.0},
			.velocity = {-speed * std::sin(iAngle), speed * std::cos(iAngle), 0.0}};
}

void expectVector(const vec3d& iActual, const vec3d& iExpected, const double iTolerance) {
	EXPECT_NEAR(iActual.x(), iExpected.x(), iTolerance);
	EXPECT_NEAR(iActual.y(), iExpected.y(), iTolerance);
	EXPECT_NEAR(iActual.z(), iExpected.z(), iTolerance);
}

void expectRoundTrip(const vec3d& iFrom, const vec3d& iTo, const double iSeconds, const bool iLongWay) {
	const auto solution = solveLambert(iFrom, iTo, iSeconds, g_EarthMu, iLongWay);
	ASSERT_TRUE(solution.has_value());
	const auto arrival =
			propagateKepler({.position = iFrom, .velocity = solution->departureVelocity}, g_EarthMu, iSeconds);
	expectVector(arrival.position, iTo, 1e-6 * iTo.norm());
	expectVector(arrival.velocity, solution->arrivalVelocity, 1e-6 * solution->arrivalVelocity.norm());
}

}// namespace

TEST(OrbitTransfer, LambertMatchesTheValladoExample) {
	const vec3d from{15945.34, 0.0, 0.0};
	const vec3d to{12214.83899, 10249.46731, 0.0};
	const auto solution = solveLambert(from, to, 76.0 * 60.0, g_EarthMu);
	ASSERT_TRUE(solution.has_value());
	expectVector(solution->departureVelocity, {2.058913, 2.915965, 0.0}, 1e-4);
	expectVector(solution->arrivalVelocity, {-3.451565, 0.910315, 0.0}, 1e-4);
}

TEST(OrbitTransfer, LambertRoundTripShortAndLongWay) {
	const vec3d from{7000.0, 0.0, 0.0};
	const vec3d to{0.0, -7000.0, 0.0};
	expectRoundTrip(from, to, 1500.0, false);
	// Long way: the arc turns counter-clockwise (positive z) through 270 degrees.
	expectRoundTrip(from, to, 5000.0, true);
	const auto longWay = solveLambert(from, to, 5000.0, g_EarthMu, true);
	ASSERT_TRUE(longWay.has_value());
	EXPECT_GT(longWay->departureVelocity.y(), 0.0);
}

TEST(OrbitTransfer, LambertHyperbolicArcForAShortTime) {
	const vec3d from{7000.0, 0.0, 0.0};
	const vec3d to{0.0, 7000.0, 0.0};
	const auto solution = solveLambert(from, to, 300.0, g_EarthMu);
	ASSERT_TRUE(solution.has_value());
	EXPECT_GT(0.5 * solution->departureVelocity.normSq() - g_EarthMu / from.norm(), 0.0);
	expectRoundTrip(from, to, 300.0, false);
}

TEST(OrbitTransfer, LambertRefusesWhatHasNoSolution) {
	const vec3d from{7000.0, 0.0, 0.0};
	const vec3d to{0.0, 7000.0, 0.0};
	EXPECT_FALSE(solveLambert(from, to, 0.0, g_EarthMu).has_value());
	EXPECT_FALSE(solveLambert(from, to, -10.0, g_EarthMu).has_value());
	EXPECT_FALSE(solveLambert(from, to, 1500.0, 0.0).has_value());
	EXPECT_FALSE(solveLambert(from, to, 1500.0, -g_EarthMu).has_value());
	EXPECT_FALSE(solveLambert({0.0, 0.0, 0.0}, to, 1500.0, g_EarthMu).has_value());
	EXPECT_FALSE(solveLambert(from, {0.0, 0.0, 0.0}, 1500.0, g_EarthMu).has_value());
	// Transfer angle 0 degrees and 180 degrees: the plane is undefined.
	EXPECT_FALSE(solveLambert(from, {14000.0, 0.0, 0.0}, 1500.0, g_EarthMu).has_value());
	EXPECT_FALSE(solveLambert(from, {-14000.0, 0.0, 0.0}, 1500.0, g_EarthMu).has_value());
}

TEST(OrbitTransfer, ClosestApproachOfTwoCircularOrbitsIsAtConjunction) {
	const double innerRadius = 7000.0;
	const double outerRadius = 8000.0;
	const auto inner = circular(innerRadius, 0.0, g_EarthMu);
	const auto outer = circular(outerRadius, std::numbers::pi, g_EarthMu);
	const double innerRate = std::sqrt(g_EarthMu / (innerRadius * innerRadius * innerRadius));
	const double outerRate = std::sqrt(g_EarthMu / (outerRadius * outerRadius * outerRadius));
	// The inner body catches up with the outer one at the first half turn of relative angle.
	const double conjunction = std::numbers::pi / (innerRate - outerRate);
	const auto approach = findClosestApproach(inner, outer, g_EarthMu, 1.5 * conjunction, 200);
	EXPECT_NEAR(approach.seconds, conjunction, 0.5);
	EXPECT_NEAR(approach.distance, outerRadius - innerRadius, 1e-3);
}

TEST(OrbitTransfer, SphereCrossingIsNoneWhenTheBodiesStayFarApart) {
	const auto inner = circular(7000.0, 0.0, g_EarthMu);
	const auto outer = circular(8000.0, std::numbers::pi, g_EarthMu);
	EXPECT_FALSE(findSphereCrossing(inner, g_EarthMu, outer, 500.0, 5000.0, 200).has_value());
	EXPECT_FALSE(findSphereCrossing(inner, g_EarthMu, outer, 0.0, 5000.0, 200).has_value());
	EXPECT_FALSE(findSphereCrossing(inner, g_EarthMu, outer, 14000.0, 0.0, 200).has_value());
}

TEST(OrbitTransfer, SphereCrossingTimeIsOnTheSurface) {
	const auto inner = circular(7000.0, 0.0, g_EarthMu);
	const auto outer = circular(8000.0, std::numbers::pi, g_EarthMu);
	const auto crossing = findSphereCrossing(inner, g_EarthMu, outer, 14000.0, 5000.0, 200);
	ASSERT_TRUE(crossing.has_value());
	EXPECT_GT(*crossing, 0.0);
	EXPECT_LT(*crossing, 5000.0);
	const vec3d gap = propagateKepler(inner, g_EarthMu, *crossing).position -
					  propagateKepler(outer, g_EarthMu, *crossing).position;
	EXPECT_NEAR(gap.norm(), 14000.0, 1e-3);
}
