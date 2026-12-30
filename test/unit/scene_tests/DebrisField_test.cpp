/**
 * @file DebrisField_test.cpp
 * @author Silmaen
 * @date 29/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/SceneSerializer.h>
#include <scene/component/components.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <string>
#include <vector>

using namespace owl;
using namespace owl::scene;
using component::DebrisCellKey;
using component::DebrisField;

namespace {

auto ringField() -> DebrisField {
	DebrisField field;
	field.mesh = "meshes/rock.glb";
	field.innerRadius = 10000.0;
	field.outerRadius = 12000.0;
	field.thickness = 100.f;
	field.density = 2e-6f;
	field.cellSize = 100.f;
	field.distance = 400.f;
	field.seed = 9;
	return field;
}

auto countObjects(const DebrisField& iField, const std::vector<DebrisCellKey>& iCells) -> size_t {
	size_t count = 0;
	for (const auto& cell: iCells) count += component::fillDebrisCell(iField, cell).size();
	return count;
}

class DebrisFieldTest : public testing::Test {
protected:
	void SetUp() override { core::Log::init(core::Log::Level::Off); }

	void TearDown() override { core::Log::invalidate(); }
};

}// namespace

TEST_F(DebrisFieldTest, TheComponentRoundTripsThroughTheSceneFile) {
	const auto scene = mkShared<Scene>();
	auto ring = scene->createEntityWithUUID(41, "Ring");
	auto& field = ring.addComponent<DebrisField>();
	field = ringField();
	field.profile = {0.2f, 1.f, 0.5f};
	field.orbit = false;
	field.gravitationalParameter = 3.7e16;
	auto box = scene->createEntityWithUUID(42, "Rocks");
	auto& rocks = box.addComponent<DebrisField>();
	rocks.shape = DebrisField::Shape::Box;
	rocks.size = {300.f, 50.f, 300.f};
	const auto text = SceneSerializer(scene).serializeToString();
	const auto loaded = mkShared<Scene>();
	ASSERT_TRUE(SceneSerializer(loaded).deserializeFromBuffer(std::vector<uint8_t>{text.begin(), text.end()}));
	EXPECT_EQ(loaded->findEntityByUUID(41).getComponent<DebrisField>(), field);
	EXPECT_EQ(loaded->findEntityByUUID(42).getComponent<DebrisField>(), rocks);
}

TEST_F(DebrisFieldTest, TheCellsAreTheSameOnEveryRunAndStayInTheShape) {
	const auto field = ringField();
	const math::vec3d eye{11000.0, 10.0, 0.0};
	std::vector<DebrisCellKey> cells;
	component::selectDebrisCells(field, eye, 0.0, 0.0, cells);
	ASSERT_FALSE(cells.empty());
	size_t total = 0;
	for (const auto& cell: cells) {
		const auto first = component::fillDebrisCell(field, cell);
		const auto second = component::fillDebrisCell(field, cell);
		ASSERT_EQ(first.size(), second.size());
		for (size_t index = 0; index < first.size(); ++index) {
			EXPECT_EQ(first[index].position, second[index].position);
			const auto& position = first[index].position;
			const double radius = std::hypot(position.x(), position.z());
			EXPECT_GE(radius, field.innerRadius);
			EXPECT_LE(radius, field.outerRadius);
			EXPECT_LE(std::abs(position.y()), 50.0);
			EXPECT_GE(first[index].scale, field.minScale);
			EXPECT_LE(first[index].scale, field.maxScale);
			const auto& q = first[index].rotation;
			EXPECT_NEAR(q.x() * q.x() + q.y() * q.y() + q.z() * q.z() + q.w() * q.w(), 1.f, 1e-5f);
		}
		total += first.size();
	}
	// About the density times the volume of the cells: 100 m cells, a ring 100 m thick.
	const double expected = 2e-6 * 100.0 * 100.0 * 100.0 * static_cast<double>(cells.size());
	EXPECT_GT(static_cast<double>(total), expected * 0.6);
	EXPECT_LT(static_cast<double>(total), expected * 1.4);
	// Far from the ring, nothing is placed.
	component::selectDebrisCells(field, {0.0, 0.0, 0.0}, 0.0, 0.0, cells);
	EXPECT_TRUE(cells.empty());
}

TEST_F(DebrisFieldTest, TheProfileShapesTheDensityAcrossTheRing) {
	auto field = ringField();
	field.density = 4e-6f;
	field.profile = {0.f, 1.f};
	std::vector<DebrisCellKey> inner;
	std::vector<DebrisCellKey> outer;
	component::selectDebrisCells(field, {10050.0, 0.0, 0.0}, 0.0, 0.0, inner);
	component::selectDebrisCells(field, {11950.0, 0.0, 0.0}, 0.0, 0.0, outer);
	EXPECT_LT(countObjects(field, inner) * 3, countObjects(field, outer));
}

TEST_F(DebrisFieldTest, ARingTurnsAtTheKeplerSpeedOfEachRow) {
	const auto field = ringField();
	constexpr double parameter = 4e14;
	const DebrisCellKey innerRow{.a = 0, .b = 0, .c = 0};
	const DebrisCellKey outerRow{.a = 19, .b = 0, .c = 0};
	const double seconds = 0.1;
	const double turnIn = component::getDebrisTurn(field, innerRow, parameter, seconds);
	const double turnOut = component::getDebrisTurn(field, outerRow, parameter, seconds);
	EXPECT_NEAR(turnIn, std::sqrt(parameter / std::pow(10050.0, 3.0)) * seconds, 1e-9);
	EXPECT_GT(turnIn, turnOut);
	auto still = field;
	still.orbit = false;
	EXPECT_DOUBLE_EQ(component::getDebrisTurn(still, innerRow, parameter, seconds), 0.0);
	// The eye finds the objects that came to it: the cells it selects later are those turned under it.
	std::vector<DebrisCellKey> now;
	std::vector<DebrisCellKey> later;
	const math::vec3d eye{10050.0, 0.0, 0.0};
	component::selectDebrisCells(field, eye, parameter, 0.0, now);
	component::selectDebrisCells(field, eye, parameter, 5000.0, later);
	ASSERT_FALSE(later.empty());
	EXPECT_NE(now.front().packed(), later.front().packed());
	for (const auto& cell: later) {
		const double turn = component::getDebrisTurn(field, cell, parameter, 5000.0);
		for (const auto& object: component::fillDebrisCell(field, cell)) {
			const math::vec3d& at = object.position;
			const math::vec3d turned{at.x() * std::cos(turn) - at.z() * std::sin(turn), at.y(),
									 at.x() * std::sin(turn) + at.z() * std::cos(turn)};
			EXPECT_LT((turned - eye).norm(), 400.0 + 300.0);
		}
	}
}

TEST_F(DebrisFieldTest, ABallAndABoxKeepTheirObjectsInside) {
	DebrisField ball;
	ball.shape = DebrisField::Shape::Sphere;
	ball.innerRadius = 50.0;
	ball.outerRadius = 300.0;
	ball.density = 1e-4f;
	ball.cellSize = 50.f;
	ball.distance = 500.f;
	std::vector<DebrisCellKey> cells;
	component::selectDebrisCells(ball, {0.0, 0.0, 0.0}, 0.0, 0.0, cells);
	ASSERT_FALSE(cells.empty());
	size_t count = 0;
	for (const auto& cell: cells)
		for (const auto& object: component::fillDebrisCell(ball, cell)) {
			EXPECT_GE(object.position.norm(), 50.0);
			EXPECT_LE(object.position.norm(), 300.0);
			++count;
		}
	EXPECT_GT(count, 0u);
	auto box = ball;
	box.shape = DebrisField::Shape::Box;
	box.size = {200.f, 20.f, 100.f};
	component::selectDebrisCells(box, {0.0, 0.0, 0.0}, 0.0, 0.0, cells);
	for (const auto& cell: cells)
		for (const auto& object: component::fillDebrisCell(box, cell)) {
			EXPECT_LE(std::abs(object.position.x()), 100.0);
			EXPECT_LE(std::abs(object.position.y()), 10.0);
			EXPECT_LE(std::abs(object.position.z()), 50.0);
		}
	DebrisField wild;
	wild.innerRadius = 500.0;
	wild.outerRadius = 100.0;
	wild.cellSize = -3.f;
	const auto clamped = wild.clamped();
	EXPECT_LE(clamped.innerRadius, clamped.outerRadius);
	EXPECT_GE(clamped.cellSize, 1.f);
}

TEST_F(DebrisFieldTest, WakesGatherTheObjectsAndKeepTheirNumber) {
	auto field = ringField();
	field.density = 2e-5f;
	std::vector<DebrisCellKey> cells;
	component::selectDebrisCells(field, {11000.0, 0.0, 0.0}, 0.0, 0.0, cells);
	const size_t even = countObjects(field, cells);
	field.wakeLength = 150.0;
	field.wakeTilt = 25.f;
	field.wakeContrast = 1.f;
	size_t onWake = 0;
	size_t total = 0;
	const double tilt = 25.0 * std::numbers::pi / 180.0;
	for (const auto& cell: cells)
		for (const auto& object: component::fillDebrisCell(field, cell)) {
			const double radius = std::hypot(object.position.x(), object.position.z());
			double angle = std::atan2(object.position.z(), object.position.x());
			if (angle < 0.0)
				angle += 2.0 * std::numbers::pi;
			const double across = (radius - field.innerRadius) * std::cos(tilt) - radius * angle * std::sin(tilt);
			if (std::cos(2.0 * std::numbers::pi * across / field.wakeLength) > 0.0)
				++onWake;
			++total;
		}
	ASSERT_GT(even, 100u);
	EXPECT_NEAR(static_cast<double>(total), static_cast<double>(even), static_cast<double>(even) * 0.2);
	EXPECT_GT(static_cast<double>(onWake), static_cast<double>(total) * 0.75);
}

TEST_F(DebrisFieldTest, TheLiftPeaksByTheMoonAndFadesAway) {
	auto field = ringField();
	const math::vec3d moon{11000.0, 0.0, 0.0};
	EXPECT_DOUBLE_EQ(component::getDebrisLift(field, moon, moon), 0.0);
	field.liftEntity = core::UUID{77};
	field.liftHeight = 80.f;
	field.liftWidth = 200.f;
	field.liftLength = 1000.f;
	EXPECT_NEAR(component::getDebrisLift(field, moon, moon), 80.0, 1e-9);
	EXPECT_NEAR(component::getDebrisLift(field, {11200.0, 0.0, 0.0}, moon), 80.0 * std::exp(-1.0), 1e-6);
	const double ahead = 1000.0 / 11000.0;
	EXPECT_NEAR(component::getDebrisLift(field, {11000.0 * std::cos(ahead), 0.0, 11000.0 * std::sin(ahead)}, moon),
				80.0 * std::exp(-1.0), 1e-6);
	EXPECT_LT(component::getDebrisLift(field, {-11000.0, 0.0, 0.0}, moon), 1e-6);
	field.shape = DebrisField::Shape::Box;
	EXPECT_DOUBLE_EQ(component::getDebrisLift(field, moon, moon), 0.0);
}

TEST_F(DebrisFieldTest, WakesAndLiftRoundTripThroughTheSceneFile) {
	const auto scene = mkShared<Scene>();
	auto moon = scene->createEntityWithUUID(50, "Moon");
	auto ring = scene->createEntityWithUUID(51, "Ring");
	auto& field = ring.addComponent<DebrisField>();
	field = ringField();
	field.wakeLength = 120.0;
	field.wakeTilt = -15.f;
	field.wakeContrast = 0.6f;
	field.liftEntity = moon.getUUID();
	field.liftHeight = -30.f;
	field.liftWidth = 250.f;
	field.liftLength = 4000.f;
	const auto text = SceneSerializer(scene).serializeToString();
	const auto loaded = mkShared<Scene>();
	ASSERT_TRUE(SceneSerializer(loaded).deserializeFromBuffer(std::vector<uint8_t>{text.begin(), text.end()}));
	EXPECT_EQ(loaded->findEntityByUUID(51).getComponent<DebrisField>(), field);
}

TEST_F(DebrisFieldTest, TheOwnClockRoundTripsThroughTheSceneFile) {
	const auto scene = mkShared<Scene>();
	auto ring = scene->createEntityWithUUID(61, "Ring");
	auto& field = ring.addComponent<DebrisField>();
	field = ringField();
	field.ownClock = true;
	field.time = 9.87654321e8;
	const auto text = SceneSerializer(scene).serializeToString();
	const auto loaded = mkShared<Scene>();
	ASSERT_TRUE(SceneSerializer(loaded).deserializeFromBuffer(std::vector<uint8_t>{text.begin(), text.end()}));
	EXPECT_EQ(loaded->findEntityByUUID(61).getComponent<DebrisField>(), field);
	// A field on the rails clock writes no clock.
	field.ownClock = false;
	EXPECT_EQ(SceneSerializer(scene).serializeToString().find("ownClock"), std::string::npos);
}

TEST_F(DebrisFieldTest, TheOwnClockIsDrawnBetweenItsLastTwoTicks) {
	component::DebrisClock clock;
	clock.update(100.0, 7);
	EXPECT_DOUBLE_EQ(clock.at(0.5), 100.0);
	// The next tick: the rows are drawn from the time of the last tick toward the new one.
	clock.update(160.0, 8);
	EXPECT_DOUBLE_EQ(clock.at(0.0), 100.0);
	EXPECT_DOUBLE_EQ(clock.at(0.25), 115.0);
	EXPECT_DOUBLE_EQ(clock.at(1.0), 160.0);
	// The same value read again in the frames of that tick keeps the blend.
	clock.update(160.0, 8);
	EXPECT_DOUBLE_EQ(clock.at(0.5), 130.0);
	// A new value within the same tick is a jump.
	clock.update(500.0, 8);
	EXPECT_DOUBLE_EQ(clock.at(0.5), 500.0);
	EXPECT_DOUBLE_EQ(clock.at(2.0), 500.0);
	// The turn of a row follows the clock.
	auto field = ringField();
	field.ownClock = true;
	const double mu = 3.986e14;
	const DebrisCellKey row{.a = 3, .b = 0, .c = 0};
	EXPECT_DOUBLE_EQ(component::getDebrisTurn(field, row, mu, clock.at(1.0)),
					 component::getDebrisTurn(field, row, mu, 500.0));
}
