/**
 * @file SceneLuaBodies_test.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <core/Timestep.h>
#include <physics/PhysicCommand.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/component/components.h>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <variant>

using namespace owl;
using namespace owl::scene;

namespace {

class SceneLuaBodiesTest : public ::testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		m_dir = std::filesystem::temp_directory_path() / "owl_scene_lua_bodies_test";
		std::filesystem::remove_all(m_dir);
		std::filesystem::create_directories(m_dir);
		OWL_REQUIRE_MODULE(PHYSICS);
		OWL_REQUIRE_MODULE(SCRIPT);
	}

	void TearDown() override {
		std::filesystem::remove_all(m_dir);
		core::Log::invalidate();
	}

	[[nodiscard]] auto writeScript(const std::string& iName, const std::string& iCode) const -> std::string {
		const auto path = m_dir / iName;
		std::ofstream file(path);
		file << iCode;
		return path.string();
	}

	std::filesystem::path m_dir;
};

auto makeStep(const int iMs) -> core::Timestep {
	core::Timestep ts;
	ts.forceUpdate(std::chrono::milliseconds(iMs));
	return ts;
}

auto getInt(const Scene& iScene, const std::string& iKey) -> int64_t {
	const auto value = iScene.getGameState().get(iKey, int64_t{-1});
	if (const auto* asInt = std::get_if<int64_t>(&value); asInt != nullptr)
		return *asInt;
	if (const auto* asFloat = std::get_if<float>(&value); asFloat != nullptr)
		return static_cast<int64_t>(*asFloat);
	return -1;
}

auto addBody(Scene& ioScene, const std::string& iName, const math::vec3f& iPosition, const std::string& iScript)
		-> Entity {
	auto entity = ioScene.createEntity(iName);
	entity.getComponent<component::Transform>().transform.translation() = iPosition;
	auto& [body] = entity.addComponent<component::PhysicBody>();
	body.type = SceneBody::BodyType::Dynamic;
	body.dimension = SceneBody::Dimension::Space;
	if (!iScript.empty())
		entity.addComponent<component::LuaScript>().scriptPath = iScript;
	return entity;
}

}// namespace

TEST_F(SceneLuaBodiesTest, CentreOfMassAndForcePointsInWorldCoordinates) {
	const auto path = writeScript("frames.lua", R"(
function on_tick(dt)
    local me = entity.get_name(entity_id)
    local sx = physics.get_center_of_mass(entity_id)
    local wx, wy, wz = physics.get_world_center_of_mass(entity_id)
    gamestate.set("scene_x_" .. me, math.floor(sx + 0.5))
    gamestate.set("world_x_" .. me, math.floor(wx + 0.5))
    local lift = me == "Offset" and 1 or 0
    physics.add_force_at_world(entity_id, 10, 0, 0, wx, wy + lift, wz)
end
)");
	Scene scn;
	scn.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	scn.shiftWorldOrigin({1000.0, 0.0, 0.0});
	const auto centre = addBody(scn, "Centre", {2.f, 0.f, 0.f}, path);
	const auto offset = addBody(scn, "Offset", {6.f, 0.f, 0.f}, path);
	scn.onStartRuntime();
	for (int i = 0; i < 10; ++i) scn.onUpdateRuntime(makeStep(17), false);
	EXPECT_EQ(getInt(scn, "scene_x_Centre"), 2);
	EXPECT_EQ(getInt(scn, "world_x_Centre"), 1002);
	EXPECT_NEAR(physics::PhysicCommand::getWorldCenterOfMass(centre).x() -
						static_cast<double>(physics::PhysicCommand::getCenterOfMass(centre).x()),
				1000.0, 1e-3);
	// Pushed at its centre of mass the body slides without turning; pushed above it, it turns about Z.
	EXPECT_GT(physics::PhysicCommand::getVelocity3D(centre).x(), 0.5f);
	EXPECT_NEAR(physics::PhysicCommand::getAngularVelocity3D(centre).norm(), 0.f, 1e-3f);
	EXPECT_LT(physics::PhysicCommand::getAngularVelocity3D(offset).z(), -0.1f);
	EXPECT_LT(std::abs(physics::PhysicCommand::getAngularVelocity3D(offset).z()), 50.f);
	scn.onEndRuntime();
}
