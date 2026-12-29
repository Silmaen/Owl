/**
 * @file Atmosphere_test.cpp
 * @author Silmaen
 * @date 13/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <physics/PhysicCommand.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/SceneSerializer.h>
#include <scene/component/components.h>
#include <script/EntityHandle.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <system_error>
#include <variant>
#include <vector>

using namespace owl;
using namespace owl::scene;

namespace {

auto makeFrame() -> core::Timestep {
	core::Timestep ts;
	ts.forceUpdate(std::chrono::microseconds(16'667));
	return ts;
}

constexpr double g_Radius = 100'000.0;

// A world without pull of its own: the air of a sphere of 100 km, the world gravity pulling down.
auto addAirWorld(Scene& ioScene, const float iDensity, const float iScaleHeight) -> Entity {
	auto planet = ioScene.createEntity("planet");
	planet.addComponent<component::WorldPosition>().position = {0.0, -g_Radius, 0.0};
	auto& source = planet.addComponent<component::GravitySource>();
	source.strength = 0.f;
	source.radius = static_cast<float>(g_Radius);
	auto& air = planet.addComponent<component::Atmosphere>();
	air.surfaceDensity = iDensity;
	air.scaleHeight = iScaleHeight;
	air.height = 50'000.f;
	return planet;
}

auto addBall(Scene& ioScene, const math::vec3f& iPosition, const float iDragArea) -> Entity {
	auto ball = ioScene.createEntity("ball");
	ball.getComponent<component::Transform>().transform.translation() = iPosition;
	auto& [body] = ball.addComponent<component::PhysicBody>();
	body.type = SceneBody::BodyType::Dynamic;
	body.dimension = SceneBody::Dimension::Space;
	body.shape = SceneBody::Shape::Sphere;
	body.colliderSize = {0.5f, 0.5f, 0.5f};
	body.dragArea = iDragArea;
	return ball;
}

class AtmosphereTest : public testing::Test {
protected:
	void SetUp() override { core::Log::init(core::Log::Level::Off); }

	void TearDown() override { core::Log::invalidate(); }
};

}// namespace

TEST_F(AtmosphereTest, TheDensityFallsWithTheAltitude) {
	component::Atmosphere air;
	air.surfaceDensity = 1.2f;
	air.scaleHeight = 1000.f;
	air.height = 5000.f;
	EXPECT_NEAR(air.getDensity(0.0), 1.2, 1e-6);
	EXPECT_NEAR(air.getDensity(-50.0), 1.2, 1e-6);
	EXPECT_NEAR(air.getDensity(1000.0), 1.2 / std::exp(1.0), 1e-6);
	EXPECT_EQ(air.getDensity(5001.0), 0.0);
	EXPECT_NEAR(air.getPressure(0.0, 9.81), 1.2 * 9.81 * 1000.0, 1e-3);
	air.enabled = false;
	EXPECT_EQ(air.getDensity(0.0), 0.0);
}

TEST_F(AtmosphereTest, TheAirIsReadAtAPoint) {
	Scene scene;
	const auto planet = addAirWorld(scene, 1.2f, 1000.f);
	const auto sample = physics::PhysicCommand::getAtmosphereAt(scene, {0.0, 1000.0, 0.0});
	ASSERT_TRUE(sample.has_value());
	EXPECT_EQ(sample->source, planet.getUUID());
	EXPECT_NEAR(sample->altitude, 1000.0, 1e-6);
	EXPECT_NEAR(sample->density, 1.2 / std::exp(1.0), 1e-6);
	EXPECT_FALSE(physics::PhysicCommand::getAtmosphereAt(scene, {0.0, 60'000.0, 0.0}).has_value());
}

TEST_F(AtmosphereTest, AFallingBodyReachesItsTerminalSpeed) {
	Scene scene;
	addAirWorld(scene, 1.2f, 1.e7f);
	const auto ball = addBall(scene, {0.f, 3000.f, 0.f}, 0.5f);
	const auto still = addBall(scene, {10.f, 3000.f, 0.f}, 0.f);
	scene.onStartRuntime();
	for (int frame = 0; frame < 900; ++frame) scene.onUpdateRuntime(makeFrame(), false);
	const auto mass = static_cast<double>(physics::PhysicCommand::getMass(ball));
	const double terminal = std::sqrt(2.0 * mass * 9.81 / (1.2 * 0.5));
	EXPECT_NEAR(-static_cast<double>(physics::PhysicCommand::getVelocity3D(ball).y()), terminal, terminal * 0.02);
	// Without a drag area, the body falls freely.
	EXPECT_NEAR(-physics::PhysicCommand::getVelocity3D(still).y(), 9.81f * 15.f, 1.f);
	scene.onEndRuntime();
}

TEST_F(AtmosphereTest, TheComponentAndTheDragAreaRoundTrip) {
	const auto scene = mkShared<Scene>();
	addAirWorld(*scene, 0.5f, 700.f);
	addBall(*scene, {0.f, 0.f, 0.f}, 2.5f);
	const auto text = SceneSerializer(scene).serializeToString();
	const auto loaded = mkShared<Scene>();
	ASSERT_TRUE(
			SceneSerializer(loaded).deserializeFromBuffer(std::vector<uint8_t>(text.begin(), text.end())).has_value());
	const auto airs = loaded->view<component::Atmosphere>();
	ASSERT_EQ(airs.size(), 1u);
	const auto& air = airs.get<component::Atmosphere>(airs.front());
	EXPECT_FLOAT_EQ(air.surfaceDensity, 0.5f);
	EXPECT_FLOAT_EQ(air.scaleHeight, 700.f);
	EXPECT_FLOAT_EQ(air.height, 50'000.f);
	const auto bodies = loaded->view<component::PhysicBody>();
	ASSERT_EQ(bodies.size(), 1u);
	EXPECT_FLOAT_EQ(bodies.get<component::PhysicBody>(bodies.front()).body.dragArea, 2.5f);
}

TEST_F(AtmosphereTest, LuaReadsTheAirAndSetsTheDragArea) {
	const auto dir = std::filesystem::temp_directory_path() / "owl_atmosphere_lua";
	std::filesystem::create_directories(dir);
	std::ofstream{dir / "probe.lua"} << R"(
function on_tick(dt)
	local density, pressure, altitude = physics.get_atmosphere(0, 1000, 0)
	gamestate.set('density', density)
	gamestate.set('altitude', altitude)
	gamestate.set('outside', physics.get_atmosphere(0, 60000, 0) == nil)
	physics.set_drag_area(gamestate.get('ball'), 3)
end
)";
	Scene scene;
	addAirWorld(scene, 1.2f, 1000.f);
	const auto ball = addBall(scene, {0.f, 3000.f, 0.f}, 0.f);
	scene.createEntity("probe").addComponent<component::LuaScript>().scriptPath = (dir / "probe.lua").generic_string();
	scene.onStartRuntime();
	scene.getGameState().set("ball", static_cast<int64_t>(script::getEntityHandle(scene, ball)));
	for (int i = 0; i < 3; ++i) scene.onUpdateRuntime(makeFrame(), false);
	const auto& state = scene.getGameState();
	const auto read = [&state](const char* iKey) -> float {
		const auto value = state.get(iKey);
		if (value && std::holds_alternative<int64_t>(*value))
			return static_cast<float>(std::get<int64_t>(*value));
		return value && std::holds_alternative<float>(*value) ? std::get<float>(*value) : -1.f;
	};
	EXPECT_NEAR(read("density"), 1.2f / std::exp(1.f), 1e-4f);
	EXPECT_NEAR(read("altitude"), 1000.f, 1e-2f);
	EXPECT_TRUE(std::get<bool>(state.get("outside").value_or(false)));
	EXPECT_FLOAT_EQ(ball.getComponent<component::PhysicBody>().body.dragArea, 3.f);
	scene.onEndRuntime();
	std::error_code error;
	std::filesystem::remove_all(dir, error);
}

TEST_F(AtmosphereTest, TheWindTurnsWithTheAltitudeAndGusts) {
	component::Atmosphere air;
	EXPECT_FALSE(air.hasWind());
	EXPECT_EQ(air.getWind(0.0, {0.0, 0.0, 0.0}, 0.0).norm(), 0.0);
	air.wind = {10.f, 0.f, 0.f};
	air.windAloft = {0.f, 0.f, 30.f};
	air.windAloftAltitude = 2000.f;
	air.height = 5000.f;
	EXPECT_TRUE(air.hasWind());
	const auto low = air.getWind(0.0, {0.0, 0.0, 0.0}, 0.0);
	EXPECT_NEAR(low.x(), 10.0, 1e-6);
	const auto middle = air.getWind(1000.0, {0.0, 0.0, 0.0}, 0.0);
	EXPECT_NEAR(middle.x(), 5.0, 1e-5);
	EXPECT_NEAR(middle.z(), 15.0, 1e-5);
	EXPECT_NEAR(air.getWind(3000.0, {0.0, 0.0, 0.0}, 0.0).z(), 30.0, 1e-5);
	EXPECT_EQ(air.getWind(6000.0, {0.0, 0.0, 0.0}, 0.0).norm(), 0.0);
	air.gustStrength = 4.f;
	air.gustScale = 20.f;
	double spread = 0.0;
	for (int index = 0; index < 32; ++index) {
		const math::vec3d point{index * 7.3, 0.0, index * 3.1};
		const auto gusty = air.getWind(0.0, point, index * 0.5);
		EXPECT_LE((gusty - low).norm(), 4.0 * std::sqrt(3.0) + 1e-6);
		spread = std::max(spread, (gusty - low).norm());
	}
	EXPECT_GT(spread, 0.1);
	air.enabled = false;
	EXPECT_EQ(air.getWind(0.0, {0.0, 0.0, 0.0}, 0.0).norm(), 0.0);
}

TEST_F(AtmosphereTest, TheWindBlowsAlongTheSurfaceAndPushesTheBodies) {
	Scene scene;
	auto planet = addAirWorld(scene, 1.2f, 1.e7f);
	planet.getComponent<component::Atmosphere>().wind = {20.f, 50.f, 0.f};
	planet.getComponent<component::Atmosphere>().windAloft = {20.f, 50.f, 0.f};
	const auto wind = physics::PhysicCommand::getWindAt(scene, {0.0, 1000.0, 0.0});
	EXPECT_NEAR(wind.x(), 20.0, 1e-4);
	EXPECT_NEAR(wind.y(), 0.0, 1e-4);
	EXPECT_EQ(physics::PhysicCommand::getWindAt(scene, {0.0, 60'000.0, 0.0}).norm(), 0.0);
	const auto ball = addBall(scene, {0.f, 3000.f, 0.f}, 0.5f);
	const auto still = addBall(scene, {10.f, 3000.f, 0.f}, 0.f);
	scene.onStartRuntime();
	for (int frame = 0; frame < 60; ++frame) scene.onUpdateRuntime(makeFrame(), false);
	EXPECT_GT(physics::PhysicCommand::getVelocity3D(ball).x(), 0.1f);
	EXPECT_NEAR(physics::PhysicCommand::getVelocity3D(still).x(), 0.f, 1e-4f);
	scene.onEndRuntime();
}

TEST_F(AtmosphereTest, TheWindGoesThroughTheFileAndLua) {
	const auto dir = std::filesystem::temp_directory_path() / "owl_atmosphere_wind";
	std::filesystem::create_directories(dir);
	std::ofstream{dir / "probe.lua"} << R"(
function on_tick(dt)
	local x, y, z = physics.get_wind(0, 1000, 0)
	gamestate.set('wind_x', x)
	gamestate.set('wind_y', y)
end
)";
	const auto scene = mkShared<Scene>();
	auto planet = addAirWorld(*scene, 1.2f, 1000.f);
	auto& air = planet.getComponent<component::Atmosphere>();
	air.wind = {7.f, 0.f, 0.f};
	air.windAloft = {1.f, 2.f, 3.f};
	air.windAloftAltitude = 800.f;
	air.gustStrength = 2.f;
	air.gustScale = 40.f;
	const auto text = SceneSerializer(scene).serializeToString();
	const auto loaded = mkShared<Scene>();
	ASSERT_TRUE(
			SceneSerializer(loaded).deserializeFromBuffer(std::vector<uint8_t>(text.begin(), text.end())).has_value());
	const auto airs = loaded->view<component::Atmosphere>();
	ASSERT_EQ(airs.size(), 1u);
	const auto& read = airs.get<component::Atmosphere>(airs.front());
	EXPECT_FLOAT_EQ(read.wind.x(), 7.f);
	EXPECT_FLOAT_EQ(read.windAloft.z(), 3.f);
	EXPECT_FLOAT_EQ(read.windAloftAltitude, 800.f);
	EXPECT_FLOAT_EQ(read.gustStrength, 2.f);
	EXPECT_FLOAT_EQ(read.gustScale, 40.f);
	air.windAloft = air.wind;
	air.gustStrength = 0.f;
	scene->createEntity("probe").addComponent<component::LuaScript>().scriptPath = (dir / "probe.lua").generic_string();
	scene->onStartRuntime();
	for (int i = 0; i < 2; ++i) scene->onUpdateRuntime(makeFrame(), false);
	const auto value = [&scene](const char* iKey) -> float {
		const auto stored = scene->getGameState().get(iKey);
		if (stored && std::holds_alternative<int64_t>(*stored))
			return static_cast<float>(std::get<int64_t>(*stored));
		return stored && std::holds_alternative<float>(*stored) ? std::get<float>(*stored) : -100.f;
	};
	EXPECT_NEAR(value("wind_x"), 7.f, 1e-3f);
	EXPECT_NEAR(value("wind_y"), 0.f, 1e-3f);
	scene->onEndRuntime();
	std::error_code error;
	std::filesystem::remove_all(dir, error);
}

TEST_F(AtmosphereTest, TheWindTurnsTheCloudShells) {
	component::Atmosphere air;
	renderer::PlanetSettings settings;
	settings.radius = 1000.0;
	renderer::PlanetShell clouds;
	clouds.height = 100.f;
	renderer::PlanetShell ring;
	ring.kind = renderer::PlanetShellKind::Ring;
	settings.shells.push_back(clouds);
	settings.shells.push_back(ring);
	EXPECT_EQ(component::cloudWindSpins(air, settings, {0.0, 1.0, 0.0})[0], 0.f);
	air.wind = {11.f, 5.f, 0.f};
	air.windAloft = air.wind;
	const auto spins = component::cloudWindSpins(air, settings, {0.0, 1.0, 0.0});
	EXPECT_NEAR(spins[0], 11.f / 1100.f * 180.f / std::numbers::pi_v<float>, 1e-4f);
	EXPECT_EQ(spins[1], 0.f);
}

TEST(AtmosphereProfile, TheProfileGivesTheDensityTemperatureAndSpeedOfSound) {
	component::Atmosphere air;
	EXPECT_NEAR(air.getSpeedOfSound(0.0), 340.3, 0.5);
	EXPECT_NEAR(air.getTemperature(5000.0), 288.15, 1e-3);
	air.profile = {{.altitude = 10'000.f, .density = 0.4135f, .temperature = 223.f, .molarMass = 0.02897f},
				   {.altitude = 0.f, .density = 1.225f, .temperature = 288.15f, .molarMass = 0.02897f}};
	air = air.clamped();
	ASSERT_EQ(air.profile.front().altitude, 0.f);
	EXPECT_NEAR(air.getDensity(0.0), 1.225, 1e-5);
	EXPECT_NEAR(air.getDensity(10'000.0), 0.4135, 1e-5);
	EXPECT_NEAR(air.getDensity(5'000.0), std::sqrt(1.225 * 0.4135), 1e-4) << "log interpolation";
	EXPECT_NEAR(air.getTemperature(5'000.0), (288.15 + 223.0) / 2.0, 1e-3);
	EXPECT_NEAR(air.getPressure(0.0, 9.81), 101'325.0, 150.0) << "ideal gas law";
	EXPECT_NEAR(air.getSpeedOfSound(10'000.0), 299.4, 0.5);
	EXPECT_LT(air.getDensity(15'000.0), 0.4135 * 0.5);
	air.height = 12'000.f;
	EXPECT_DOUBLE_EQ(air.getDensity(13'000.0), 0.0);
}
