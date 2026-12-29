/**
 * @file DrawnRailsTime_test.cpp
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

#include "scene/render/SceneRenderer.h"

#include <chrono>

using namespace owl;
using namespace owl::scene;

TEST(DrawnRailsTime, TheRailsClockIsDrawnBetweenTicks) {
	core::Log::init(core::Log::Level::Off);
	Scene scene;
	EXPECT_DOUBLE_EQ(render::getDrawnRailsTime(scene), scene.getRailsTime());
	scene.getPhysicsSettings().interpolate = true;
	auto ball = scene.createEntity("ball");
	auto& [body] = ball.addComponent<component::PhysicBody>();
	body.type = SceneBody::BodyType::Dynamic;
	body.dimension = SceneBody::Dimension::Space;
	body.shape = SceneBody::Shape::Sphere;
	scene.onStartRuntime();
	core::Timestep step;
	step.forceUpdate(std::chrono::microseconds(10'000));
	for (int frame = 0; frame < 25; ++frame) scene.onUpdateRuntime(step, false);
	const auto alpha = static_cast<double>(physics::PhysicCommand::getInterpolationAlpha(scene));
	ASSERT_LT(alpha, 1.0);
	const double tick = scene.getSimulationClock().getStepSeconds() * scene.getRailsFactor();
	ASSERT_GT(scene.getRailsTime(), 0.0);
	EXPECT_NEAR(render::getDrawnRailsTime(scene), scene.getRailsTime() - tick * (1.0 - alpha), 1e-9);
	EXPECT_LE(render::getDrawnRailsTime(scene), scene.getRailsTime());
	scene.onEndRuntime();
	core::Log::invalidate();
}
