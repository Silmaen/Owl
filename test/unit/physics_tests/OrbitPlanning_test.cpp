/**
 * @file OrbitPlanning_test.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <core/Timestep.h>
#include <core/UUID.h>
#include <core/task/Scheduler.h>
#include <math/Orbit.h>
#include <math/OrbitTransfer.h>
#include <physics/OrbitPlanning.h>
#include <physics/PhysicCommand.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/SceneSerializer.h>
#include <scene/component/components.h>
#include <script/EntityHandle.h>

#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <variant>
#include <vector>

using namespace owl;
using namespace owl::physics;
using namespace owl::scene;

namespace {

constexpr double g_Mu = 1e6;

class OrbitPlanningTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		OWL_REQUIRE_MODULE(PHYSICS);
		m_scene.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
		m_planet = addSource("planet", {0.f, 0.f, 0.f}, 100.f, 100.f);
	}

	void TearDown() override {
		PhysicCommand::destroy(m_scene);
		core::Log::invalidate();
	}

	auto addSource(const std::string& iName, const math::vec3f& iPosition, const float iStrength, const float iRadius)
			-> Entity {
		auto entity = m_scene.createEntity(iName);
		entity.getComponent<component::Transform>().transform.translation() = iPosition;
		auto& source = entity.addComponent<component::GravitySource>();
		source.type = component::GravitySource::Type::Point;
		source.strength = iStrength;
		source.radius = iRadius;
		return entity;
	}

	// A prediction without a scheduler: computed by the request.
	auto predict(const TrajectorySettings& iSettings) -> Trajectory {
		PhysicCommand::init(m_scene);
		Trajectory trajectory;
		const auto request = PhysicCommand::requestTrajectory(m_scene, {}, iSettings);
		EXPECT_NE(request, 0U);
		EXPECT_EQ(PhysicCommand::takeTrajectory(m_scene, request, trajectory), TrajectoryStatus::Ready);
		EXPECT_TRUE(trajectory.complete);
		return trajectory;
	}

	// Runs a script of one tick and gives back the state it wrote.
	void runScript(const std::string& iText) {
		const auto dir = std::filesystem::temp_directory_path() / "owl_orbit_planning_lua";
		std::filesystem::create_directories(dir);
		std::ofstream{dir / "probe.lua"} << iText;
		m_scene.createEntity("probe").addComponent<component::LuaScript>().scriptPath =
				(dir / "probe.lua").generic_string();
		PhysicCommand::init(m_scene);
		m_scene.onStartRuntime();
		m_scene.getGameState().set("planet", static_cast<int64_t>(script::getEntityHandle(m_scene, m_planet)));
		core::Timestep ts;
		ts.forceUpdate(std::chrono::microseconds(16'667));
		m_scene.onUpdateRuntime(ts, false);
		m_scene.onEndRuntime();
		std::error_code error;
		std::filesystem::remove_all(dir, error);
	}

	[[nodiscard]] auto isTrue(const char* iKey) const -> bool {
		const auto value = m_scene.getGameState().get(iKey);
		return value && std::holds_alternative<bool>(*value) && std::get<bool>(*value);
	}

	Scene m_scene;
	Entity m_planet;
};

auto circular(const double iRadius) -> math::OrbitState { return math::toOrbitState({.semiMajorAxis = iRadius}, g_Mu); }

// Semi-major axis of a circular orbit after a small constant thrust along the velocity: da/dt = 2 a_t sqrt(a^3 / mu).
auto spiralAxis(const double iRadius, const double iThrust, const double iSeconds) -> double {
	const double inverseRoot = 1.0 / std::sqrt(iRadius) - iThrust * iSeconds / std::sqrt(g_Mu);
	return 1.0 / (inverseRoot * inverseRoot);
}

void expectNear(const math::vec3d& iA, const math::vec3d& iB, const double iTolerance) {
	EXPECT_LT((iA - iB).norm(), iTolerance);
}

}// namespace

TEST_F(OrbitPlanningTest, WithoutForcesThePredictionIsKeplersOrbit) {
	const math::OrbitElements elements{.semiMajorAxis = 500.0, .eccentricity = 0.3, .inclination = 0.4};
	const double period = elements.getPeriod(g_Mu);
	m_scene.setRailsTime(1'000.0);
	const auto path = predict({.duration = 1.25 * period, .samples = 64, .start = math::toOrbitState(elements, g_Mu)});
	ASSERT_EQ(path.samples.size(), 64U);
	EXPECT_NEAR(path.samples.back().time, 1'000.0 + 1.25 * period, 1e-9);
	const double energy = -g_Mu / (2.0 * elements.semiMajorAxis);
	for (const auto& sample: path.samples) {
		const auto exact = math::toOrbitState(math::advanceOrbit(elements, g_Mu, sample.time - 1'000.0), g_Mu);
		expectNear(sample.state.position, exact.position, 1e-3);
		EXPECT_NEAR(0.5 * sample.state.velocity.normSq() - g_Mu / sample.state.position.norm(), energy, 1e-5 * -energy);
	}
	// The start on the periapsis is no passage.
	ASSERT_EQ(path.events.size(), 2U);
	EXPECT_EQ(path.events[0].type, TrajectoryEvent::Type::Apoapsis);
	EXPECT_NEAR(path.events[0].time, 1'000.0 + 0.5 * period, 1e-4);
	EXPECT_NEAR(path.events[0].state.position.norm(), elements.getApoapsis(), 1e-3);
	EXPECT_EQ(path.events[1].type, TrajectoryEvent::Type::Periapsis);
	EXPECT_NEAR(path.events[1].time, 1'000.0 + period, 1e-4);
	EXPECT_EQ(path.events[1].body, m_planet.getUUID());
}

TEST_F(OrbitPlanningTest, ASmallThrustClimbsTheSpiral) {
	constexpr double thrust = 1e-4;
	constexpr double seconds = 700.0;
	const auto path = predict({.duration = seconds,
							   .samples = 2,
							   .start = circular(500.0),
							   .thrusts = {{.start = 0.0, .end = seconds, .acceleration = thrust}}});
	const auto& end = path.samples.back().state;
	EXPECT_NEAR(math::toOrbitElements(end, g_Mu).semiMajorAxis, spiralAxis(500.0, thrust, seconds), 0.01);
}

TEST_F(OrbitPlanningTest, AFallMeetsTheAirThenTheGround) {
	auto& air = m_planet.addComponent<component::Atmosphere>();
	air.height = 50.f;
	const auto path = predict({.duration = 60.0,
							   .samples = 32,
							   .start = math::OrbitState{.position = {0.0, 200.0, 0.0}, .velocity = {0.0, 0.0, 0.0}}});
	// Time of a fall from rest at r0 down to r: sqrt(r0^3 / (2 mu)) (sqrt(x (1 - x)) + acos(sqrt(x))), x = r / r0.
	const auto fall = [](const double iX) -> double {
		return std::sqrt(8e6 / (2.0 * g_Mu)) * (std::sqrt(iX * (1.0 - iX)) + std::acos(std::sqrt(iX)));
	};
	ASSERT_EQ(path.events.size(), 2U);
	EXPECT_EQ(path.events[0].type, TrajectoryEvent::Type::EnterAir);
	EXPECT_NEAR(path.events[0].time, fall(0.75), 1e-5);
	EXPECT_EQ(path.events[1].type, TrajectoryEvent::Type::GroundHit);
	EXPECT_NEAR(path.events[1].time, fall(0.5), 1e-5);
	EXPECT_NEAR(path.samples.back().time, path.events[1].time, 1e-9);
	EXPECT_NEAR(path.samples.back().state.position.norm(), 100.0, 1e-5);
}

TEST_F(OrbitPlanningTest, TheAirSlowsAndABurnFollowsTheRocketEquation) {
	m_planet.getComponent<component::GravitySource>().strength = 0.f;
	auto& air = m_planet.addComponent<component::Atmosphere>();
	air.height = 50.f;
	air.scaleHeight = 1e9f;
	const auto slowed = predict({.duration = 1.0,
								 .samples = 2,
								 .start = math::OrbitState{.position = {0.0, 120.0, 0.0}, .velocity = {10.0, 0.0, 0.0}},
								 .mass = 10.0,
								 .dragByMach = {{5.0, 2.0}, {0.0, 2.0}}});
	// v = v0 / (1 + k v0 t), k = density area / (2 mass).
	EXPECT_NEAR(slowed.samples.back().state.velocity.x(), 10.0 / (1.0 + 0.5 * 1.225 * 2.0 / 10.0 * 10.0), 1e-4);

	const auto burnt = predict({.duration = 4.0,
								.samples = 2,
								.start = math::OrbitState{.position = {0.0, 500.0, 0.0}, .velocity = {0.0, 0.0, 0.0}},
								.mass = 100.0,
								.thrusts = {{.start = 1.0,
											 .end = 3.0,
											 .direction = {0.0, 5.0, 0.0},
											 .frame = TrajectoryThrust::Frame::Inertial,
											 .force = 100.0,
											 .massFlow = 10.0}}});
	EXPECT_NEAR(burnt.samples.back().state.velocity.y(), 10.0 * std::log(100.0 / 80.0), 1e-6);
	EXPECT_NEAR(burnt.samples.back().mass, 80.0, 1e-9);
}

TEST_F(OrbitPlanningTest, AMovingMoonIsEnteredWhenTheOrbitsSay) {
	m_scene.getPhysicsSettings().gravityModel = PhysicsSettings::GravityModel::Patched;
	const math::OrbitElements moonElements{.semiMajorAxis = 2000.0, .meanAnomaly = 1.59};
	const auto moonState = math::toOrbitState(moonElements, g_Mu);
	auto moon = addSource("moon",
						  {static_cast<float>(moonState.position.x()), 0.f, static_cast<float>(moonState.position.z())},
						  1.f, 50.f);
	auto& orbit = moon.addComponent<component::Orbit>();
	orbit.parent = m_planet.getUUID();
	orbit.setElements(moonElements);
	const auto craft = math::toOrbitState({.semiMajorAxis = 1250.0, .eccentricity = 0.6}, g_Mu);
	const double influence = math::sphereOfInfluence(2000.0, 2500.0, g_Mu);
	const auto expected = math::findSphereCrossing(craft, g_Mu, moonState, influence, 138.0, 500);
	ASSERT_TRUE(expected.has_value());
	const auto path = predict({.duration = 138.0, .start = craft, .reference = moon.getUUID()});
	ASSERT_FALSE(path.events.empty());
	EXPECT_EQ(path.events.front().type, TrajectoryEvent::Type::EnterInfluence);
	EXPECT_EQ(path.events.front().body, moon.getUUID());
	EXPECT_NEAR(path.events.front().time, *expected, 1e-3);
	EXPECT_NEAR(path.events.front().state.position.norm(), influence, 1e-3);
	expectNear(path.samples.front().state.position, craft.position - moonState.position, 1e-6);
}

TEST_F(OrbitPlanningTest, AWorkerAnswersLaterAndTheEndOfTheWorldCancels) {
	core::task::Scheduler scheduler;
	PhysicCommand::init(m_scene);
	m_scene.setTaskScheduler(&scheduler);
	const TrajectorySettings settings{.duration = 50.0, .start = circular(500.0)};
	// Thousands of revolutions: no worker is through them when they are asked for.
	const TrajectorySettings endless{.duration = 1e6, .start = circular(500.0)};
	const auto request = PhysicCommand::requestTrajectory(m_scene, {}, settings);
	ASSERT_NE(request, 0U);
	Trajectory path;
	scheduler.waitEmptyQueue();
	ASSERT_EQ(PhysicCommand::takeTrajectory(m_scene, request, path), TrajectoryStatus::Ready);
	EXPECT_TRUE(path.complete);
	EXPECT_EQ(PhysicCommand::takeTrajectory(m_scene, request, path), TrajectoryStatus::Unknown);

	const auto dropped = PhysicCommand::requestTrajectory(m_scene, {}, endless);
	EXPECT_EQ(PhysicCommand::takeTrajectory(m_scene, dropped, path), TrajectoryStatus::Pending);
	EXPECT_TRUE(PhysicCommand::cancelTrajectory(m_scene, dropped));
	EXPECT_FALSE(PhysicCommand::cancelTrajectory(m_scene, dropped));
	const auto orphan = PhysicCommand::requestTrajectory(m_scene, {}, endless);
	PhysicCommand::destroy(m_scene);
	scheduler.waitEmptyQueue();
	EXPECT_EQ(PhysicCommand::takeTrajectory(m_scene, orphan, path), TrajectoryStatus::Unknown);
	EXPECT_EQ(PhysicCommand::requestTrajectory(m_scene, {}, settings), 0U);
	m_scene.setTaskScheduler(nullptr);
}

TEST_F(OrbitPlanningTest, ABadRequestIsRefused) {
	PhysicCommand::init(m_scene);
	const auto request = [this](const TrajectorySettings& iSettings) -> uint64_t {
		return PhysicCommand::requestTrajectory(m_scene, {}, iSettings);
	};
	EXPECT_EQ(request({}), 0U);
	EXPECT_EQ(request({.duration = 0.0, .start = circular(500.0)}), 0U);
	EXPECT_EQ(request({.start = circular(500.0), .reference = core::UUID{42}}), 0U);
}

TEST_F(OrbitPlanningTest, AThrustOnRailsClimbsTheSpiralThenStops) {
	constexpr double thrust = 1e-4;
	ASSERT_TRUE(PhysicCommand::setRailsOrbit(m_scene, 7,
											 {.reference = m_planet.getUUID(), .elements = {.semiMajorAxis = 500.0}}));
	ASSERT_TRUE(PhysicCommand::setRailsThrust(m_scene, 7, {thrust, 0.0, 0.0}, 700.0));
	EXPECT_FALSE(PhysicCommand::setRailsThrust(m_scene, 8, {thrust, 0.0, 0.0}));
	const auto axisAt = [this](const double iTime) -> double {
		return m_scene.getRailsOrbits().at(7).getElementsAt(g_Mu, iTime).semiMajorAxis;
	};
	EXPECT_NEAR(axisAt(350.0), spiralAxis(500.0, thrust, 350.0), 0.01);
	EXPECT_NEAR(axisAt(700.0), spiralAxis(500.0, thrust, 700.0), 0.01);
	EXPECT_EQ(axisAt(5'000.0), axisAt(700.0));
	// A push along the normal turns the plane and keeps the size.
	ASSERT_TRUE(PhysicCommand::setRailsThrust(m_scene, 7, {0.0, 1e-2, 0.0}));
	const auto turned = m_scene.getRailsOrbits().at(7).getElementsAt(g_Mu, 20.0);
	EXPECT_GT(turned.inclination, 1e-3);
	EXPECT_NEAR(turned.semiMajorAxis, 500.0, 0.05);
}

TEST_F(OrbitPlanningTest, AThrustOnRailsIsTheSameWhateverTheTicks) {
	const RailsOrbit direct{.reference = m_planet.getUUID(),
							.elements = {.semiMajorAxis = 500.0, .eccentricity = 0.2, .inclination = 0.3},
							.thrust = {1e-2, 2e-3, 1e-3},
							.thrustEnd = 400.0};
	RailsOrbit ticked = direct;
	for (int tick = 0; tick < 557; ++tick) ticked.advanceThrust(g_Mu, 0.7 * tick);
	EXPECT_GT(ticked.epoch, 380.0);
	for (const double time: {390.0, 400.0, 1'000.0}) {
		const auto once = direct.getElementsAt(g_Mu, time);
		const auto often = ticked.getElementsAt(g_Mu, time);
		EXPECT_EQ(once.semiMajorAxis, often.semiMajorAxis);
		EXPECT_EQ(once.eccentricity, often.eccentricity);
		EXPECT_EQ(once.meanAnomaly, often.meanAnomaly);
	}
	// The clock of the scene moves the record on.
	m_scene.getRailsOrbits()[7] = direct;
	PhysicCommand::init(m_scene);
	m_scene.onStartRuntime();
	m_scene.setRailsTime(100.0);
	core::Timestep ts;
	ts.forceUpdate(std::chrono::microseconds(16'667));
	m_scene.onUpdateRuntime(ts, false);
	EXPECT_GT(m_scene.getRailsOrbits().at(7).epoch, 90.0);
	m_scene.onEndRuntime();
}

TEST_F(OrbitPlanningTest, AThrustIsSavedWithItsRecord) {
	const auto scene = mkShared<Scene>();
	scene->getRailsOrbits()[1] = {.elements = {.semiMajorAxis = 500.0},
								  .thrust = {1e-3, 0.0, -2e-3},
								  .thrustEnd = 12.5};
	scene->getRailsOrbits()[2] = {.elements = {.semiMajorAxis = 500.0}, .thrust = {1e-3, 0.0, 0.0}};
	scene->getRailsOrbits()[3] = {.elements = {.semiMajorAxis = 500.0}};
	const auto text = SceneSerializer(scene).serializeToString();
	const auto loaded = mkShared<Scene>();
	ASSERT_TRUE(
			SceneSerializer(loaded).deserializeFromBuffer(std::vector<uint8_t>(text.begin(), text.end())).has_value());
	const auto& records = loaded->getRailsOrbits();
	ASSERT_EQ(records.size(), 3U);
	EXPECT_EQ(records.at(1).thrust, (math::vec3d{1e-3, 0.0, -2e-3}));
	EXPECT_DOUBLE_EQ(records.at(1).thrustEnd, 12.5);
	EXPECT_TRUE(std::isinf(records.at(2).thrustEnd));
	// As a record of a file without a thrust.
	EXPECT_FALSE(records.at(3).isThrusting());
}

TEST_F(OrbitPlanningTest, ATransferGridHoldsTheSingleTransfers) {
	core::task::Scheduler scheduler;
	m_scene.setTaskScheduler(&scheduler);
	const RailsOrbit inner{.reference = m_planet.getUUID(), .elements = {.semiMajorAxis = 500.0}};
	const RailsOrbit outer{.reference = m_planet.getUUID(),
						   .elements = {.semiMajorAxis = 900.0, .inclination = 0.1, .meanAnomaly = 1.0}};
	ASSERT_TRUE(PhysicCommand::setRailsOrbit(m_scene, 1, inner));
	ASSERT_TRUE(PhysicCommand::setRailsOrbit(m_scene, 2, outer));
	const std::array<double, 6> departures{0.0, 10.0, 20.0, 30.0, 40.0, 50.0};
	const std::array<double, 7> durations{0.0, 20.0, 35.0, 50.0, 65.0, 80.0, 1e5};
	const auto grid = PhysicCommand::solveTransferGrid(m_scene, 1, 2, departures, durations);
	m_scene.setTaskScheduler(nullptr);
	ASSERT_TRUE(grid.has_value());
	ASSERT_EQ(grid->valid.size(), departures.size() * durations.size());
	size_t solved = 0;
	for (size_t index = 0; index < grid->valid.size(); ++index) {
		const double departure = departures[index / durations.size()];
		const double duration = durations[index % durations.size()];
		const auto start = math::toOrbitState(inner.getElementsAt(g_Mu, departure), g_Mu);
		const auto goal = math::toOrbitState(outer.getElementsAt(g_Mu, departure + duration), g_Mu);
		const bool longWay = (start.position ^ goal.position) * (start.position ^ start.velocity) < 0.0;
		const auto single = math::solveLambert(start.position, goal.position, duration, g_Mu, longWay);
		ASSERT_EQ(grid->valid[index] != 0, single.has_value()) << index;
		if (!single)
			continue;
		++solved;
		EXPECT_DOUBLE_EQ(grid->departureSpeed[index], (single->departureVelocity - start.velocity).norm());
		EXPECT_DOUBLE_EQ(grid->arrivalSpeed[index], (goal.velocity - single->arrivalVelocity).norm());
	}
	EXPECT_GT(solved, 10U);
	EXPECT_FALSE(PhysicCommand::solveTransferGrid(m_scene, 1, 9, departures, durations).has_value());
}

TEST_F(OrbitPlanningTest, LuaPlansAndBurns) {
	OWL_REQUIRE_MODULE(SCRIPT);
	runScript(R"(
function on_tick(dt)
	if gamestate.get('thrust') ~= nil then return end
	local planet = gamestate.get('planet')
	physics.set_rails_orbit(1, planet, 500, 0)
	physics.set_rails_orbit(2, planet, 900, 0, 0, 0, 0, 90)
	local inner, outer = physics.get_rails_orbit(1), physics.get_rails_orbit(2)

	local time, distance = physics.find_closest_approach(inner, outer, 200, 500)
	gamestate.set('approach', time > 0 and math.abs(distance - 400) < 0.01)
	local crossing = physics.find_sphere_crossing(inner, outer, 500, 200)
	gamestate.set('crossing', crossing ~= nil and crossing > 0 and crossing < time)

	local now = physics.get_rails_time()
	local grid = physics.solve_transfer_grid(1, 2, { now, now + 10 }, { 20, 35, 50 })
	local path = physics.read_rails_path(2, { now + 10 + 35 })
	local start = physics.read_rails_path(1, { now + 10 })
	local arc = physics.solve_lambert(planet, { start.x[1], start.y[1], start.z[1] },
		{ x = path.x[1], y = path.y[1], z = path.z[1] }, 35)
	local back = physics.solve_lambert(planet, { start.x[1], start.y[1], start.z[1] },
		{ x = path.x[1], y = path.y[1], z = path.z[1] }, 35, true)
	local function change(solution)
		if solution == nil then return -1 end
		return math.sqrt((solution.departure.x - start.vx[1]) ^ 2 + (solution.departure.y - start.vy[1]) ^ 2
			+ (solution.departure.z - start.vz[1]) ^ 2)
	end
	local found = grid.departure_dv[5]
	gamestate.set('grid', grid.count == 6 and grid.valid[5] == 1
		and math.min(math.abs(change(arc) - found), math.abs(change(back) - found)) < 1e-6)

	physics.set_rails_thrust(1, 0.01, 0, 0, now + 100)
	local thrust = physics.get_rails_orbit(1).thrust
	gamestate.set('thrust', thrust.prograde == 0.01 and thrust.stop == now + 100)
	gamestate.set('coasting', physics.get_rails_orbit(2).thrust == nil)

	local request = physics.request_trajectory(0, {
		duration = 50, samples = 16, mass = 10, reference = planet,
		position = inner.position, velocity = inner.velocity,
		thrusts = { { start = now + 10, stop = now + 20, direction = { 0, 1, 0 }, frame = 'inertial',
			force = 20, mass_flow = 0.1 } },
	})
	local status, flight = physics.poll_trajectory(request)
	gamestate.set('flight', status == 'ready' and flight.complete and flight.count == 16
		and math.abs(flight.mass[16] - 9) < 1e-9 and flight.vy[16] ~= 0 and #flight.time == 16)
	gamestate.set('read', (physics.poll_trajectory(request)) == 'unknown')
	gamestate.set('cancelled', not physics.cancel_trajectory(request))
	gamestate.set('refused', physics.request_trajectory(0, {}) == nil)

	local fall = physics.request_trajectory(0, { duration = 60, position = { 0, 200, 0 } })
	local _, hit = physics.poll_trajectory(fall)
	gamestate.set('ground', hit.events[#hit.events].type == 'ground' and hit.events[#hit.events].body == planet)
end
)");
	for (const auto* key:
		 {"approach", "crossing", "grid", "thrust", "coasting", "flight", "read", "cancelled", "refused", "ground"})
		EXPECT_TRUE(isTrue(key)) << key;
}
