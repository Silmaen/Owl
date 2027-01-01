/**
 * @file AeroSurface_test.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <physics/AeroForces.h>
#include <physics/PhysicCommand.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/component/components.h>

#include <array>
#include <cmath>
#include <numbers>
#include <string>

using namespace owl;
using namespace owl::physics;
using namespace owl::scene;

namespace {

constexpr double g_Density = 1.2;

// A craft heavy enough for the forces to stay as they are.
auto heavyFlow(const math::vec3d& iVelocity) -> AeroFlow {
	return {.velocity = iVelocity,
			.density = g_Density,
			.soundSpeed = 340.0,
			.mass = 1.e6,
			.inverseInertia = 1.e-6,
			.seconds = 1.0 / 60.0};
}

// Air of constant density around a craft in a scene without gravity.
void addAir(Scene& ioScene) {
	ioScene.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	auto world = ioScene.createEntity("world");
	auto& air = world.addComponent<component::Atmosphere>();
	air.surfaceDensity = static_cast<float>(g_Density);
	air.scaleHeight = 1.e9f;
	air.height = 1.e6f;
}

auto addBox(Scene& ioScene, const std::string& iName, const math::vec3f& iPosition, const math::vec3f& iSize)
		-> Entity {
	auto entity = ioScene.createEntity(iName);
	entity.getComponent<component::Transform>().transform.translation() = iPosition;
	auto& [body] = entity.addComponent<component::PhysicBody>();
	body.type = SceneBody::BodyType::Dynamic;
	body.dimension = SceneBody::Dimension::Space;
	body.colliderSize = iSize;
	body.density = 100.f;
	return entity;
}

class AeroSurfaceTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		OWL_REQUIRE_MODULE(PHYSICS);
	}

	void TearDown() override { core::Log::invalidate(); }
};

}// namespace

TEST(AeroForces, ThePlateIsDraggedByItsExposedArea) {
	const component::AeroSurface surface;
	const std::array parts{AeroPart{.surface = &surface, .arm = {0.0, 2.0, 0.0}, .area = 2.0}};
	const auto load = sumAeroForces(parts, heavyFlow({10.0, 0.0, 0.0}));
	EXPECT_NEAR(load.force.x(), -0.5 * g_Density * 100.0 * 2.0, 1e-6);
	EXPECT_NEAR(load.force.y(), 0.0, 1e-9);
	// Above the centre of mass the drag turns the craft about Z: r x F = 2 y x (-120 x) = 240 z.
	EXPECT_NEAR(load.torque.z(), 240.0, 1e-6);
}

TEST(AeroForces, TheLiftIsAcrossTheWindTowardsTheNormal) {
	component::AeroSurface surface;
	surface.drag = 0.f;
	surface.lift = 1.f;
	surface.liftArea = 3.f;
	const double side = 10.0 / std::numbers::sqrt2;
	AeroPart part{.surface = &surface, .area = 1.0};
	// Falling at 45 degrees, a flat plate lifts the most: sin(2 x 45) = 1.
	const auto load = sumAeroForces({&part, 1}, heavyFlow({side, -side, 0.0}));
	const double lift = 0.5 * g_Density * 100.0 * 3.0;
	EXPECT_NEAR(load.force.x(), lift / std::numbers::sqrt2, 1e-3);
	EXPECT_NEAR(load.force.y(), lift / std::numbers::sqrt2, 1e-3);
	// Half hidden, it lifts half as much.
	part.shown = 0.5;
	EXPECT_NEAR(sumAeroForces({&part, 1}, heavyFlow({side, -side, 0.0})).force.norm(), lift * 0.5, 1e-3);
}

TEST(AeroForces, TheCurvesScaleTheCoefficients) {
	component::AeroSurface surface;
	surface.drag = 2.f;
	surface.dragByMach.setInterpolation(math::CurveInterpolation::Linear);
	surface.dragByMach.addKey({0.f, 1.f});
	surface.dragByMach.addKey({2.f, 3.f});
	EXPECT_NEAR(surface.getDragCoefficient(0.f, 1.f), 4.f, 1e-5f);
	EXPECT_NEAR(surface.getDragCoefficient(0.f, 5.f), 6.f, 1e-5f);
	surface.dragByAngle.addKey({0.f, 0.f});
	EXPECT_NEAR(surface.getDragCoefficient(30.f, 1.f), 0.f, 1e-5f);
	surface.lift = 1.f;
	EXPECT_NEAR(surface.getLiftCoefficient(45.f, 0.f), 1.f, 1e-5f);
	EXPECT_NEAR(surface.getLiftCoefficient(-15.f, 0.f), -0.5f, 1e-5f);
	surface.liftByAngle.addKey({-90.f, 0.25f});
	EXPECT_NEAR(surface.getLiftCoefficient(45.f, 0.f), 0.25f, 1e-5f);
}

TEST(AeroForces, ATailFinTurnsTheCraftIntoTheWind) {
	component::AeroSurface fin;
	fin.drag = 0.f;
	fin.lift = 1.f;
	const AeroPart part{.surface = &fin, .arm = {-3.0, 0.0, 0.0}, .normal = {0.0, 0.0, 1.0}};
	// The craft points along X and slides towards Z: its nose turns towards Z, about -Y.
	EXPECT_LT(sumAeroForces({&part, 1}, heavyFlow({10.0, 0.0, 2.0})).torque.y(), 0.0);
	EXPECT_GT(sumAeroForces({&part, 1}, heavyFlow({10.0, 0.0, -2.0})).torque.y(), 0.0);
}

TEST(AeroForces, ALightCraftIsStoppedAtMost) {
	const component::AeroSurface surface;
	const AeroPart part{.surface = &surface, .area = 100.0};
	auto flow = heavyFlow({50.0, 0.0, 0.0});
	flow.mass = 0.1;
	const auto load = sumAeroForces({&part, 1}, flow);
	EXPECT_NEAR(load.force.x() * flow.seconds / flow.mass, -50.0, 1e-6);
}

TEST(AeroForces, AStrongLiftDoesNotSpeedTheCraftUp) {
	component::AeroSurface surface;
	surface.drag = 0.f;
	surface.lift = 1.f;
	const AeroPart part{.surface = &surface};
	auto flow = heavyFlow({40.0, -30.0, 0.0});
	for (const double mass: {100.0, 1.0, 0.1, 0.001}) {
		flow.mass = mass;
		const auto load = sumAeroForces({&part, 1}, flow);
		EXPECT_LE((flow.velocity + load.force * (flow.seconds / mass)).norm(), 50.0 + 1e-6);
	}
}

TEST_F(AeroSurfaceTest, TheDragSlowsTheCraftAsComputed) {
	Scene scene;
	addAir(scene);
	auto box = addBox(scene, "box", {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f});
	box.addComponent<component::AeroSurface>();
	PhysicCommand::init(scene);
	PhysicCommand::setVelocity3D(box, {50.f, 0.f, 0.f});
	for (int tick = 0; tick < 60; ++tick) PhysicCommand::step(scene);
	// dv/dt = -k v2 gives v = v0 / (1 + k v0 t), with k = density x area / 2 mass.
	const double rate = 0.5 * g_Density / static_cast<double>(PhysicCommand::getMass(box));
	const double expected = 50.0 / (1.0 + rate * 50.0 * 60.0 * scene.getSimulationClock().getStepSeconds());
	EXPECT_NEAR(static_cast<double>(PhysicCommand::getVelocity3D(box).x()), expected, 0.3);
}

TEST_F(AeroSurfaceTest, TheAirDoesNotPushAPartBehindAShield) {
	Scene scene;
	addAir(scene);
	auto box = addBox(scene, "box", {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f});
	box.addComponent<component::AeroSurface>();
	auto shield = addBox(scene, "shield", {2.f, 0.f, 0.f}, {0.2f, 3.f, 3.f});
	shield.getComponent<component::PhysicBody>().body.part = true;
	scene.setParent(shield, box);
	PhysicCommand::init(scene);
	PhysicCommand::setVelocity3D(box, {50.f, 0.f, 0.f});
	for (int tick = 0; tick < 10; ++tick) PhysicCommand::step(scene);
	EXPECT_NEAR(PhysicCommand::getVelocity3D(box).x(), 50.f, 1e-3f);
	// Flying backwards, it is the box that meets the air first.
	PhysicCommand::setVelocity3D(box, {-50.f, 0.f, 0.f});
	for (int tick = 0; tick < 10; ++tick) PhysicCommand::step(scene);
	EXPECT_GT(PhysicCommand::getVelocity3D(box).x(), -49.9f);
}

TEST_F(AeroSurfaceTest, ACraftInADenseAirStaysStable) {
	Scene scene;
	addAir(scene);
	auto box = addBox(scene, "box", {0.f, 0.f, 0.f}, {4.f, 0.1f, 4.f});
	box.getComponent<component::PhysicBody>().body.density = 0.01f;
	auto& surface = box.addComponent<component::AeroSurface>();
	surface.lift = 5.f;
	surface.liftArea = 50.f;
	surface.centre = {-2.f, 0.f, 0.f};
	PhysicCommand::init(scene);
	PhysicCommand::setVelocity3D(box, {100.f, 20.f, 0.f});
	for (int tick = 0; tick < 120; ++tick) PhysicCommand::step(scene);
	const float speed = PhysicCommand::getVelocity3D(box).norm();
	EXPECT_TRUE(std::isfinite(speed));
	EXPECT_LT(speed, 110.f);
}
