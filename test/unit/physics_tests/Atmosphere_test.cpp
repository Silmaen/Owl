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

#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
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
