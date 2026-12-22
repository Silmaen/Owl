/**
 * @file Fluid_test.cpp
 * @author Silmaen
 * @date 21/12/2026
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
using namespace owl::physics;
using namespace owl::scene;

namespace {

auto addPond(Scene& ioScene, const math::vec3f& iPosition, const float iDensity = 1000.f) -> Entity {
	auto entity = ioScene.createEntity("pond");
	entity.getComponent<component::Transform>().transform.translation() = iPosition;
	auto& fluid = entity.addComponent<component::Fluid>();
	fluid.shape = component::Fluid::Shape::Box;
	fluid.density = iDensity;
	fluid.size = {20.f, 10.f, 20.f};
	return entity;
}

auto addBlock(Scene& ioScene, const math::vec3f& iPosition, const float iDensity, const float iBuoyancy) -> Entity {
	auto entity = ioScene.createEntity("block");
	entity.getComponent<component::Transform>().transform.translation() = iPosition;
	auto& [body] = entity.addComponent<component::PhysicBody>();
	body.type = SceneBody::BodyType::Dynamic;
	body.dimension = SceneBody::Dimension::Space;
	body.shape = SceneBody::Shape::Box;
	body.colliderSize = {1.f, 1.f, 1.f};
	body.density = iDensity;
	body.buoyancy = iBuoyancy;
	body.dragArea = 2.f;
	return entity;
}

class FluidTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		OWL_REQUIRE_MODULE(PHYSICS);
		m_scene.getPhysicsSettings().interpolate = false;
	}

	void TearDown() override {
		PhysicCommand::destroy(m_scene);
		core::Log::invalidate();
	}

	void run(const int iSteps) {
		for (int i = 0; i < iSteps; ++i) PhysicCommand::step(m_scene);
		PhysicCommand::writeFrameTransforms(m_scene);
	}

	Scene m_scene;
};

}// namespace

TEST_F(FluidTest, ABoxHoldsThePointsInsideAndGivesItsSurface) {
	addPond(m_scene, {0.f, 0.f, 0.f});
	const auto inside = PhysicCommand::getFluidAt(m_scene, {1.0, 2.0, -3.0});
	ASSERT_TRUE(inside.has_value());
	EXPECT_DOUBLE_EQ(inside->density, 1000.0);
	EXPECT_NEAR(inside->depth, 3.0, 1e-4);
	EXPECT_NEAR(inside->surfaceHeight, 5.0, 1e-4);
	EXPECT_FALSE(PhysicCommand::getFluidAt(m_scene, {1.0, 6.0, 0.0}).has_value());
	EXPECT_FALSE(PhysicCommand::getFluidAt(m_scene, {11.0, 0.0, 0.0}).has_value());
	EXPECT_FALSE(PhysicCommand::getFluidAt(m_scene, {0.0, -5.5, 0.0}).has_value());
}

TEST_F(FluidTest, TheScaleAndThePositionOfTheEntityApply) {
	auto pond = addPond(m_scene, {100.f, 20.f, 0.f});
	pond.getComponent<component::Transform>().transform.scale() = {1.f, 2.f, 1.f};
	const auto inside = PhysicCommand::getFluidAt(m_scene, {100.0, 25.0, 0.0});
	ASSERT_TRUE(inside.has_value());
	EXPECT_NEAR(inside->surfaceHeight, 30.0, 1e-4);
	EXPECT_NEAR(inside->depth, 5.0, 1e-4);
	pond.getComponent<component::Fluid>().enabled = false;
	EXPECT_FALSE(PhysicCommand::getFluidAt(m_scene, {100.0, 25.0, 0.0}).has_value());
}

TEST_F(FluidTest, ThePlanetOceanIsASphereAtTheRadiusOfItsGravitySource) {
	auto planet = m_scene.createEntity("planet");
	auto& source = planet.addComponent<component::GravitySource>();
	source.type = component::GravitySource::Type::Spherical;
	source.radius = 100.f;
	source.strength = 9.81f;
	auto& fluid = planet.addComponent<component::Fluid>();
	fluid.shape = component::Fluid::Shape::Sphere;
	fluid.radius = 0.f;
	const auto under = PhysicCommand::getFluidAt(m_scene, {0.0, 98.0, 0.0});
	ASSERT_TRUE(under.has_value());
	EXPECT_NEAR(under->depth, 2.0, 1e-4);
	EXPECT_NEAR(under->surfaceHeight, 100.0, 1e-4);
	EXPECT_FALSE(PhysicCommand::getFluidAt(m_scene, {0.0, 101.0, 0.0}).has_value());
	fluid.radius = 50.f;
	EXPECT_FALSE(PhysicCommand::getFluidAt(m_scene, {0.0, 98.0, 0.0}).has_value());
	EXPECT_TRUE(PhysicCommand::getFluidAt(m_scene, {0.0, 49.0, 0.0}).has_value());
}

TEST_F(FluidTest, TheSeaOfAPlanetTakesTheDensityOfItsLiquidAndItsRadius) {
	auto entity = m_scene.createEntity("planet");
	auto& planet = entity.addComponent<component::Planet>();
	planet.settings.radius = 200.0;
	planet.settings.liquids.push_back(renderer::PlanetLiquid::preset(renderer::PlanetLiquidPreset::Methane));
	planet.settings.seaLiquid = "methane";
	auto& fluid = entity.addComponent<component::Fluid>();
	fluid.shape = component::Fluid::Shape::Sphere;
	fluid.radius = 0.f;
	fluid.density = 1000.f;
	const auto under = PhysicCommand::getFluidAt(m_scene, {0.0, 195.0, 0.0});
	ASSERT_TRUE(under.has_value());
	EXPECT_NEAR(under->density, 450.0, 1e-3);
	EXPECT_NEAR(under->depth, 5.0, 1e-4);
	EXPECT_FALSE(PhysicCommand::getFluidAt(m_scene, {0.0, 201.0, 0.0}).has_value());
}

TEST_F(FluidTest, ALightBodyFloatsAtTheSurfaceAndAHeavyOneSinks) {
	m_scene.getPhysicsSettings().gravity = {0.f, -9.81f, 0.f};
	addPond(m_scene, {0.f, 0.f, 0.f});
	const auto light = addBlock(m_scene, {-5.f, -3.f, 0.f}, 500.f, 1.f);
	const auto heavy = addBlock(m_scene, {5.f, 3.f, 0.f}, 2000.f, 1.f);
	const auto dry = addBlock(m_scene, {0.f, -3.f, 6.f}, 500.f, 0.f);
	PhysicCommand::init(m_scene);
	run(900);
	// Half its height under the surface (y = 5), at rest.
	EXPECT_NEAR(light.getComponent<component::Transform>().transform.translation().y(), 5.f, 0.3f);
	EXPECT_LT(heavy.getComponent<component::Transform>().transform.translation().y(), -2.f);
	// Without a buoyancy the light body sinks like the others.
	EXPECT_LT(dry.getComponent<component::Transform>().transform.translation().y(), -2.f);
}

TEST_F(FluidTest, TheFluidFollowsTheGravityAndWorksWithoutAWorld) {
	m_scene.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	auto planet = m_scene.createEntity("planet");
	auto& source = planet.addComponent<component::GravitySource>();
	source.type = component::GravitySource::Type::Spherical;
	source.radius = 50.f;
	source.strength = 9.81f;
	auto& fluid = planet.addComponent<component::Fluid>();
	fluid.shape = component::Fluid::Shape::Sphere;
	fluid.radius = 60.f;
	const auto ball = addBlock(m_scene, {0.f, 52.f, 0.f}, 500.f, 1.f);
	PhysicCommand::init(m_scene);
	run(600);
	// Pushed up against the radial gravity: it floats at the sea level of 60.
	const auto position = ball.getComponent<component::Transform>().transform.translation();
	EXPECT_NEAR(position.norm(), 60.f, 0.5f);
}

TEST_F(FluidTest, TheComponentAndTheBuoyancyRoundTrip) {
	const auto scene = mkShared<Scene>();
	auto pond = addPond(*scene, {0.f, 0.f, 0.f}, 1250.f);
	pond.getComponent<component::Fluid>().shape = component::Fluid::Shape::Sphere;
	pond.getComponent<component::Fluid>().radius = 42.f;
	addBlock(*scene, {0.f, 0.f, 0.f}, 500.f, 0.75f);
	const auto text = SceneSerializer(scene).serializeToString();
	const auto loaded = mkShared<Scene>();
	ASSERT_TRUE(
			SceneSerializer(loaded).deserializeFromBuffer(std::vector<uint8_t>(text.begin(), text.end())).has_value());
	const auto fluids = loaded->view<component::Fluid>();
	ASSERT_EQ(fluids.size(), 1u);
	const auto& read = fluids.get<component::Fluid>(fluids.front());
	EXPECT_EQ(read.shape, component::Fluid::Shape::Sphere);
	EXPECT_EQ(read.density, 1250.f);
	EXPECT_EQ(read.radius, 42.f);
	const auto bodies = loaded->view<component::PhysicBody>();
	ASSERT_EQ(bodies.size(), 1u);
	EXPECT_EQ(bodies.get<component::PhysicBody>(bodies.front()).body.buoyancy, 0.75f);
}

TEST_F(FluidTest, LuaReadsTheFluidAndSetsTheBuoyancy) {
	const auto dir = std::filesystem::temp_directory_path() / "owl_fluid_lua";
	std::filesystem::create_directories(dir);
	std::ofstream{dir / "probe.lua"} << R"(
function on_tick(dt)
	local density, depth, surface = physics.get_fluid(0, 2, 0)
	gamestate.set('density', density)
	gamestate.set('depth', depth)
	gamestate.set('surface', surface)
	gamestate.set('outside', physics.get_fluid(0, 50, 0) == nil)
	physics.set_buoyancy(gamestate.get('block'), 0.5)
end
)";
	addPond(m_scene, {0.f, 0.f, 0.f});
	const auto block = addBlock(m_scene, {0.f, 8.f, 0.f}, 500.f, 0.f);
	m_scene.createEntity("probe").addComponent<component::LuaScript>().scriptPath =
			(dir / "probe.lua").generic_string();
	PhysicCommand::init(m_scene);
	m_scene.onStartRuntime();
	m_scene.getGameState().set("block", static_cast<int64_t>(script::getEntityHandle(m_scene, block)));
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
	EXPECT_NEAR(number("density"), 1000.0, 1e-3);
	EXPECT_NEAR(number("depth"), 3.0, 1e-3);
	EXPECT_NEAR(number("surface"), 5.0, 1e-3);
	EXPECT_TRUE(std::get<bool>(state.get("outside").value_or(false)));
	EXPECT_EQ(block.getComponent<component::PhysicBody>().body.buoyancy, 0.5f);
	m_scene.onEndRuntime();
	std::error_code error;
	std::filesystem::remove_all(dir, error);
}
