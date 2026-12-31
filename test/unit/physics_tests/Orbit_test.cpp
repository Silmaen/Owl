/**
 * @file Orbit_test.cpp
 * @author Silmaen
 * @date 13/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <math/Orbit.h>
#include <physics/PhysicCommand.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/component/components.h>
#include <script/EntityHandle.h>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <system_error>
#include <variant>

using namespace owl;
using namespace owl::scene;

namespace {

auto makeFrame() -> core::Timestep {
	core::Timestep ts;
	ts.forceUpdate(std::chrono::microseconds(16'667));
	return ts;
}

auto addBody(Scene& ioScene, const char* iName, const math::vec3d& iPosition, const float iStrength,
			 const float iRadius) -> Entity {
	auto entity = ioScene.createEntity(iName);
	entity.addComponent<component::WorldPosition>().position = iPosition;
	auto& source = entity.addComponent<component::GravitySource>();
	source.type = component::GravitySource::Type::Spherical;
	source.strength = iStrength;
	source.radius = iRadius;
	return entity;
}

auto addOrbit(Entity& ioEntity, const Entity& iParent, const double iAxis, const double iMeanAnomaly = 0.0)
		-> component::Orbit& {
	auto& orbit = ioEntity.addComponent<component::Orbit>();
	orbit.parent = iParent.getUUID();
	orbit.semiMajorAxis = iAxis;
	orbit.meanAnomaly = iMeanAnomaly;
	return orbit;
}

// The exact world position: an orbiting entity is drawn blended between its last two ticks.
auto worldOf(const Entity& iEntity) -> math::vec3d {
	if (iEntity.hasComponent<component::Orbit>() && iEntity.getComponent<component::Orbit>().m_placed)
		return iEntity.getComponent<component::Orbit>().m_position;
	return iEntity.getComponent<component::WorldPosition>().position;
}

auto parameterOf(const Entity& iEntity) -> double {
	return iEntity.getComponent<component::GravitySource>().getGravitationalParameter();
}

// Scene time the ticks of the last frames stood for.
auto ticksSeconds(const Scene& iScene, const uint64_t iFrom) -> double {
	return static_cast<double>(iScene.getSimulationClock().getTotalTickCount() - iFrom) *
		   iScene.getSimulationClock().getStepSeconds() * iScene.getRailsFactor();
}

class OrbitTest : public testing::Test {
protected:
	void SetUp() override { core::Log::init(core::Log::Level::Off); }

	void TearDown() override { core::Log::invalidate(); }
};

}// namespace

TEST_F(OrbitTest, AMoonFollowsItsOrbit) {
	Scene scene;
	scene.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	const auto planet = addBody(scene, "planet", {0.0, 0.0, 0.0}, 10.f, 100.f);
	auto moon = addBody(scene, "moon", {0.0, 0.0, 0.0}, 1.f, 10.f);
	auto& orbit = addOrbit(moon, planet, 1000.0);
	orbit.eccentricity = 0.2;
	orbit.inclination = 10.0;
	const auto elements = orbit.getElements();
	scene.onStartRuntime();
	const auto before = scene.getSimulationClock().getTotalTickCount();
	for (int frame = 0; frame < 120; ++frame) scene.onUpdateRuntime(makeFrame(), false);
	const double seconds = ticksSeconds(scene, before);
	const auto expected =
			math::toOrbitState(math::advanceOrbit(elements, parameterOf(planet), seconds), parameterOf(planet));
	EXPECT_LT((worldOf(moon) - expected.position).norm(), 1e-6);
	EXPECT_LT((moon.getComponent<component::Orbit>().m_velocity - expected.velocity).norm(), 1e-9);
	scene.onEndRuntime();
}

TEST_F(OrbitTest, AMoonFollowsItsPlanetAroundTheStar) {
	Scene scene;
	scene.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	const auto star = addBody(scene, "star", {0.0, 0.0, 0.0}, 100.f, 1000.f);
	// The moon is created before its planet: the planet still moves first.
	auto moon = addBody(scene, "moon", {0.0, 0.0, 0.0}, 0.1f, 10.f);
	auto planet = addBody(scene, "planet", {0.0, 0.0, 0.0}, 10.f, 100.f);
	addOrbit(planet, star, 1'000'000.0, 30.0);
	addOrbit(moon, planet, 2'000.0, 90.0);
	scene.onStartRuntime();
	scene.setTimeScale(1000.f);
	for (int frame = 0; frame < 60; ++frame) scene.onUpdateRuntime(makeFrame(), false);
	const auto& moonOrbit = moon.getComponent<component::Orbit>();
	const auto relative = math::toOrbitState(moonOrbit.getElements(), parameterOf(planet));
	EXPECT_LT((worldOf(moon) - worldOf(planet) - relative.position).norm(), 1e-6);
	EXPECT_NEAR((worldOf(planet) - worldOf(star)).norm(), 1'000'000.0, 1e-3);
	scene.onEndRuntime();
}

TEST_F(OrbitTest, ABodyOnRailsIsCarriedByAnOrbitingMoon) {
	Scene scene;
	scene.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	const auto planet = addBody(scene, "planet", {0.0, 0.0, 0.0}, 1000.f, 100.f);
	auto moon = addBody(scene, "moon", {0.0, 0.0, 0.0}, 10.f, 10.f);
	addOrbit(moon, planet, 5000.0);
	auto ball = scene.createEntity("ball");
	auto& [body] = ball.addComponent<component::PhysicBody>();
	body.type = SceneBody::BodyType::Dynamic;
	body.dimension = SceneBody::Dimension::Space;
	body.shape = SceneBody::Shape::Sphere;
	body.colliderSize = {0.5f, 0.5f, 0.5f};
	scene.onStartRuntime();
	// One tick places the moon, then the ball goes on a circular orbit 40 units from it.
	scene.onUpdateRuntime(makeFrame(), false);
	const double moonMu = parameterOf(moon);
	const math::vec3d moonAt = worldOf(moon);
	const math::vec3d moonVelocity = moon.getComponent<component::Orbit>().m_velocity;
	const double speed = std::sqrt(moonMu / 40.0);
	const math::vec3d start = moonAt + math::vec3d{0.0, 40.0, 0.0};
	physics::PhysicCommand::setTransform3D(
			ball, {static_cast<float>(start.x()), static_cast<float>(start.y()), static_cast<float>(start.z())}, {});
	physics::PhysicCommand::setVelocity3D(ball,
										  {static_cast<float>(moonVelocity.x() + speed),
										   static_cast<float>(moonVelocity.y()), static_cast<float>(moonVelocity.z())});
	scene.setTimeScale(80.f);
	for (int frame = 0; frame < 30; ++frame) scene.onUpdateRuntime(makeFrame(), false);
	ASSERT_TRUE(physics::PhysicCommand::isOnRails(scene));
	physics::PhysicCommand::syncSimulatedTransforms(scene);
	const auto local = ball.getComponent<component::Transform>().transform.translation();
	const math::vec3d ballAt{static_cast<double>(local.x()), static_cast<double>(local.y()),
							 static_cast<double>(local.z())};
	EXPECT_NEAR((ballAt - worldOf(moon)).norm(), 40.0, 0.05);
	scene.onEndRuntime();
}

TEST_F(OrbitTest, TheOrbitOfABodyAroundItsSource) {
	Scene scene;
	scene.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	const auto planet = addBody(scene, "planet", {0.0, 0.0, 0.0}, 10.f, 100.f);
	auto ball = scene.createEntity("ball");
	ball.getComponent<component::Transform>().transform.translation() = {300.f, 0.f, 0.f};
	auto& [body] = ball.addComponent<component::PhysicBody>();
	body.type = SceneBody::BodyType::Dynamic;
	body.dimension = SceneBody::Dimension::Space;
	body.shape = SceneBody::Shape::Sphere;
	body.colliderSize = {0.5f, 0.5f, 0.5f};
	// Without a running world: the body is at rest, falling straight in.
	const auto still = physics::PhysicCommand::getOrbit(ball);
	ASSERT_TRUE(still.has_value());
	EXPECT_EQ(still->source, planet.getUUID());
	scene.onStartRuntime();
	const double mu = parameterOf(planet);
	physics::PhysicCommand::setVelocity3D(ball, {0.f, 0.f, -static_cast<float>(std::sqrt(mu / 300.0))});
	const auto orbit = physics::PhysicCommand::getOrbit(ball);
	ASSERT_TRUE(orbit.has_value());
	EXPECT_NEAR(orbit->elements.semiMajorAxis, 300.0, 1e-3);
	EXPECT_NEAR(orbit->elements.eccentricity, 0.0, 1e-5);
	EXPECT_NEAR(orbit->elements.inclination, 0.0, 1e-6);
	EXPECT_TRUE(std::isinf(orbit->sphereOfInfluence));
	const auto path = physics::PhysicCommand::getOrbitPath(ball, 64);
	ASSERT_EQ(path.size(), 64u);
	for (const auto& point: path) EXPECT_NEAR(point.norm(), 300.0, 1e-2);
	EXPECT_LT((path.front() - path.back()).norm(), 1e-2);
	scene.onEndRuntime();
}

TEST_F(OrbitTest, AnEscapePathStopsAtTheSphereOfInfluence) {
	Scene scene;
	scene.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	addBody(scene, "planet", {0.0, 0.0, 0.0}, 100.f, 100.f);
	const auto moon = addBody(scene, "moon", {1000.0, 0.0, 0.0}, 1.f, 10.f);
	auto ball = scene.createEntity("ball");
	ball.getComponent<component::Transform>().transform.translation() = {1020.f, 0.f, 0.f};
	auto& [body] = ball.addComponent<component::PhysicBody>();
	body.type = SceneBody::BodyType::Dynamic;
	body.dimension = SceneBody::Dimension::Space;
	body.shape = SceneBody::Shape::Sphere;
	body.colliderSize = {0.5f, 0.5f, 0.5f};
	scene.onStartRuntime();
	// Twice the circular speed around the moon: a hyperbola out of its sphere of influence (25 units).
	physics::PhysicCommand::setVelocity3D(ball, {0.f, 0.f, -2.f * static_cast<float>(std::sqrt(100.0 / 20.0))});
	const auto orbit = physics::PhysicCommand::getOrbit(ball);
	ASSERT_TRUE(orbit.has_value());
	EXPECT_EQ(orbit->source, moon.getUUID());
	EXPECT_FALSE(orbit->elements.isClosed());
	EXPECT_NEAR(orbit->sphereOfInfluence, 1000.0 * std::pow(1e-4, 0.4), 1e-6);
	const auto path = physics::PhysicCommand::getOrbitPath(ball, 32);
	ASSERT_EQ(path.size(), 32u);
	EXPECT_NEAR((path.back() - worldOf(moon)).norm(), orbit->sphereOfInfluence, 0.1);
	scene.onEndRuntime();
}

TEST_F(OrbitTest, TheParentReachDoesNotCutThePathOfAnOrbit) {
	Scene scene;
	const auto planet = addBody(scene, "planet", {0.0, 0.0, 0.0}, 10.f, 100.f);
	planet.getComponent<component::GravitySource>().range = 1500.f;
	auto moon = addBody(scene, "moon", {0.0, 0.0, 0.0}, 1.f, 10.f);
	addOrbit(moon, planet, 2000.0).eccentricity = 0.05;
	const auto path = physics::PhysicCommand::getOrbitPath(moon, 9);
	ASSERT_EQ(path.size(), 9u);
	EXPECT_NEAR((path[4] - path[0]).norm(), 4000.0, 1e-6);
	EXPECT_LT((path.back() - path.front()).norm(), 1e-6);
}

TEST_F(OrbitTest, LuaReadsTheOrbit) {
	const auto dir = std::filesystem::temp_directory_path() / "owl_orbit_lua";
	std::filesystem::create_directories(dir);
	std::ofstream{dir / "probe.lua"} << R"(
function on_tick(dt)
	local orbit = physics.get_orbit(gamestate.get('moon'))
	gamestate.set('axis', orbit.semi_major_axis)
	gamestate.set('inclination', orbit.inclination)
	gamestate.set('period', orbit.period)
	gamestate.set('points', #physics.get_orbit_path(gamestate.get('moon'), 12))
	gamestate.set('none', physics.get_orbit(gamestate.get('planet')) == nil)
end
)";
	Scene scene;
	scene.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	const auto planet = addBody(scene, "planet", {0.0, 0.0, 0.0}, 10.f, 100.f);
	auto moon = addBody(scene, "moon", {0.0, 0.0, 0.0}, 1.f, 10.f);
	auto& orbit = addOrbit(moon, planet, 2000.0);
	orbit.inclination = 30.0;
	scene.createEntity("probe").addComponent<component::LuaScript>().scriptPath = (dir / "probe.lua").generic_string();
	scene.onStartRuntime();
	scene.getGameState().set("moon", static_cast<int64_t>(script::getEntityHandle(scene, moon)));
	scene.getGameState().set("planet", static_cast<int64_t>(script::getEntityHandle(scene, planet)));
	for (int i = 0; i < 3; ++i) scene.onUpdateRuntime(makeFrame(), false);
	const auto& state = scene.getGameState();
	const auto read = [&state](const char* iKey) -> double {
		const auto value = state.get(iKey);
		if (value && std::holds_alternative<int64_t>(*value))
			return static_cast<double>(std::get<int64_t>(*value));
		return value && std::holds_alternative<float>(*value) ? static_cast<double>(std::get<float>(*value)) : -1.0;
	};
	EXPECT_NEAR(read("axis"), 2000.0, 1e-2);
	EXPECT_NEAR(read("inclination"), 30.0, 1e-3);
	EXPECT_NEAR(read("period"), 2.0 * std::numbers::pi * std::sqrt(2000.0 * 2000.0 * 2000.0 / parameterOf(planet)),
				0.5);
	EXPECT_EQ(read("points"), 12.0);
	// The heaviest source orbits nothing.
	EXPECT_TRUE(std::get<bool>(state.get("none").value_or(false)));
	scene.onEndRuntime();
	std::error_code error;
	std::filesystem::remove_all(dir, error);
}
