/**
 * @file AnchoredBody_test.cpp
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
#include <scene/SceneSerializer.h>
#include <scene/component/components.h>

#include <chrono>
#include <cstdint>
#include <cmath>
#include <numbers>
#include <vector>

using namespace owl;
using namespace owl::physics;
using namespace owl::scene;

namespace {

auto makeFrame() -> core::Timestep {
	core::Timestep ts;
	ts.forceUpdate(std::chrono::microseconds(16'667));
	return ts;
}

}// namespace

TEST(AnchoredBody, AKinematicPadRidesOnATurningEntityAndCarriesWhatRestsOnIt) {
	core::Log::init(core::Log::Level::Off);
	Scene scene;
	scene.getPhysicsSettings().gravity = {0.f, -9.81f, 0.f};
	scene.getPhysicsSettings().interpolate = false;
	auto hub = scene.createEntity("hub");
	auto& spin = hub.addComponent<component::Spin>();
	spin.period = 20.0;
	auto pad = scene.createEntity("pad");
	pad.getComponent<component::Transform>().transform.translation() = {10.f, 0.f, 0.f};
	pad.getComponent<component::Transform>().transform.scale() = {4.f, 0.5f, 4.f};
	auto& [padBody] = pad.addComponent<component::PhysicBody>();
	padBody.type = SceneBody::BodyType::Kinematic;
	padBody.dimension = SceneBody::Dimension::Space;
	padBody.friction = 1.f;
	padBody.anchor = hub.getUUID();
	auto crate = scene.createEntity("crate");
	crate.getComponent<component::Transform>().transform.translation() = {10.f, 0.75f, 0.f};
	auto& [crateBody] = crate.addComponent<component::PhysicBody>();
	crateBody.type = SceneBody::BodyType::Dynamic;
	crateBody.dimension = SceneBody::Dimension::Space;
	crateBody.friction = 1.f;
	scene.onStartRuntime();
	for (int frame = 0; frame < 150; ++frame) scene.onUpdateRuntime(makeFrame(), false);
	const double turned = hub.getComponent<component::Spin>().m_angle * std::numbers::pi / 180.0;
	const auto padPlace = pad.getComponent<component::Transform>().transform.translation();
	EXPECT_NEAR(padPlace.x(), 10.0 * std::cos(turned), 0.05);
	EXPECT_NEAR(padPlace.z(), -10.0 * std::sin(turned), 0.05);
	const auto cratePlace = crate.getComponent<component::Transform>().transform.translation();
	EXPECT_NEAR(std::hypot(cratePlace.x() - padPlace.x(), cratePlace.z() - padPlace.z()), 0.f, 1.5f)
			<< "the crate stays on the pad";
	EXPECT_GT(PhysicCommand::getVelocity3D(crate).norm(), 2.f);
	scene.onEndRuntime();
	core::Log::invalidate();
}

TEST(AnchoredBody, TheAnchorRoundTrips) {
	const auto scene = mkShared<Scene>();
	auto hub = scene->createEntity("hub");
	auto pad = scene->createEntity("pad");
	pad.addComponent<component::PhysicBody>().body.anchor = hub.getUUID();
	const auto text = SceneSerializer(scene).serializeToString();
	const auto loaded = mkShared<Scene>();
	ASSERT_TRUE(
			SceneSerializer(loaded).deserializeFromBuffer(std::vector<uint8_t>(text.begin(), text.end())).has_value());
	const auto copy = loaded->findEntityByUUID(pad.getUUID());
	ASSERT_TRUE(copy);
	EXPECT_EQ(copy.getComponent<component::PhysicBody>().body.anchor, hub.getUUID());
}
