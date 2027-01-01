/**
 * @file SceneLuaBodies_test.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "LuaSceneKit.h"
#include "testHelper.h"

#include <core/Log.h>
#include <core/Timestep.h>
#include <physics/PhysicCommand.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/component/components.h>
#include <script/EntityHandle.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <variant>
#include <vector>

using namespace owl;
using owl::test::lua::makeStep;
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
		return owl::test::lua::writeScript(m_dir, iName, iCode);
	}

	std::filesystem::path m_dir;
};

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

namespace {
// A hull with three parts around it, one of them turned a quarter about Y.
auto makeAssembly(Scene& ioScene, const std::string& iScript) -> std::array<Entity, 4> {
	const auto hull = addBody(ioScene, "Hull", {0.f, 0.f, 0.f}, iScript);
	std::array<Entity, 4> all{hull, {}, {}, {}};
	const std::array<math::vec3f, 3> places{math::vec3f{0.f, 3.f, 0.f}, {2.f, 0.f, 1.f}, {-1.f, 0.f, -2.f}};
	for (size_t index = 0; index < places.size(); ++index) {
		auto part = addBody(ioScene, "Part", places[index], "");
		part.getComponent<component::PhysicBody>().body.part = true;
		ioScene.setParent(part, hull);
		all[index + 1] = part;
	}
	all[2].getComponent<component::Transform>().transform.rotation() = {0.f, 1.5707964f, 0.f};
	return all;
}
}// namespace

TEST_F(SceneLuaBodiesTest, ReadPartsMatchesThePerPartCalls) {
	const auto path = writeScript("read.lua", R"(
local state = nil
function on_tick(dt)
    if entity.get_name(entity_id) ~= "Hull" then
        return
    end
    physics.set_velocity(entity_id, 2, 0, 0)
    physics.set_angular_velocity(entity_id, 0, 0, 1)
    local parts = physics.get_parts(entity_id)
    state = physics.read_parts(entity_id, state)
    local again = physics.read_parts(entity_id, state)
    local gap = 0
    for i = 1, state.count do
        local x, y, z = transform.get_world_position(parts[i])
        local vx, vy, vz = physics.get_velocity(parts[i])
        gap = math.max(gap, math.abs(x - state.x[i]), math.abs(y - state.y[i]), math.abs(z - state.z[i]))
        gap = math.max(gap, math.abs(vx - state.vx[i]), math.abs(vy - state.vy[i]), math.abs(vz - state.vz[i]))
        if parts[i] ~= state.part[i] then
            gap = gap + 100
        end
    end
    gamestate.set("count", state.count)
    gamestate.set("parts", #parts)
    gamestate.set("same_table", again == state and 1 or 0)
    gamestate.set("gap_mm", math.floor(gap * 1000 + 0.5))
    gamestate.set("density_nil", state.density == nil and 1 or 0)
    gamestate.set("root_vx", math.floor(state.root_vx * 1000 + 0.5))
    gamestate.set("root_vy", math.floor(state.root_vy * 1000 + 0.5))
end
)");
	Scene scn;
	scn.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	const auto all = makeAssembly(scn, path);
	scn.onStartRuntime();
	for (int i = 0; i < 3; ++i) scn.onUpdateRuntime(makeStep(17), false);
	EXPECT_EQ(getInt(scn, "count"), 4);
	EXPECT_EQ(getInt(scn, "parts"), 4);
	EXPECT_EQ(getInt(scn, "same_table"), 1);
	EXPECT_EQ(getInt(scn, "gap_mm"), 0);
	EXPECT_EQ(getInt(scn, "density_nil"), 1);
	// The C++ read gives the root first, every part once, and the world orientation of each.
	const auto parts = physics::PhysicCommand::getAssemblyParts(all[3]);
	ASSERT_EQ(parts.size(), 4u);
	EXPECT_EQ(parts.front(), all[0]);
	std::vector<physics::PhysicCommand::PartState> states;
	physics::PhysicCommand::readAssembly(all[1], false, states);
	ASSERT_EQ(states.size(), 4u);
	for (const auto& state: states) {
		const math::quat expected{scn.getWorldTransform(state.part).rotation()};
		EXPECT_NEAR(std::abs(state.orientation.dot(expected)), 1.f, 1e-4f);
		if (state.part != all[0]) {
			EXPECT_NEAR((state.velocity - physics::PhysicCommand::getVelocity3D(state.part)).norm(), 0.f, 1e-4f);
			EXPECT_NEAR((state.velocity - state.placeVelocity).norm(), 0.f, 1e-6f);
		}
	}
	// The root has both velocities: at the centre of mass, and at its own place, v + w x (p - c).
	const auto centre = physics::PhysicCommand::getCenterOfMass(all[0]);
	const auto place = scn.getWorldTransform(all[0]).translation();
	const auto linear = physics::PhysicCommand::getVelocity3D(all[0]);
	const auto expected = linear + (physics::PhysicCommand::getAngularVelocity3D(all[0]) ^ (place - centre));
	EXPECT_NEAR((states.front().velocity - linear).norm(), 0.f, 1e-5f);
	EXPECT_NEAR((states.front().placeVelocity - expected).norm(), 0.f, 1e-3f);
	EXPECT_GT((states.front().placeVelocity - linear).norm(), 0.1f);
	EXPECT_NEAR(static_cast<double>(getInt(scn, "root_vx")), static_cast<double>(expected.x()) * 1000.0, 50.0);
	EXPECT_NEAR(static_cast<double>(getInt(scn, "root_vy")), static_cast<double>(expected.y()) * 1000.0, 50.0);
	scn.onEndRuntime();
}

TEST_F(SceneLuaBodiesTest, TheAreasAndTheHeatOfThePartsAreReadAtOnce) {
	const auto path = writeScript("heat.lua", R"(
local areas = nil
local heat = nil
local started = false
function on_tick(dt)
    if entity.get_name(entity_id) ~= "Hull" then
        return
    end
    local parts = physics.get_parts(entity_id)
    areas = physics.read_exposed_areas(entity_id, 0, -1, 0, areas)
    gamestate.set("count", areas.count)
    gamestate.set("same_table", physics.read_exposed_areas(entity_id, 0, -1, 0, areas) == areas and 1 or 0)
    gamestate.set("hull_silhouette_pct", math.floor(areas.silhouette[1] * 100 + 0.5))
    gamestate.set("hull_area_pct", math.floor(areas.area[1] * 100 + 0.5))
    if not started then
        started = true
        physics.set_temperatures(entity_id, {500, 400, 300, 200})
        physics.set_heat_powers(entity_id, {0, 1000})
    end
    heat = physics.read_temperatures(entity_id, heat)
    gamestate.set("heat_count", heat.count)
    gamestate.set("hull_kelvin", math.floor(heat.temperature[1] + 0.5))
    gamestate.set("bare_kelvin", heat.temperature[3])
    gamestate.set("power", heat.power[2])
end
)");
	Scene scn;
	scn.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	auto all = makeAssembly(scn, path);
	scn.onStartRuntime();
	const auto parts = physics::PhysicCommand::getAssemblyParts(all[0]);
	ASSERT_EQ(parts.size(), 4u);
	for (const size_t index: {size_t{0}, size_t{1}}) {
		auto part = parts[index];
		part.addComponent<component::ThermalPart>();
	}
	for (int i = 0; i < 3; ++i) scn.onUpdateRuntime(makeStep(17), false);
	EXPECT_EQ(getInt(scn, "count"), 4);
	EXPECT_EQ(getInt(scn, "same_table"), 1);
	EXPECT_GT(getInt(scn, "hull_silhouette_pct"), 90);
	EXPECT_LT(getInt(scn, "hull_area_pct"), getInt(scn, "hull_silhouette_pct"));
	EXPECT_EQ(getInt(scn, "heat_count"), 4);
	EXPECT_GT(getInt(scn, "hull_kelvin"), 480);
	EXPECT_LT(getInt(scn, "hull_kelvin"), 501);
	EXPECT_EQ(getInt(scn, "bare_kelvin"), 0);
	EXPECT_EQ(getInt(scn, "power"), 1000);
	scn.onEndRuntime();
}

TEST_F(SceneLuaBodiesTest, SetPartLooksWritesEveryPartAtOnce) {
	const auto path = writeScript("looks.lua", R"(
local calls = 0
function on_tick(dt)
    if entity.get_name(entity_id) ~= "Hull" then
        return
    end
    calls = calls + 1
    if calls == 1 then
        physics.set_part_looks(entity_id, {0.5, 0, 2}, nil, {0, 0, 0.25})
    elseif calls == 2 then
        physics.set_part_looks(entity_id, nil, {0, 0, 1})
    end
end
)");
	Scene scn;
	scn.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	const auto all = makeAssembly(scn, path);
	scn.onStartRuntime();
	const auto parts = physics::PhysicCommand::getAssemblyParts(all[0]);
	ASSERT_EQ(parts.size(), 4u);
	for (int i = 0; i < 4; ++i) scn.onUpdateRuntime(makeStep(17), false);
	ASSERT_TRUE(parts[0].hasComponent<component::PartLook>());
	EXPECT_FLOAT_EQ(parts[0].getComponent<component::PartLook>().glow, 0.5f);
	EXPECT_FALSE(parts[1].hasComponent<component::PartLook>()) << "nothing but zeros";
	EXPECT_FALSE(parts[3].hasComponent<component::PartLook>()) << "past the end of the lists";
	ASSERT_TRUE(parts[2].hasComponent<component::PartLook>());
	const auto& look = parts[2].getComponent<component::PartLook>();
	EXPECT_FLOAT_EQ(look.glow, 1.f);
	EXPECT_FLOAT_EQ(look.soot, 1.f);
	EXPECT_FLOAT_EQ(look.frost, 0.25f);
	scn.onEndRuntime();
}

TEST_F(SceneLuaBodiesTest, ReadPartLoadsGivesWhatHoldsEachPart) {
	const auto path = writeScript("loads.lua", R"(
local loads = nil
function on_tick(dt)
    if entity.get_name(entity_id) ~= "Hull" then
        return
    end
    local before = loads
    loads = physics.read_part_loads(entity_id, loads)
    gamestate.set("count", loads.count)
    gamestate.set("measured", loads.measured and 1 or 0)
    gamestate.set("same_table", before == nil and 0 or before == loads and 1 or 0)
    gamestate.set("root_parent", loads.parent[1])
    gamestate.set("part_parent", loads.parent[2])
    gamestate.set("pull", math.floor(loads.fx[2] * 10 + 0.5))
    gamestate.set("size", math.floor(loads.force[2] * 10 + 0.5))
    physics.add_force(entity_id, 4, 0, 0)
end
)");
	Scene scn;
	scn.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	makeAssembly(scn, path);
	scn.onStartRuntime();
	for (int i = 0; i < 4; ++i) scn.onUpdateRuntime(makeStep(17), false);
	EXPECT_EQ(getInt(scn, "count"), 4);
	EXPECT_EQ(getInt(scn, "measured"), 1);
	EXPECT_EQ(getInt(scn, "same_table"), 1);
	EXPECT_EQ(getInt(scn, "root_parent"), 0);
	EXPECT_EQ(getInt(scn, "part_parent"), 1);
	EXPECT_GT(getInt(scn, "size"), 0);
	EXPECT_EQ(getInt(scn, "pull"), 10);
	scn.onEndRuntime();
}

TEST_F(SceneLuaBodiesTest, ReadPartsSamplesTheAir) {
	const auto path = writeScript("air.lua", R"(
function on_tick(dt)
    if entity.get_name(entity_id) ~= "Hull" then
        return
    end
    local state = physics.read_parts(entity_id, nil, true)
    local density = physics.get_atmosphere(state.x[2], state.y[2], state.z[2])
    gamestate.set("density_gap", math.floor(math.abs(density - state.density[2]) * 1e6 + 0.5))
    gamestate.set("density_milli", math.floor(state.density[2] * 1000 + 0.5))
    gamestate.set("wind", #state.wind_x)
end
)");
	Scene scn;
	scn.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	auto planet = scn.createEntity("planet");
	planet.addComponent<component::WorldPosition>().position = {0.0, -100'000.0, 0.0};
	auto& source = planet.addComponent<component::GravitySource>();
	source.strength = 0.f;
	source.radius = 100'000.f;
	auto& air = planet.addComponent<component::Atmosphere>();
	air.surfaceDensity = 1.2f;
	air.scaleHeight = 1000.f;
	air.height = 50'000.f;
	makeAssembly(scn, path);
	scn.onStartRuntime();
	scn.onUpdateRuntime(makeStep(17), false);
	EXPECT_EQ(getInt(scn, "density_gap"), 0);
	EXPECT_GT(getInt(scn, "density_milli"), 0);
	EXPECT_EQ(getInt(scn, "wind"), 4);
	scn.onEndRuntime();
}

TEST_F(SceneLuaBodiesTest, PartForcesInOneCallMoveTheAssemblyAsPerPartForces) {
	const auto perPart = writeScript("per_part.lua", R"(
function on_tick(dt)
    if entity.get_name(entity_id) ~= "Hull" then
        return
    end
    -- Each part pushed by a force of its place: the order of the parts does not matter.
    local parts = physics.get_parts(entity_id)
    for i = 2, #parts do
        local x, y, z = transform.get_world_position(parts[i])
        physics.add_force(parts[i], 0, 10 * (x + 3), 5 + z)
    end
    physics.add_torque_3d(entity_id, 0, 3, 0)
end
)");
	const auto batch = writeScript("batch.lua", R"(
function on_tick(dt)
    if entity.get_name(entity_id) ~= "Hull" then
        return
    end
    local fx, fy, fz, tx, ty, tz = {}, {}, {}, {}, {}, {}
    local state = physics.read_parts(entity_id)
    for i = 1, state.count do
        fx[i], fy[i], fz[i] = 0, i > 1 and 10 * (state.x[i] + 3) or 0, i > 1 and 5 + state.z[i] or 0
        tx[i], ty[i], tz[i] = 0, i == 1 and 3 or 0, 0
    end
    physics.add_part_forces(entity_id, fx, fy, fz, tx, ty, tz)
end
)");
	Scene first;
	Scene second;
	first.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	second.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	const auto one = makeAssembly(first, perPart);
	const auto two = makeAssembly(second, batch);
	first.onStartRuntime();
	second.onStartRuntime();
	for (int i = 0; i < 20; ++i) {
		first.onUpdateRuntime(makeStep(17), false);
		second.onUpdateRuntime(makeStep(17), false);
	}
	const auto velocity = physics::PhysicCommand::getVelocity3D(one[0]);
	const auto spin = physics::PhysicCommand::getAngularVelocity3D(one[0]);
	EXPECT_GT(velocity.norm(), 0.1f);
	EXPECT_GT(spin.norm(), 0.01f);
	EXPECT_NEAR((physics::PhysicCommand::getVelocity3D(two[0]) - velocity).norm(), 0.f, 1e-3f * velocity.norm());
	EXPECT_NEAR((physics::PhysicCommand::getAngularVelocity3D(two[0]) - spin).norm(), 0.f, 1e-3f * spin.norm());
	first.onEndRuntime();
	second.onEndRuntime();
}

TEST_F(SceneLuaBodiesTest, ReadWorldMatchesThePerEntityCallsAndShrinks) {
	const auto path = writeScript("world.lua", R"(
local out = nil
function on_tick(dt)
    local a = gamestate.get("a")
    out = transform.read_world({a, 424242}, out, true)
    local x, y, z = transform.get_world_position(a)
    gamestate.set("gap", math.floor((math.abs(x - out.x[1]) + math.abs(y - out.y[1]) + math.abs(z - out.z[1])) * 1000 + 0.5))
    gamestate.set("count", out.count)
    gamestate.set("qw", math.floor(out.qw[1] * 1000 + 0.5))
    gamestate.set("unknown_x", out.x[2])
    gamestate.set("unknown_qw", math.floor(out.qw[2] * 1000 + 0.5))
    out = transform.read_world({a}, out)
    gamestate.set("short", out.count)
    gamestate.set("cleared", out.x[2] == nil and 1 or 0)
    gamestate.set("cleared_qw", out.qw == nil and 1 or 0)
end
)");
	Scene scn;
	auto entity = scn.createEntity("A");
	entity.getComponent<component::Transform>().transform.translation() = math::vec3f{1.f, 2.f, 3.f};
	entity.addComponent<component::LuaScript>().scriptPath = path;
	scn.onStartRuntime();
	scn.getGameState().set("a", static_cast<int64_t>(script::getEntityHandle(scn, entity)));
	scn.onUpdateRuntime(makeStep(17), false);
	EXPECT_EQ(getInt(scn, "gap"), 0);
	EXPECT_EQ(getInt(scn, "count"), 2);
	EXPECT_EQ(getInt(scn, "qw"), 1000);
	EXPECT_EQ(getInt(scn, "unknown_x"), 0);
	EXPECT_EQ(getInt(scn, "unknown_qw"), 1000);
	EXPECT_EQ(getInt(scn, "short"), 1);
	EXPECT_EQ(getInt(scn, "cleared"), 1);
	EXPECT_EQ(getInt(scn, "cleared_qw"), 1);
	scn.onEndRuntime();
}

TEST_F(SceneLuaBodiesTest, ReadLinesOfSightIsBlockedByTheSphereOfAGravitySource) {
	const auto path = writeScript("sight.lua", R"(
local out = nil
function on_tick(dt)
    local sphere = gamestate.get("sphere")
    out = physics.read_lines_of_sight({-200, -150, 100, -300}, {0, 0, 0, 0}, {0, 0, 0, 0},
                                      {200, -120, 300, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {sphere}, out)
    gamestate.set("count", out.count)
    gamestate.set("clear1", out.clear[1])
    gamestate.set("blocker1", out.blocker[1] == sphere and 1 or 0)
    gamestate.set("clear2", out.clear[2])
    gamestate.set("blocker2", out.blocker[2])
    gamestate.set("clear3", out.clear[3])
    gamestate.set("clear4", out.clear[4])
    gamestate.set("blocker4", out.blocker[4] == sphere and 1 or 0)
end
)");
	Scene scn;
	scn.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	auto sphere = scn.createEntity("sphere");
	auto& source = sphere.addComponent<component::GravitySource>();
	source.type = component::GravitySource::Type::Spherical;
	source.radius = 100.f;
	scn.createEntity("probe").addComponent<component::LuaScript>().scriptPath = path;
	scn.onStartRuntime();
	scn.getGameState().set("sphere", static_cast<int64_t>(script::getEntityHandle(scn, sphere)));
	scn.onUpdateRuntime(makeStep(17), false);
	EXPECT_EQ(getInt(scn, "count"), 4);
	EXPECT_EQ(getInt(scn, "clear1"), 0);
	EXPECT_EQ(getInt(scn, "blocker1"), 1);
	EXPECT_EQ(getInt(scn, "clear2"), 1);
	EXPECT_EQ(getInt(scn, "blocker2"), 0);
	EXPECT_EQ(getInt(scn, "clear3"), 1);
	EXPECT_EQ(getInt(scn, "clear4"), 0);
	EXPECT_EQ(getInt(scn, "blocker4"), 1);
	scn.onEndRuntime();
}

TEST_F(SceneLuaBodiesTest, ReadPlanetGroundMatchesThePerPointCall) {
	const auto path = writeScript("ground.lua", R"(
local batch = nil
function on_tick(dt)
    local planet = gamestate.get("planet")
    batch = scene.read_planet_ground(planet, {2000, 0}, {0, 1200}, {0, 0}, batch, true)
    local px, py, pz, nx, ny, nz, h = scene.get_planet_ground(planet, 2000, 0, 0)
    gamestate.set("count", batch.count)
    gamestate.set("gap", math.floor((math.abs(px - batch.px[1]) + math.abs(py - batch.py[1]) + math.abs(pz - batch.pz[1])
        + math.abs(nx - batch.nx[1]) + math.abs(ny - batch.ny[1]) + math.abs(nz - batch.nz[1])
        + math.abs(h - batch.height[1])) * 1e6 + 0.5))
    batch = scene.read_planet_ground(planet, {2000}, {0}, {0}, batch, false)
    gamestate.set("short", batch.count)
    gamestate.set("cleared", batch.nx == nil and 1 or 0)
end
)");
	Scene scn;
	auto planet = scn.createEntity("planet");
	planet.addComponent<component::Planet>().settings.radius = 1000.0;
	planet.addComponent<component::LuaScript>().scriptPath = path;
	scn.onStartRuntime();
	scn.getGameState().set("planet", static_cast<int64_t>(script::getEntityHandle(scn, planet)));
	scn.onUpdateRuntime(makeStep(17), false);
	EXPECT_EQ(getInt(scn, "count"), 2);
	EXPECT_EQ(getInt(scn, "gap"), 0);
	EXPECT_EQ(getInt(scn, "short"), 1);
	EXPECT_EQ(getInt(scn, "cleared"), 1);
	scn.onEndRuntime();
}
