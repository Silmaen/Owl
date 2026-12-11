/**
 * @file TriggerSensor_test.cpp
 * @author Silmaen
 * @date 09/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <physics/PhysicCommand.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/component/components.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <variant>

using namespace owl;
using namespace owl::scene;

namespace {

auto makeStep() -> core::Timestep {
	core::Timestep ts;
	ts.forceUpdate(std::chrono::milliseconds(16));
	return ts;
}

auto count(const Scene& iScene, const std::string& iKey) -> int64_t {
	const auto value = iScene.getGameState().get(iKey, int64_t{0});
	if (const auto* asInt = std::get_if<int64_t>(&value); asInt != nullptr)
		return *asInt;
	if (const auto* asFloat = std::get_if<float>(&value); asFloat != nullptr)
		return static_cast<int64_t>(*asFloat);
	return -1;
}

constexpr auto g_Counter = R"(
function on_trigger_enter(other_id)
    gamestate.set("enter", gamestate.get("enter", 0) + 1)
end
function on_trigger_exit(other_id)
    gamestate.set("exit", gamestate.get("exit", 0) + 1)
end
)";

}// namespace

TEST(TriggerSensor, AFallingBodyEntersAndLeavesTheSensorOnce) {
	core::Log::init(core::Log::Level::Off);
	OWL_REQUIRE_MODULE(PHYSICS);
	OWL_REQUIRE_MODULE(SCRIPT);
	const auto script = std::filesystem::temp_directory_path() / "owl_trigger_sensor.lua";
	std::ofstream{script} << g_Counter;
	Scene scn;
	auto player = scn.createEntity("Hero");
	player.addComponent<component::Player>().primary = true;
	player.getComponent<component::Transform>().transform.translation() = {0.f, 4.f, 0.f};
	player.addComponent<component::PhysicBody>().body.type = SceneBody::BodyType::Dynamic;
	auto zone = scn.createEntity("Zone");
	zone.getComponent<component::Transform>().transform.scale() = {4.f, 1.f, 1.f};
	zone.addComponent<component::Trigger>().trigger.type = SceneTrigger::TriggerType::LuaCallback;
	zone.addComponent<component::LuaScript>().scriptPath = script.generic_string();
	scn.onStartRuntime();
	ASSERT_TRUE(physics::PhysicCommand::isInitialized(scn));
	EXPECT_TRUE(physics::PhysicCommand::hasTriggerSensor(scn, zone));
	EXPECT_FALSE(physics::PhysicCommand::hasTriggerSensor(scn, player));
	bool touched = false;
	for (int frame = 0; frame < 180; ++frame) {
		scn.onUpdateRuntime(makeStep(), false);
		touched = touched || physics::PhysicCommand::isTouching(scn, zone, player);
	}
	EXPECT_TRUE(touched);
	EXPECT_FALSE(physics::PhysicCommand::isTouching(scn, zone, player));
	// The trigger reports the pair once each way; the sensor's own contact adds no event.
	EXPECT_EQ(count(scn, "enter"), 1);
	EXPECT_EQ(count(scn, "exit"), 1);
	scn.onEndRuntime();
	std::filesystem::remove(script);
	core::Log::invalidate();
}

TEST(TriggerSensor, APlayerWithoutBodyKeepsTheBoxTest) {
	core::Log::init(core::Log::Level::Off);
	OWL_REQUIRE_MODULE(PHYSICS);
	Scene scn;
	auto player = scn.createEntity("Hero");
	player.addComponent<component::Player>().primary = true;
	auto wall = scn.createEntity("Wall");
	wall.addComponent<component::PhysicBody>().body.type = SceneBody::BodyType::Static;
	auto zone = scn.createEntity("Zone");
	zone.addComponent<component::Trigger>().trigger.type = SceneTrigger::TriggerType::LuaCallback;
	scn.onStartRuntime();
	EXPECT_FALSE(physics::PhysicCommand::hasTriggerSensor(scn, zone));
	scn.onUpdateRuntime(makeStep(), false);
	EXPECT_TRUE(zone.getComponent<component::Trigger>().trigger.wasOverlapping());
	scn.onEndRuntime();
	core::Log::invalidate();
}
