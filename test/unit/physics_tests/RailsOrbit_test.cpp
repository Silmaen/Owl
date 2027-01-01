/**
 * @file RailsOrbit_test.cpp
 * @author Silmaen
 * @date 20/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <math/Orbit.h>
#include <physics/PhysicCommand.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/SceneSerializer.h>
#include <scene/component/components.h>
#include <script/EntityHandle.h>

#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <optional>
#include <system_error>
#include <variant>
#include <vector>

using namespace owl;
using namespace owl::physics;
using namespace owl::scene;

namespace {

auto addPlanet(Scene& ioScene, const math::vec3f& iPosition, const float iStrength, const float iRadius) -> Entity {
	auto entity = ioScene.createEntity("planet");
	entity.getComponent<component::Transform>().transform.translation() = iPosition;
	auto& source = entity.addComponent<component::GravitySource>();
	source.type = component::GravitySource::Type::Point;
	source.strength = iStrength;
	source.radius = iRadius;
	return entity;
}

auto addBall(Scene& ioScene, const math::vec3f& iPosition) -> Entity {
	auto entity = ioScene.createEntity("ball");
	entity.getComponent<component::Transform>().transform.translation() = iPosition;
	auto& [body] = entity.addComponent<component::PhysicBody>();
	body.type = SceneBody::BodyType::Dynamic;
	body.dimension = SceneBody::Dimension::Space;
	body.shape = SceneBody::Shape::Sphere;
	body.colliderSize = {0.5f, 0.5f, 0.5f};
	return entity;
}

void expectSame(const RailsOrbit& iA, const RailsOrbit& iB) {
	EXPECT_EQ(iA.reference, iB.reference);
	EXPECT_DOUBLE_EQ(iA.epoch, iB.epoch);
	EXPECT_DOUBLE_EQ(iA.elements.semiMajorAxis, iB.elements.semiMajorAxis);
	EXPECT_DOUBLE_EQ(iA.elements.eccentricity, iB.elements.eccentricity);
	EXPECT_DOUBLE_EQ(iA.elements.inclination, iB.elements.inclination);
	EXPECT_DOUBLE_EQ(iA.elements.ascendingNode, iB.elements.ascendingNode);
	EXPECT_DOUBLE_EQ(iA.elements.periapsisArgument, iB.elements.periapsisArgument);
	EXPECT_DOUBLE_EQ(iA.elements.meanAnomaly, iB.elements.meanAnomaly);
}

class RailsOrbitTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		OWL_REQUIRE_MODULE(PHYSICS);
		m_scene.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
		m_planet = addPlanet(m_scene, {0.f, 0.f, 0.f}, 100.f, 100.f);
		m_mu = m_planet.getComponent<component::GravitySource>().getGravitationalParameter();
	}

	void TearDown() override {
		PhysicCommand::destroy(m_scene);
		core::Log::invalidate();
	}

	Scene m_scene;
	Entity m_planet;
	double m_mu = 0.0;
};

}// namespace

TEST_F(RailsOrbitTest, ThePropagationMatchesKeplerAfterATimeWarp) {
	const math::OrbitElements elements{.semiMajorAxis = 500.0,
									   .eccentricity = 0.3,
									   .inclination = 0.4,
									   .ascendingNode = 0.2,
									   .periapsisArgument = 0.7,
									   .meanAnomaly = 0.1};
	ASSERT_TRUE(PhysicCommand::setRailsOrbit(m_scene, 7, {.reference = m_planet.getUUID(), .elements = elements}));
	m_scene.setRailsTime(12'345.0);
	const auto state = PhysicCommand::getRailsOrbit(m_scene, 7);
	ASSERT_TRUE(state.has_value());
	const auto expected = math::toOrbitState(math::advanceOrbit(elements, m_mu, 12'345.0), m_mu);
	EXPECT_NEAR(state->relative.position.x(), expected.position.x(), 1e-6);
	EXPECT_NEAR(state->relative.position.y(), expected.position.y(), 1e-6);
	EXPECT_NEAR(state->relative.velocity.z(), expected.velocity.z(), 1e-9);
	const auto start = math::toOrbitState(elements, m_mu);
	m_scene.setRailsTime(elements.getPeriod(m_mu));
	const auto back = PhysicCommand::getRailsOrbit(m_scene, 7);
	ASSERT_TRUE(back.has_value());
	EXPECT_NEAR(back->position.x(), start.position.x(), 1e-3);
	EXPECT_NEAR(back->position.z(), start.position.z(), 1e-3);
	EXPECT_FALSE(PhysicCommand::getRailsOrbit(m_scene, 8).has_value());
}

TEST_F(RailsOrbitTest, ABadOrbitIsRefused) {
	EXPECT_FALSE(PhysicCommand::setRailsOrbit(
			m_scene, 1, {.reference = m_planet.getUUID(), .elements = {.semiMajorAxis = 100.0, .eccentricity = 1.0}}));
	EXPECT_FALSE(PhysicCommand::setRailsOrbit(
			m_scene, 1, {.reference = m_planet.getUUID(), .elements = {.semiMajorAxis = 100.0, .eccentricity = 2.0}}));
	EXPECT_TRUE(m_scene.getRailsOrbits().empty());
	EXPECT_TRUE(PhysicCommand::setRailsOrbit(m_scene, 1, {.reference = m_planet.getUUID(), .elements = {}}));
	EXPECT_TRUE(PhysicCommand::removeRailsOrbit(m_scene, 1));
	EXPECT_FALSE(PhysicCommand::removeRailsOrbit(m_scene, 1));
}

TEST_F(RailsOrbitTest, ABodyGoesOnRailsAndComesBack) {
	const double radius = 400.0;
	const auto ball = addBall(m_scene, {static_cast<float>(radius), 0.f, 0.f});
	PhysicCommand::init(m_scene);
	PhysicCommand::setVelocity3D(ball, {0.f, 0.f, static_cast<float>(std::sqrt(m_mu / radius))});
	ASSERT_TRUE(PhysicCommand::saveToRails(ball, 3));
	const auto record = m_scene.getRailsOrbits().at(3);
	EXPECT_EQ(record.reference, m_planet.getUUID());
	EXPECT_NEAR(record.elements.eccentricity, 0.0, 1e-3);
	m_scene.setRailsTime(m_scene.getRailsTime() +
						 0.25 * 2.0 * std::numbers::pi * std::sqrt(radius * radius * radius / m_mu));
	const auto other = addBall(m_scene, {0.f, 0.f, 5.f});
	PhysicCommand::init(m_scene);
	ASSERT_TRUE(PhysicCommand::spawnFromRails(other, 3));
	EXPECT_TRUE(m_scene.getRailsOrbits().empty());
	const auto position = other.getComponent<component::Transform>().transform.translation();
	EXPECT_NEAR(std::sqrt(position.x() * position.x() + position.y() * position.y() + position.z() * position.z()),
				static_cast<float>(radius), 1.f);
	const auto speed = PhysicCommand::getVelocity3D(other);
	EXPECT_NEAR(std::sqrt(speed.x() * speed.x() + speed.y() * speed.y() + speed.z() * speed.z()),
				static_cast<float>(std::sqrt(m_mu / radius)), 0.01f);
	EXPECT_FALSE(PhysicCommand::spawnFromRails(other, 3));
}

TEST_F(RailsOrbitTest, TheRecordsSurviveASaveAndLoad) {
	const auto scene = mkShared<Scene>();
	auto planet = addPlanet(*scene, {0.f, 0.f, 0.f}, 100.f, 100.f);
	const RailsOrbit orbit{.reference = planet.getUUID(),
						   .elements = {.semiMajorAxis = 321.5,
										.eccentricity = 0.25,
										.inclination = 0.3,
										.ascendingNode = 1.1,
										.periapsisArgument = 2.2,
										.meanAnomaly = 3.3},
						   .epoch = 42.5};
	ASSERT_TRUE(PhysicCommand::setRailsOrbit(*scene, 99, orbit));
	scene->setRailsTime(1234.5);
	const auto text = SceneSerializer(scene).serializeToString();
	const auto loaded = mkShared<Scene>();
	ASSERT_TRUE(
			SceneSerializer(loaded).deserializeFromBuffer(std::vector<uint8_t>(text.begin(), text.end())).has_value());
	ASSERT_EQ(loaded->getRailsOrbits().size(), 1u);
	expectSame(loaded->getRailsOrbits().at(99), orbit);
	EXPECT_EQ(loaded->getRailsTime(), 1234.5);
	const auto copy = Scene::copy(scene);
	expectSame(copy->getRailsOrbits().at(99), orbit);
}

TEST_F(RailsOrbitTest, ThePredictionCrossesASphereOfInfluence) {
	m_scene.getPhysicsSettings().gravityModel = PhysicsSettings::GravityModel::Patched;
	m_scene.getPhysicsSettings().interpolate = false;
	addPlanet(m_scene, {1000.f, 0.f, 0.f}, 1.f, 100.f);
	const auto ball = addBall(m_scene, {1100.f, 0.f, 0.f});
	PhysicCommand::init(m_scene);
	PhysicCommand::setVelocity3D(ball, {20.f, 0.f, 0.f});
	constexpr uint32_t steps = 1200;
	const auto path = PhysicCommand::predictTrajectory(ball, steps);
	ASSERT_EQ(path.size(), steps);
	EXPECT_GT(path.back().x(), 1158.f);
	for (uint32_t step = 0; step < steps; ++step) {
		PhysicCommand::step(m_scene);
		PhysicCommand::writeFrameTransforms(m_scene);
		const auto position = ball.getComponent<component::Transform>().transform.translation();
		ASSERT_NEAR(position.x(), path[step].x(), 1e-2f) << "step " << step;
	}
}

TEST_F(RailsOrbitTest, LuaKeepsAndReadsARailsOrbit) {
	const auto dir = std::filesystem::temp_directory_path() / "owl_rails_lua";
	std::filesystem::create_directories(dir);
	std::ofstream{dir / "probe.lua"} << R"(
function on_tick(dt)
	local planet = gamestate.get('planet')
	gamestate.set('set', physics.set_rails_orbit(5, planet, 500, 0.2, 10, 20, 30, 40))
	local orbit = physics.get_rails_orbit(5)
	gamestate.set('axis', orbit.semi_major_axis)
	gamestate.set('inclination', orbit.inclination)
	gamestate.set('speed', math.sqrt(orbit.velocity.x ^ 2 + orbit.velocity.y ^ 2 + orbit.velocity.z ^ 2))
	gamestate.set('unknown', physics.get_rails_orbit(6) == nil)
	gamestate.set('removed', physics.remove_rails_orbit(5))
	gamestate.set('gone', physics.get_rails_orbit(5) == nil)
end
)";
	m_scene.createEntity("probe").addComponent<component::LuaScript>().scriptPath =
			(dir / "probe.lua").generic_string();
	PhysicCommand::init(m_scene);
	m_scene.onStartRuntime();
	m_scene.getGameState().set("planet", static_cast<int64_t>(script::getEntityHandle(m_scene, m_planet)));
	core::Timestep ts;
	ts.forceUpdate(std::chrono::microseconds(16'667));
	m_scene.onUpdateRuntime(ts, false);
	const auto& state = m_scene.getGameState();
	const auto number = [&state](const char* iKey) -> double {
		const auto value = state.get(iKey);
		if (value && std::holds_alternative<int64_t>(*value))
			return static_cast<double>(std::get<int64_t>(*value));
		return value && std::holds_alternative<float>(*value) ? static_cast<double>(std::get<float>(*value)) : -1.0;
	};
	EXPECT_TRUE(std::get<bool>(state.get("set").value_or(false)));
	EXPECT_NEAR(number("axis"), 500.0, 1e-3);
	EXPECT_NEAR(number("inclination"), 10.0, 1e-2);
	EXPECT_GT(number("speed"), 1.0);
	EXPECT_TRUE(std::get<bool>(state.get("unknown").value_or(false)));
	EXPECT_TRUE(std::get<bool>(state.get("removed").value_or(false)));
	EXPECT_TRUE(std::get<bool>(state.get("gone").value_or(false)));
	m_scene.onEndRuntime();
	std::error_code error;
	std::filesystem::remove_all(dir, error);
}

TEST_F(RailsOrbitTest, AnOrbitIsSetAtItsEpochAndCarriedOn) {
	const math::OrbitElements elements{.semiMajorAxis = 400.0, .eccentricity = 0.1, .meanAnomaly = 0.5};
	auto moon = m_scene.createEntity("moon");
	m_scene.setRailsTime(1'000.0);
	ASSERT_TRUE(PhysicCommand::setOrbit(moon, {.reference = m_planet.getUUID(), .elements = elements, .epoch = 250.0}));
	ASSERT_TRUE(moon.hasComponent<component::Orbit>());
	const auto expected = math::toOrbitState(math::advanceOrbit(elements, m_mu, 750.0), m_mu);
	const auto placed = m_scene.getEntityWorldPosition(moon);
	EXPECT_NEAR(placed.x(), expected.position.x(), 1e-6);
	EXPECT_NEAR(placed.z(), expected.position.z(), 1e-6);
	EXPECT_NEAR(moon.getComponent<component::Orbit>().m_velocity.norm(), expected.velocity.norm(), 1e-9);
	const auto orbit = PhysicCommand::getOrbit(moon);
	ASSERT_TRUE(orbit.has_value());
	EXPECT_EQ(orbit->source, m_planet.getUUID());
	EXPECT_NEAR(orbit->elements.semiMajorAxis, 400.0, 1e-6);

	PhysicCommand::init(m_scene);
	m_scene.onStartRuntime();
	core::Timestep ts;
	ts.forceUpdate(std::chrono::microseconds(16'667));
	m_scene.onUpdateRuntime(ts, false);
	const double seconds = m_scene.getRailsTime() - 1'000.0;
	ASSERT_GT(seconds, 0.0);
	const auto next = math::toOrbitState(math::advanceOrbit(elements, m_mu, 750.0 + seconds), m_mu);
	const auto& moved = moon.getComponent<component::Orbit>().m_position;
	EXPECT_NEAR(moved.x(), next.position.x(), 1e-6);
	EXPECT_NEAR(moved.z(), next.position.z(), 1e-6);
	m_scene.onEndRuntime();
}

TEST_F(RailsOrbitTest, AnOrbitWithoutFieldOrOnAChildIsRefused) {
	auto moon = m_scene.createEntity("moon");
	const auto rock = m_scene.createEntity("rock");
	EXPECT_FALSE(PhysicCommand::setOrbit(moon, {.reference = rock.getUUID(), .elements = {.semiMajorAxis = 400.0}}));
	EXPECT_FALSE(PhysicCommand::setOrbit(
			moon, {.reference = m_planet.getUUID(), .elements = {.semiMajorAxis = 400.0, .eccentricity = 1.0}}));
	EXPECT_FALSE(PhysicCommand::setOrbit(m_planet, {.reference = m_planet.getUUID(), .elements = {}}));
	auto child = m_scene.createEntity("child");
	m_scene.setParent(child, moon);
	EXPECT_FALSE(PhysicCommand::setOrbit(child, {.reference = m_planet.getUUID(), .elements = {}}));
	EXPECT_FALSE(moon.hasComponent<component::Orbit>());
	EXPECT_FALSE(child.hasComponent<component::Orbit>());
}

TEST_F(RailsOrbitTest, LuaSetsAnOrbitAtAnEpoch) {
	const auto dir = std::filesystem::temp_directory_path() / "owl_orbit_lua";
	std::filesystem::create_directories(dir);
	std::ofstream{dir / "probe.lua"} << R"(
function on_tick(dt)
	if gamestate.get('set') ~= nil then return end
	local planet = gamestate.get('planet')
	local moon = gamestate.get('moon')
	gamestate.set('set', physics.set_orbit(moon, planet, 300, 0, 0, 0, 0, 90, -100))
	gamestate.set('refused', not physics.set_orbit(moon, moon, 300, 0))
	local orbit = physics.get_orbit(moon)
	gamestate.set('axis', orbit.semi_major_axis)
	gamestate.set('anomaly', orbit.mean_anomaly)
end
)";
	auto moon = m_scene.createEntity("moon");
	m_scene.createEntity("probe").addComponent<component::LuaScript>().scriptPath =
			(dir / "probe.lua").generic_string();
	PhysicCommand::init(m_scene);
	m_scene.onStartRuntime();
	m_scene.getGameState().set("planet", static_cast<int64_t>(script::getEntityHandle(m_scene, m_planet)));
	m_scene.getGameState().set("moon", static_cast<int64_t>(script::getEntityHandle(m_scene, moon)));
	core::Timestep ts;
	ts.forceUpdate(std::chrono::microseconds(16'667));
	m_scene.onUpdateRuntime(ts, false);
	const auto& state = m_scene.getGameState();
	const auto number = [&state](const char* iKey) -> double {
		const auto value = state.get(iKey);
		if (value && std::holds_alternative<int64_t>(*value))
			return static_cast<double>(std::get<int64_t>(*value));
		return value && std::holds_alternative<float>(*value) ? static_cast<double>(std::get<float>(*value)) : -1.0;
	};
	EXPECT_TRUE(std::get<bool>(state.get("set").value_or(false)));
	EXPECT_TRUE(std::get<bool>(state.get("refused").value_or(false)));
	EXPECT_NEAR(number("axis"), 300.0, 1e-2);
	// A quarter turn at the epoch -100 s, carried 100 s on: the script runs before the first tick moves the clock.
	const double period = math::OrbitElements{.semiMajorAxis = 300.0}.getPeriod(m_mu);
	EXPECT_NEAR(number("anomaly"), std::fmod(90.0 + 100.0 / period * 360.0, 360.0), 0.05);
	m_scene.onEndRuntime();
	std::error_code error;
	std::filesystem::remove_all(dir, error);
}

TEST_F(RailsOrbitTest, ReadRailsOrbitsMatchesTheSingleReads) {
	const math::OrbitElements elements{.semiMajorAxis = 500.0,
									   .eccentricity = 0.3,
									   .inclination = 0.4,
									   .meanAnomaly = 0.1};
	ASSERT_TRUE(PhysicCommand::setRailsOrbit(m_scene, 7,
											 {.reference = m_planet.getUUID(), .elements = elements, .epoch = 0.0}));
	m_scene.setRailsTime(1'000.0);
	const std::array<uint64_t, 3> ids{7, 99, 7};
	std::vector<std::optional<PhysicCommand::RailsState>> states;
	PhysicCommand::readRailsOrbits(m_scene, ids, std::nullopt, states);
	ASSERT_EQ(states.size(), ids.size());
	const auto single = PhysicCommand::getRailsOrbit(m_scene, 7);
	ASSERT_TRUE(single.has_value());
	ASSERT_TRUE(states[0].has_value());
	ASSERT_TRUE(states[2].has_value());
	EXPECT_DOUBLE_EQ(states[0]->position.x(), single->position.x());
	EXPECT_DOUBLE_EQ(states[2]->velocity.z(), single->velocity.z());
	EXPECT_FALSE(states[1].has_value());
	// Read 50 s later: the elements are carried on, the reference (the origin here) stays where it is now.
	std::vector<std::optional<PhysicCommand::RailsState>> later;
	PhysicCommand::readRailsOrbits(m_scene, ids, 1'050.0, later);
	const auto expected = math::toOrbitState(math::advanceOrbit(elements, m_mu, 1'050.0), m_mu);
	ASSERT_TRUE(later[0].has_value());
	EXPECT_NEAR(later[0]->position.x(), expected.position.x(), 1e-6);
	EXPECT_NEAR(later[0]->velocity.z(), expected.velocity.z(), 1e-9);
}

TEST_F(RailsOrbitTest, ReadRailsPathGivesTheStatesRelativeToTheReference) {
	const math::OrbitElements elements{.semiMajorAxis = 500.0, .eccentricity = 0.3, .meanAnomaly = 0.1};
	ASSERT_TRUE(PhysicCommand::setRailsOrbit(m_scene, 7,
											 {.reference = m_planet.getUUID(), .elements = elements, .epoch = 0.0}));
	const std::array<double, 2> times{100.0, 2'000.0};
	std::vector<math::OrbitState> path;
	ASSERT_TRUE(PhysicCommand::readRailsPath(m_scene, 7, times, path));
	ASSERT_EQ(path.size(), times.size());
	const auto expected = math::toOrbitState(math::advanceOrbit(elements, m_mu, 2'000.0), m_mu);
	EXPECT_NEAR(path[1].position.x(), expected.position.x(), 1e-6);
	EXPECT_NEAR(path[1].velocity.y(), expected.velocity.y(), 1e-9);
	EXPECT_FALSE(PhysicCommand::readRailsPath(m_scene, 8, times, path));
	ASSERT_EQ(path.size(), times.size());
	EXPECT_DOUBLE_EQ(path[1].position.x(), 0.0);
}

TEST_F(RailsOrbitTest, LuaReadsSeveralRailsOrbitsInOneCall) {
	const auto dir = std::filesystem::temp_directory_path() / "owl_rails_batch_lua";
	std::filesystem::create_directories(dir);
	std::ofstream{dir / "probe.lua"} << R"(
function on_tick(dt)
	if gamestate.get('count') ~= nil then return end
	local planet = gamestate.get('planet')
	physics.set_rails_orbit(5, planet, 500, 0.2, 10, 20, 30, 40)
	local out = physics.read_rails_orbits({5, 6}, nil)
	local orbit = physics.get_rails_orbit(5)
	gamestate.set('count', out.count)
	gamestate.set('valid', out.valid[1] * 10 + out.valid[2])
	gamestate.set('gap', math.floor((math.abs(out.x[1] - orbit.position.x)
		+ math.abs(out.vz[1] - orbit.velocity.z)) * 1e6 + 0.5))
	gamestate.set('unknown', out.x[2])
end
)";
	m_scene.createEntity("probe").addComponent<component::LuaScript>().scriptPath =
			(dir / "probe.lua").generic_string();
	PhysicCommand::init(m_scene);
	m_scene.onStartRuntime();
	m_scene.getGameState().set("planet", static_cast<int64_t>(script::getEntityHandle(m_scene, m_planet)));
	core::Timestep ts;
	ts.forceUpdate(std::chrono::microseconds(16'667));
	m_scene.onUpdateRuntime(ts, false);
	const auto& state = m_scene.getGameState();
	const auto number = [&state](const char* iKey) -> double {
		const auto value = state.get(iKey);
		if (value && std::holds_alternative<int64_t>(*value))
			return static_cast<double>(std::get<int64_t>(*value));
		return value && std::holds_alternative<float>(*value) ? static_cast<double>(std::get<float>(*value)) : -1.0;
	};
	EXPECT_DOUBLE_EQ(number("count"), 2.0);
	EXPECT_DOUBLE_EQ(number("valid"), 10.0);
	EXPECT_DOUBLE_EQ(number("gap"), 0.0);
	EXPECT_DOUBLE_EQ(number("unknown"), 0.0);
	m_scene.onEndRuntime();
	std::error_code error;
	std::filesystem::remove_all(dir, error);
}
