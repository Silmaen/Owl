/**
 * @file AnchoredBody_test.cpp
 * @author Silmaen
 * @date 29/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <app/EngineContext.h>
#include <core/Log.h>
#include <physics/PhysicCommand.h>
#include <renderer/MeshCache.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/SceneSerializer.h>
#include <scene/component/components.h>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <tuple>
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

namespace {

auto cubeGeometry(const float iHalf) -> renderer::MeshGeometry {
	std::vector<float> positions;
	for (const float x: {-iHalf, iHalf})
		for (const float y: {-iHalf, iHalf})
			for (const float z: {-iHalf, iHalf}) positions.insert(positions.end(), {x, y, z});
	const std::vector<uint32_t> indices{0, 1, 3, 0, 3, 2, 4, 6, 7, 4, 7, 5, 0, 4, 5, 0, 5, 1,
										2, 3, 7, 2, 7, 6, 0, 2, 6, 0, 6, 4, 1, 5, 7, 1, 7, 3};
	return renderer::MeshGeometry::fromArrays(positions, {}, indices);
}

}// namespace

TEST(RuntimeMeshCollider, AHullFollowsItsRuntimeMeshWhenRebuilt) {
	core::Log::init(core::Log::Level::Off);
	app::EngineContext context;
	Scene scene;
	scene.setEngineContext(&context);
	scene.getPhysicsSettings().interpolate = false;
	std::ignore = context.getMeshCache().setRuntimeMesh("hull", cubeGeometry(0.5f));
	auto ground = scene.createEntity("ground");
	ground.getComponent<component::Transform>().transform.translation() = {0.f, -0.5f, 0.f};
	ground.getComponent<component::Transform>().transform.scale() = {40.f, 1.f, 40.f};
	auto& [groundBody] = ground.addComponent<component::PhysicBody>();
	groundBody.type = SceneBody::BodyType::Static;
	groundBody.dimension = SceneBody::Dimension::Space;
	auto box = scene.createEntity("box");
	box.getComponent<component::Transform>().transform.translation() = {0.f, 2.f, 0.f};
	box.addComponent<component::MeshRenderer>().meshPath = renderer::MeshCache::runtimePath("hull");
	auto& [boxBody] = box.addComponent<component::PhysicBody>();
	boxBody.type = SceneBody::BodyType::Dynamic;
	boxBody.dimension = SceneBody::Dimension::Space;
	boxBody.shape = SceneBody::Shape::ConvexHull;
	PhysicCommand::init(scene);
	core::Timestep step;
	step.forceUpdate(std::chrono::microseconds(16'667));
	for (int frame = 0; frame < 120; ++frame) PhysicCommand::frame(scene, step);
	EXPECT_NEAR(box.getComponent<component::Transform>().transform.translation().y(), 0.5f, 0.05f);
	std::ignore = context.getMeshCache().setRuntimeMesh("hull", cubeGeometry(1.5f));
	PhysicCommand::rebuildCollider(box);
	for (int frame = 0; frame < 120; ++frame) PhysicCommand::frame(scene, step);
	EXPECT_NEAR(box.getComponent<component::Transform>().transform.translation().y(), 1.5f, 0.05f);
	PhysicCommand::destroy(scene);
	core::Log::invalidate();
}
