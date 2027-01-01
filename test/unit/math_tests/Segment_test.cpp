/**
 * @file Segment_test.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "testHelper.h"

#include <math/Segment.h>

#include <gtest/gtest.h>

using namespace owl::math;

namespace {
auto point(const double iX, const double iY, const double iZ) -> vec3d { return vec3d{iX, iY, iZ}; }
}// namespace

TEST(Segment, ThroughTheSphereEntersAtTheFirstCrossing) {
	const auto entry = segmentSphereEntry(point(-2.0, 0.0, 0.0), point(2.0, 0.0, 0.0), point(0.0, 0.0, 0.0), 1.0);
	ASSERT_TRUE(entry.has_value());
	EXPECT_NEAR(*entry, 0.25, 1e-5);
	EXPECT_TRUE(segmentHitsSphere(point(-2.0, 0.0, 0.0), point(2.0, 0.0, 0.0), point(0.0, 0.0, 0.0), 1.0));
}

TEST(Segment, AMissOrAStopShortDoesNotHit) {
	EXPECT_FALSE(segmentHitsSphere(point(-2.0, 2.0, 0.0), point(2.0, 2.0, 0.0), point(0.0, 0.0, 0.0), 1.0));
	EXPECT_FALSE(segmentHitsSphere(point(-2.0, 0.0, 0.0), point(-1.5, 0.0, 0.0), point(0.0, 0.0, 0.0), 1.0));
}

TEST(Segment, AnEndInsideCountsAndAnEndOnTheSurfaceDoesNot) {
	EXPECT_TRUE(segmentHitsSphere(point(-2.0, 0.0, 0.0), point(0.0, 0.0, 0.0), point(0.0, 0.0, 0.0), 1.0));
	const auto fromInside = segmentSphereEntry(point(0.0, 0.0, 0.0), point(3.0, 0.0, 0.0), point(0.0, 0.0, 0.0), 1.0);
	ASSERT_TRUE(fromInside.has_value());
	EXPECT_NEAR(*fromInside, 0.0, 1e-9);
	EXPECT_FALSE(segmentHitsSphere(point(1.0, 0.0, 0.0), point(3.0, 0.0, 0.0), point(0.0, 0.0, 0.0), 1.0));
	EXPECT_FALSE(segmentHitsSphere(point(1.0, 0.0, 0.0), point(1.0, 0.0, 0.0), point(0.0, 0.0, 0.0), 1.0));
}

TEST(Segment, aGroundStationSeesAVeryFarPoint) {
	// The far end at the distance of a star, the near one on the ground of a planet, either way round.
	const vec3d centre{1.0e10, 0.0, 0.0};
	const vec3d ground{1.0e10, 6.4e6, 0.0};
	EXPECT_FALSE(segmentHitsSphere({1.0e10, 1.5e11, 3.0e9}, ground, centre, 6.4e6));
	EXPECT_FALSE(segmentHitsSphere(ground, {1.0e10, 1.5e11, 3.0e9}, centre, 6.4e6));
	EXPECT_TRUE(segmentHitsSphere({1.0e10, -1.5e11, 3.0e9}, ground, centre, 6.4e6));
}
