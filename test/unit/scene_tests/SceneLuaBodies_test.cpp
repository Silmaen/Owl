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

auto getString(const Scene& iScene, const std::string& iKey) -> std::string {
	const auto value = iScene.getGameState().get(iKey, std::string{});
	if (const auto* asString = std::get_if<std::string>(&value); asString != nullptr)
		return *asString;
	return {};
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

TEST_F(SceneLuaBodiesTest, PartReadsTheVelocityOfItsAssemblyAtItsPlace) {
	const auto path = writeScript("part.lua", R"(
function on_tick(dt)
    if entity.get_name(entity_id) ~= "Hull" then
        return
    end
    physics.set_velocity(entity_id, 2, 0, 0)
    physics.set_angular_velocity(entity_id, 0, 0, 1)
    local wing = scene.find_entity("Wing")
    local vx, vy, vz = physics.get_velocity(wing)
    local wx, wy, wz = physics.get_angular_velocity(wing)
    gamestate.set("wing_vx", math.floor(vx * 100 + 0.5))
    gamestate.set("wing_vy", math.floor(vy * 100 + 0.5))
    gamestate.set("wing_wz", math.floor(wz * 100 + 0.5))
end
)");
	Scene scn;
	scn.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	const auto hull = addBody(scn, "Hull", {0.f, 0.f, 0.f}, path);
	auto wing = addBody(scn, "Wing", {0.f, 3.f, 0.f}, "");
	wing.getComponent<component::PhysicBody>().body.part = true;
	scn.setParent(wing, hull);
	scn.onStartRuntime();
	scn.onUpdateRuntime(makeStep(17), false);
	ASSERT_EQ(physics::PhysicCommand::getAssemblyRoot(wing), hull.getUUID());
	// The wing turns with the assembly about its centre of mass: its point moves along -X on top of the drift.
	const auto centre = physics::PhysicCommand::getCenterOfMass(hull);
	const auto place = scn.getWorldTransform(wing).translation();
	const auto velocity = physics::PhysicCommand::getVelocity3D(wing);
	EXPECT_NEAR(velocity.x(), 2.f - (place.y() - centre.y()), 0.05f);
	EXPECT_NEAR(velocity.y(), place.x() - centre.x(), 0.05f);
	EXPECT_NEAR(physics::PhysicCommand::getAngularVelocity3D(wing).z(), 1.f, 0.02f);
	EXPECT_NEAR(physics::PhysicCommand::getVelocity(wing).x(), velocity.x(), 1e-4f);
	EXPECT_NE(getInt(scn, "wing_vx"), 0);
	EXPECT_EQ(getInt(scn, "wing_wz"), 100);
	scn.onEndRuntime();
}

TEST_F(SceneLuaBodiesTest, BrokenJointReachesTheSceneScript) {
	const auto path = writeScript("joiner.lua", R"(
local joined = false

function on_tick(dt)
    if joined then
        return
    end
    joined = physics.add_joint(scene.find_entity("Weight"), scene.find_entity("Anchor"), "distance", 0, 0, 0, 5)
end

function on_joint_break(a, b)
    gamestate.set("breaks", gamestate.get("breaks", 0) + 1)
    gamestate.set("joint_of", entity.get_name(a))
    gamestate.set("joined_to", b ~= 0 and entity.get_name(b) or "world")
end
)");
	Scene scn;
	scn.getSceneScript().scriptPath = path;
	auto anchor = addBody(scn, "Anchor", {0.f, 5.f, 0.f}, "");
	anchor.getComponent<component::PhysicBody>().body.type = SceneBody::BodyType::Static;
	addBody(scn, "Weight", {0.f, 3.f, 0.f}, "");
	scn.onStartRuntime();
	for (int i = 0; i < 30; ++i) scn.onUpdateRuntime(makeStep(16), false);
	EXPECT_EQ(getInt(scn, "breaks"), 1);
	EXPECT_EQ(getString(scn, "joint_of"), "Weight");
	EXPECT_EQ(getString(scn, "joined_to"), "Anchor");
	scn.onEndRuntime();
}

TEST_F(SceneLuaBodiesTest, ScriptRemovesAJointAndTheBodiesPartWays) {
	const auto path = writeScript("undock.lua", R"(
local ticks = 0

function on_tick(dt)
    ticks = ticks + 1
    local weight = scene.find_entity("Weight")
    if ticks == 1 then
        physics.add_joint(weight, scene.find_entity("Anchor"), "sixdof", 0, 0, 0)
        gamestate.set("free_axis", physics.set_joint_axis(weight, "rx", "Free") and 1 or 0)
        gamestate.set("bad_mode", physics.set_joint_axis(weight, "x", "Loose") and 1 or 0)
    elseif ticks == 20 then
        local _, y = transform.get_world_position(weight)
        gamestate.set("held_y", y)
        gamestate.set("removed", physics.remove_joint(weight) and 1 or 0)
        gamestate.set("removed_again", physics.remove_joint(weight) and 1 or 0)
    end
end
)");
	Scene scn;
	scn.getSceneScript().scriptPath = path;
	auto anchor = addBody(scn, "Anchor", {0.f, 5.f, 0.f}, "");
	anchor.getComponent<component::PhysicBody>().body.type = SceneBody::BodyType::Static;
	auto weight = addBody(scn, "Weight", {0.f, 3.f, 0.f}, "");
	scn.onStartRuntime();
	for (int i = 0; i < 60; ++i) scn.onUpdateRuntime(makeStep(16), false);
	EXPECT_EQ(getInt(scn, "free_axis"), 1);
	EXPECT_EQ(getInt(scn, "bad_mode"), 0);
	EXPECT_EQ(getInt(scn, "removed"), 1);
	EXPECT_EQ(getInt(scn, "removed_again"), 0);
	EXPECT_FALSE(weight.hasComponent<component::PhysicJoint>());
	EXPECT_GT(getInt(scn, "held_y"), 2);
	EXPECT_LT(scn.getWorldTransform(weight).translation().y(), 2.f);
	scn.onEndRuntime();
}

TEST_F(SceneLuaBodiesTest, ScriptHidesAndShowsAnEntity) {
	const auto path = writeScript("hide.lua", R"(
function on_create()
    local rocket = scene.find_entity("Rocket")
    gamestate.set("before", entity.is_visible(rocket))
    gamestate.set("hidden", entity.set_visible(rocket, false))
    gamestate.set("after", entity.is_visible(rocket))
    gamestate.set("child", entity.is_visible(scene.find_entity("Nozzle")))
    gamestate.set("missing", entity.set_visible(0, false))
end
)");
	Scene scn;
	scn.getSceneScript().scriptPath = path;
	const auto rocket = scn.createEntity("Rocket");
	const auto nozzle = scn.createEntity("Nozzle");
	scn.setParent(nozzle, rocket);
	scn.onStartRuntime();
	const auto flag = [&scn](const std::string& iKey) -> bool {
		return std::get<bool>(scn.getGameState().get(iKey, false));
	};
	EXPECT_TRUE(flag("before"));
	EXPECT_TRUE(flag("hidden"));
	EXPECT_FALSE(std::get<bool>(scn.getGameState().get("after", true)));
	EXPECT_TRUE(flag("child"));
	EXPECT_FALSE(std::get<bool>(scn.getGameState().get("missing", true)));
	EXPECT_FALSE(scn.isEffectivelyVisible(rocket, false));
	EXPECT_FALSE(scn.isEffectivelyVisible(nozzle, false));
	EXPECT_TRUE(scn.isEffectivelyVisible(rocket, true));
	scn.onEndRuntime();
}

TEST_F(SceneLuaBodiesTest, DestroyKeepsTheChildrenWhereTheyStand) {
	const auto path = writeScript("explode.lua", R"(
function on_tick(dt)
    if gamestate.get("done", false) then
        return
    end
    gamestate.set("done", true)
    entity.destroy(scene.find_entity("Rocket"), {keep_children = true})
end
)");
	Scene scn;
	scn.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	scn.getSceneScript().scriptPath = path;
	auto pad = scn.createEntity("Pad");
	pad.getComponent<component::Transform>().transform.translation() = {10.f, 0.f, 0.f};
	auto rocket = addBody(scn, "Rocket", {12.f, 0.f, 0.f}, "");
	scn.setParent(rocket, pad);
	auto camera = scn.createEntity("Camera");
	camera.getComponent<component::Transform>().transform.translation() = {12.f, 4.f, 0.f};
	scn.setParent(camera, rocket);
	auto booster = addBody(scn, "Booster", {12.f, -2.f, 0.f}, "");
	booster.getComponent<component::PhysicBody>().body.part = true;
	scn.setParent(booster, rocket);
	const auto cameraId = camera.getUUID();
	const auto boosterId = booster.getUUID();
	const auto padId = pad.getUUID();
	const auto rocketId = rocket.getUUID();
	scn.onStartRuntime();
	ASSERT_EQ(physics::PhysicCommand::getAssemblyRoot(booster), rocket.getUUID());
	scn.onUpdateRuntime(makeStep(17), false);
	EXPECT_FALSE(scn.findEntityByUUID(rocketId));
	const auto keptCamera = scn.findEntityByUUID(cameraId);
	const auto keptBooster = scn.findEntityByUUID(boosterId);
	ASSERT_TRUE(keptCamera);
	ASSERT_TRUE(keptBooster);
	EXPECT_EQ(keptCamera.getComponent<component::Hierarchy>().parentId, padId);
	EXPECT_EQ(keptBooster.getComponent<component::Hierarchy>().parentId, padId);
	EXPECT_NEAR(scn.getWorldTransform(keptCamera).translation().x(), 12.f, 1e-3f);
	EXPECT_NEAR(scn.getWorldTransform(keptCamera).translation().y(), 4.f, 1e-3f);
	EXPECT_EQ(physics::PhysicCommand::getAssemblyRoot(keptBooster), core::UUID{0});
	EXPECT_NE(keptBooster.getComponent<component::PhysicBody>().body.bodyId, 0u);
	scn.onEndRuntime();
}
