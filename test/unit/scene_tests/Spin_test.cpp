/**
 * @file Spin_test.cpp
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <math/Transform.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/component/components.h>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <numbers>

using namespace owl;
using namespace owl::scene;

namespace {

auto makeFrame() -> core::Timestep {
	core::Timestep ts;
	ts.forceUpdate(std::chrono::microseconds(16'667));
	return ts;
}

// Column of the rotation part of a transform matrix, in double.
auto columnOf(const math::mat4& iMatrix, const uint8_t iColumn) -> math::vec3d {
	return {static_cast<double>(iMatrix(0, iColumn)), static_cast<double>(iMatrix(1, iColumn)),
			static_cast<double>(iMatrix(2, iColumn))};
}

class SpinTest : public testing::Test {
protected:
	void SetUp() override { core::Log::init(core::Log::Level::Off); }

	void TearDown() override { core::Log::invalidate(); }
};

}// namespace

TEST_F(SpinTest, AxesAreOrthonormalAndThePoleIsY) {
	for (const math::vec3& axis: {math::vec3{0.f, 1.f, 0.f}, math::vec3{0.f, -1.f, 0.f}, math::vec3{1.f, 0.f, 0.f},
								  math::vec3{0.3f, 0.8f, -0.5f}, math::vec3{0.f, 0.f, 0.f}}) {
		component::Spin spin;
		spin.axis = axis;
		spin.angle = 37.0;
		math::vec3d x;
		math::vec3d y;
		math::vec3d z;
		spin.getAxes(x, y, z);
		EXPECT_NEAR(x.norm(), 1.0, 1e-12);
		EXPECT_NEAR(y.norm(), 1.0, 1e-12);
		EXPECT_NEAR(z.norm(), 1.0, 1e-12);
		EXPECT_NEAR(x * y, 0.0, 1e-12);
		EXPECT_NEAR(y * z, 0.0, 1e-12);
		EXPECT_NEAR(((x ^ y) - z).norm(), 0.0, 1e-12);
		EXPECT_NEAR((y - spin.getPole()).norm(), 0.0, 1e-12);
	}
}

TEST_F(SpinTest, EulerAnglesGiveTheSameAxes) {
	component::Spin spin;
	spin.axis = {0.2f, 0.9f, 0.3f};
	for (const double angle: {0.0, 45.0, 170.0, -100.0}) {
		spin.angle = angle;
		math::vec3d x;
		math::vec3d y;
		math::vec3d z;
		spin.getAxes(x, y, z);
		const math::Transform transform{{0.f, 0.f, 0.f}, spin.getEulerAngles()};
		const auto matrix = transform();
		EXPECT_LT((columnOf(matrix, 0) - x).norm(), 1e-6);
		EXPECT_LT((columnOf(matrix, 1) - y).norm(), 1e-6);
		EXPECT_LT((columnOf(matrix, 2) - z).norm(), 1e-6);
	}
}

TEST_F(SpinTest, AngularVelocityFollowsThePeriod) {
	component::Spin spin;
	spin.period = -100.0;
	const auto omega = spin.getAngularVelocity();
	EXPECT_NEAR(omega.y(), -2.0 * std::numbers::pi / 100.0, 1e-15);
	spin.enabled = false;
	EXPECT_DOUBLE_EQ(spin.getAngularVelocity().norm(), 0.0);
}

TEST_F(SpinTest, TheTickTurnsTheEntityAndItsFrame) {
	Scene scene;
	auto planet = scene.createEntity("planet");
	planet.addComponent<component::WorldPosition>().position = {1e9, 0.0, 0.0};
	auto& spin = planet.addComponent<component::Spin>();
	spin.period = 3600.0;
	scene.onStartRuntime();
	const auto before = scene.getSimulationClock().getTotalTickCount();
	for (int frame = 0; frame < 60; ++frame) scene.onUpdateRuntime(makeFrame(), false);
	const double seconds = static_cast<double>(scene.getSimulationClock().getTotalTickCount() - before) *
						   scene.getSimulationClock().getStepSeconds();
	const auto& turned = planet.getComponent<component::Spin>();
	EXPECT_NEAR(turned.m_angle, seconds / 3600.0 * 360.0, 1e-9);
	// Drawn between the last two ticks.
	EXPECT_LE(turned.angle, turned.m_angle);
	EXPECT_GE(turned.angle, turned.m_previousAngle);
	math::vec3d x;
	math::vec3d y;
	math::vec3d z;
	turned.getAxes(x, y, z);
	const auto frame = component::getPlanetFrame(scene, planet);
	EXPECT_EQ(frame.axisX, x);
	EXPECT_EQ(frame.axisZ, z);
	EXPECT_EQ(frame.centre, (math::vec3d{1e9, 0.0, 0.0}));
	const auto matrix = scene.getWorldTransform(planet)();
	EXPECT_LT((columnOf(matrix, 0) - x).norm(), 1e-6);
	scene.onEndRuntime();
}

TEST_F(SpinTest, AnOffSpinLeavesThePlanetFrameToTheTransform) {
	Scene scene;
	auto planet = scene.createEntity("planet");
	planet.getComponent<component::Transform>().transform.rotation() = {0.f, 0.f, std::numbers::pi_v<float> / 2.f};
	auto& spin = planet.addComponent<component::Spin>();
	spin.enabled = false;
	spin.axis = {1.f, 0.f, 0.f};
	const auto frame = component::getPlanetFrame(scene, planet);
	EXPECT_LT((frame.axisX - math::vec3d{0.0, 1.0, 0.0}).norm(), 1e-6);
	EXPECT_LT((frame.axisY - math::vec3d{-1.0, 0.0, 0.0}).norm(), 1e-6);
	planet.getComponent<component::Spin>().enabled = true;
	math::vec3d x;
	math::vec3d y;
	math::vec3d z;
	planet.getComponent<component::Spin>().getAxes(x, y, z);
	EXPECT_EQ(component::getPlanetFrame(scene, planet).axisY, y);
}

TEST_F(SpinTest, TheAngleStaysWithinOneTurn) {
	Scene scene;
	auto planet = scene.createEntity("planet");
	auto& spin = planet.addComponent<component::Spin>();
	spin.period = 1.0;
	spin.angle = 350.0;
	scene.onStartRuntime();
	for (int frame = 0; frame < 30; ++frame) scene.onUpdateRuntime(makeFrame(), false);
	EXPECT_LT(std::abs(planet.getComponent<component::Spin>().angle), 360.0);
	scene.onEndRuntime();
}

TEST_F(SpinTest, ACarriedPointMovesWithTheTurnAndTheOrbit) {
	Scene scene;
	auto planet = scene.createEntity("planet");
	planet.addComponent<component::WorldPosition>().position = {100.0, 0.0, 0.0};
	planet.addComponent<component::Spin>().period = 2.0 * std::numbers::pi;
	// One radian per second about +Y: a point 10 m along +X moves at 10 m/s along -Z.
	const auto turning = component::getCarriedVelocity(scene, planet, {110.0, 0.0, 0.0});
	EXPECT_NEAR(turning.x(), 0.0, 1e-12);
	EXPECT_NEAR(turning.z(), -10.0, 1e-12);
	auto& orbit = planet.addComponent<component::Orbit>();
	orbit.m_placed = true;
	orbit.m_velocity = {0.0, 5.0, 0.0};
	const auto both = component::getCarriedVelocity(scene, planet, {110.0, 0.0, 0.0});
	EXPECT_NEAR(both.y(), 5.0, 1e-12);
	EXPECT_NEAR(both.z(), -10.0, 1e-12);
	EXPECT_DOUBLE_EQ(component::getCarriedVelocity(scene, Entity{}, {0.0, 0.0, 0.0}).norm(), 0.0);
}
