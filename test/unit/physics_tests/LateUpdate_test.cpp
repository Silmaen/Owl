/**
 * @file LateUpdate_test.cpp
 * @author Silmaen
 * @date 29/12/2026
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
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <variant>

using namespace owl;
using namespace owl::scene;

namespace {

auto valueOf(Scene& ioScene, const std::string& iKey) -> float {
	const auto value = ioScene.getGameState().get(iKey);
	return value && std::holds_alternative<float>(*value) ? std::get<float>(*value) : -1.f;
}

}// namespace

TEST(LateUpdate, TheLateCallbackReadsTheDrawnPose) {
	core::Log::init(core::Log::Level::Off);
	const auto dir = std::filesystem::temp_directory_path() / "owl_late_update";
	std::filesystem::create_directories(dir);
	std::ofstream{dir / "probe.lua"} << R"(
function on_late_update(dt)
  local _, y = transform.get_world_position(entity_id)
  gamestate.set('late_y', y)
  gamestate.set('alpha', physics.get_interpolation_alpha())
end
)";
	Scene scene;
	scene.getPhysicsSettings().interpolate = true;
	auto ball = scene.createEntity("ball");
	ball.getComponent<component::Transform>().transform.translation() = {0.f, 100.f, 0.f};
	auto& [body] = ball.addComponent<component::PhysicBody>();
	body.type = SceneBody::BodyType::Dynamic;
	body.dimension = SceneBody::Dimension::Space;
	body.shape = SceneBody::Shape::Sphere;
	ball.addComponent<component::LuaScript>().scriptPath = (dir / "probe.lua").generic_string();
	scene.onStartRuntime();
	core::Timestep step;
	step.forceUpdate(std::chrono::microseconds(10'000));
	for (int frame = 0; frame < 25; ++frame) scene.onUpdateRuntime(step, false);
	const float alpha = valueOf(scene, "alpha");
	EXPECT_GE(alpha, 0.f);
	EXPECT_LT(alpha, 1.f);
	EXPECT_FLOAT_EQ(alpha, physics::PhysicCommand::getInterpolationAlpha(scene));
	const float drawn = ball.getComponent<component::Transform>().transform.translation().y();
	EXPECT_FLOAT_EQ(valueOf(scene, "late_y"), drawn);
	EXPECT_LT(drawn, 100.f);
	scene.onEndRuntime();
	std::error_code error;
	std::filesystem::remove_all(dir, error);
	core::Log::invalidate();
}
