/**
 * @file MotionTable_test.cpp
 * @author Silmaen
 * @date 02/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <math/linAlgebra.h>
#include <math/matrixCreation.h>
#include <renderer/MotionTable.h>

#include <cmath>
#include <cstddef>
#include <cstdint>

using namespace owl;
using namespace owl::renderer;

namespace {

// A body turned about the Y axis, of a uniform scale.
auto poseAt(const math::vec3d& iPosition, const double iAngle = 0.0, const double iScale = 1.0) -> MotionTable::Pose {
	const double cosine = std::cos(iAngle) * iScale;
	const double sine = std::sin(iAngle) * iScale;
	return {.axisX = {cosine, 0.0, -sine},
			.axisY = {0.0, iScale, 0.0},
			.axisZ = {sine, 0.0, cosine},
			.position = iPosition};
}

// Where a point of a body is, relative to the eye.
auto pointOf(const MotionTable::Pose& iPose, const math::vec3d& iLocal) -> math::vec3d {
	return iPose.position + iPose.axisX * iLocal.x() + iPose.axisY * iLocal.y() + iPose.axisZ * iLocal.z();
}

// Distance between where a motion brings a point of the frame back and where the point was.
auto missOf(const math::mat4& iMotion, const math::vec3d& iCurrent, const math::vec3d& iPrevious) -> double {
	const math::vec4 back = iMotion * math::vec4{static_cast<float>(iCurrent.x()), static_cast<float>(iCurrent.y()),
												 static_cast<float>(iCurrent.z()), 1.f};
	return (math::vec3d{static_cast<double>(back.x()), static_cast<double>(back.y()), static_cast<double>(back.z())} -
			iPrevious)
			.norm();
}

}// namespace

TEST(MotionTable, theGroundOfATurningPlanetComesBack) {
	// The eye stands 100 m over an Earth a hundred billion metres from the zero of the world.
	constexpr double radius = 6.371e6;
	const math::vec3d eye{1.0e11, 0.0, 0.0};
	const math::vec3d centre{-radius - 100.0, 0.0, 0.0};
	MotionTable table;
	table.beginFrame(eye);
	const auto before = poseAt(centre, 0.3);
	EXPECT_FALSE(table.record(5, before));
	table.beginFrame(eye);
	const auto now = poseAt(centre, 0.3 + 1.2e-6);
	ASSERT_TRUE(table.record(5, now));
	table.build();
	const auto motion = table.find(5);
	ASSERT_TRUE(motion.has_value());
	EXPECT_FALSE(motion->seeThrough);
	// The ground under the eye, in the axes of the planet: it moved 7.6 m, and comes back within 2 mm.
	const double angle = 0.3;
	const math::vec3d ground{radius * std::cos(angle), 0.0, radius * std::sin(angle)};
	const auto current = pointOf(now, ground);
	const auto previous = pointOf(before, ground);
	EXPECT_GT((current - previous).norm(), 7.0);
	EXPECT_LT(missOf(motion->toPrevious, current, previous), 2e-3);
}

TEST(MotionTable, onlyWhatMovedInTheWorldHasAMotion) {
	MotionTable table;
	table.beginFrame({0.0, 0.0, 0.0});
	table.record(1, poseAt({0.0, 0.0, -10.0}));
	table.record(2, poseAt({5.0, 0.0, -10.0}));
	// The eye moves by 2 m along X: the first body stays in the world, the second stays before the eye.
	table.beginFrame({2.0, 0.0, 0.0});
	EXPECT_FALSE(table.record(1, poseAt({-2.0, 0.0, -10.0})));
	EXPECT_TRUE(table.record(2, poseAt({5.0, 0.0, -10.0})));
	// A second record of the frame changes nothing, the id of no entity neither.
	EXPECT_FALSE(table.record(2, poseAt({9.0, 0.0, -10.0})));
	EXPECT_FALSE(table.record(-1, poseAt({9.0, 0.0, -10.0})));
	table.build();
	EXPECT_EQ(table.getMotionCount(), 1u);
	EXPECT_FALSE(table.find(1).has_value());
	EXPECT_TRUE(table.find(2).has_value());
	// Paused, nothing moves.
	table.beginFrame({2.0, 0.0, 0.0});
	table.record(2, poseAt({5.0, 0.0, -10.0}));
	EXPECT_TRUE(table.build().empty());
	EXPECT_FALSE(table.find(2).has_value());
}

TEST(MotionTable, aNewEntityOrAReusedHandleStartsWithoutMotion) {
	constexpr int32_t slot = 7;
	constexpr int32_t reused = slot | (3 << 20);
	MotionTable table;
	table.beginFrame({0.0, 0.0, 0.0});
	table.record(slot, poseAt({0.0, 0.0, -10.0}));
	table.beginFrame({0.0, 0.0, 0.0});
	// Another version of the same slot is another entity.
	EXPECT_FALSE(table.record(reused, poseAt({1.0, 0.0, -10.0})));
	table.beginFrame({0.0, 0.0, 0.0});
	EXPECT_TRUE(table.record(reused, poseAt({2.0, 0.0, -10.0})));
	// Absent for a frame (hidden, out of the view), it starts again.
	table.beginFrame({0.0, 0.0, 0.0});
	table.beginFrame({0.0, 0.0, 0.0});
	EXPECT_FALSE(table.record(reused, poseAt({3.0, 0.0, -10.0})));
	// Switched off and on again.
	table.clear();
	EXPECT_FALSE(table.record(reused, poseAt({4.0, 0.0, -10.0})));
	table.beginFrame({0.0, 0.0, 0.0});
	EXPECT_FALSE(table.record(reused, poseAt({5.0, 0.0, -10.0})));
}

TEST(MotionTable, aShiftOfTheFloatingOriginOrATeleportKeepsTheMotionExact) {
	// The origin moves by 4096 m: the matrices change, neither the world nor the poses from the eye do.
	const auto identity = math::identity<float, 4>();
	const math::vec3d eye{1.0e9, 0.0, 0.0};
	MotionTable table;
	table.beginFrame(eye);
	const auto placed = math::translate(identity, math::vec3{4100.f, 0.f, -8.f});
	table.record(3, MotionTable::toPose(placed, {4096.0, 0.0, 0.0}));
	table.beginFrame(eye);
	const auto shifted = math::translate(identity, math::vec3{4.f, 0.f, -8.f});
	EXPECT_FALSE(table.record(3, MotionTable::toPose(shifted, {0.0, 0.0, 0.0})));
	// An entity moved far away is looked for where it was.
	table.beginFrame(eye);
	const auto landing = poseAt({5000.0, 0.0, -8.0}, 1.0);
	ASSERT_TRUE(table.record(3, landing));
	table.build();
	const auto motion = table.find(3);
	ASSERT_TRUE(motion.has_value());
	EXPECT_LT(missOf(motion->toPrevious, landing.position, {4.0, 0.0, -8.0}), 2e-3);
}

TEST(MotionTable, aBodyAtAReducedScaleComesBackAsDrawn) {
	// The eye flies toward a body still in the world, drawn nearer and smaller: its drawn points do move.
	MotionTable table;
	table.beginFrame({0.0, 0.0, 0.0});
	const auto before = poseAt({0.0, 0.0, -1000.0}, 0.0, 0.010);
	table.record(4, before);
	table.beginFrame({0.0, 0.0, -500.0});
	const auto now = poseAt({0.0, 0.0, -1000.0}, 0.0, 0.011);
	ASSERT_TRUE(table.record(4, now));
	table.build();
	const math::vec3d local{300.0, 2000.0, 500.0};
	const auto motion = table.find(4);
	ASSERT_TRUE(motion.has_value());
	EXPECT_LT(missOf(motion->toPrevious, pointOf(now, local), pointOf(before, local)), 1e-3);
	// A flat body has no inverse: it follows the world.
	table.beginFrame({0.0, 0.0, -500.0});
	EXPECT_FALSE(table.record(4, poseAt({0.0, 0.0, -900.0}, 0.0, 0.0)));
}

TEST(MotionTable, thousandsOfMovingEntitiesAndTheirPartsAreAllFound) {
	constexpr int32_t count = 5000;
	MotionTable table;
	for (int32_t frame = 0; frame < 2; ++frame) {
		table.beginFrame({0.0, 0.0, 0.0});
		for (int32_t entity = 0; entity < count; ++entity)
			table.record(entity, poseAt({static_cast<double>(entity * (frame + 1)) + 1.0 + frame, 0.0, -10.0}),
						 entity % 2 == 1);
	}
	// A part drawn with the last body.
	table.share(count + 1);
	const auto words = table.build();
	EXPECT_EQ(words.size(), table.getFirstMotionWord() + size_t{count} * MotionTable::g_motionWords);
	for (int32_t entity = 0; entity < count; ++entity) {
		const auto motion = table.find(entity);
		ASSERT_TRUE(motion.has_value()) << entity;
		EXPECT_FLOAT_EQ(motion->toPrevious(0, 3), -static_cast<float>(entity + 1));
		EXPECT_EQ(motion->seeThrough, entity % 2 == 1);
	}
	const auto part = table.find(count + 1);
	ASSERT_TRUE(part.has_value());
	EXPECT_FLOAT_EQ(part->toPrevious(0, 3), -static_cast<float>(count));
	EXPECT_FALSE(table.find(count + 2).has_value());
}
