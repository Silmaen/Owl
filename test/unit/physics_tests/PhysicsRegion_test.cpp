/**
 * @file PhysicsRegion_test.cpp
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

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

using namespace owl;
using namespace owl::physics;
using namespace owl::scene;

namespace {

constexpr double g_far = 2.0e6;// 2000 km

auto addBall(Scene& ioScene, const std::string& iName, const math::vec3d& iPosition) -> Entity {
	auto entity = ioScene.createEntity(iName);
	auto& [body] = entity.addComponent<component::PhysicBody>();
	body.type = SceneBody::BodyType::Dynamic;
	body.dimension = SceneBody::Dimension::Space;
	body.shape = SceneBody::Shape::Sphere;
	body.colliderSize = {0.5f, 0.5f, 0.5f};
	entity.addComponent<component::WorldPosition>().position = iPosition;
	return entity;
}

auto locationOf(const Scene& iScene, const Entity& iEntity) -> math::vec3d {
	return iScene.getEntityWorldPosition(iEntity);
}

class PhysicsRegionTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		OWL_REQUIRE_MODULE(PHYSICS);
		m_scene.getPhysicsSettings().interpolate = false;
		m_scene.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	}

	void TearDown() override {
		PhysicCommand::destroy(m_scene);
		core::Log::invalidate();
	}

	void run(const int iSteps) {
		for (int i = 0; i < iSteps; ++i) {
			PhysicCommand::step(m_scene);
			PhysicCommand::writeFrameTransforms(m_scene);
		}
	}

	Scene m_scene;
};

}// namespace

TEST_F(PhysicsRegionTest, ABodyFarFromTheOriginKeepsItsPrecisionInARegion) {
	m_scene.getPhysicsSettings().regionRadius = 10'000.0;
	const auto near = addBall(m_scene, "near", {0.0, 10.0, 0.0});
	const auto far = addBall(m_scene, "far", {g_far, 10.0, 0.0});
	m_scene.syncWorldPositions();
	PhysicCommand::init(m_scene);
	EXPECT_EQ(PhysicCommand::getRegion(near), 0u);
	EXPECT_NE(PhysicCommand::getRegion(far), 0u);
	EXPECT_EQ(PhysicCommand::getRegionCount(m_scene), 1u);
	// A millimetre per second: a float at 2000 km cannot hold a step of 0.25 mm per tick, a region can.
	PhysicCommand::setVelocity3D(near, {0.001f, 0.f, 0.f});
	PhysicCommand::setVelocity3D(far, {0.001f, 0.f, 0.f});
	run(60);
	const double seconds = 60.0 * m_scene.getSimulationClock().getStepSeconds();
	EXPECT_NEAR(locationOf(m_scene, near).x(), 0.001 * seconds, 1e-6);
	EXPECT_NEAR(locationOf(m_scene, far).x(), g_far + 0.001 * seconds, 1e-6);
	EXPECT_NEAR(locationOf(m_scene, far).y(), 10.0, 1e-6);
}

TEST_F(PhysicsRegionTest, WithoutARegionRadiusThereIsOneWorld) {
	const auto near = addBall(m_scene, "near", {0.0, 10.0, 0.0});
	const auto far = addBall(m_scene, "far", {g_far, 10.0, 0.0});
	m_scene.syncWorldPositions();
	PhysicCommand::init(m_scene);
	EXPECT_EQ(PhysicCommand::getRegion(near), 0u);
	EXPECT_EQ(PhysicCommand::getRegion(far), 0u);
	EXPECT_EQ(PhysicCommand::getRegionCount(m_scene), 0u);
}

TEST_F(PhysicsRegionTest, AnEntityChangesRegionWhenItLeavesTheRadius) {
	m_scene.getPhysicsSettings().regionRadius = 100.0;
	const auto ball = addBall(m_scene, "ball", {0.0, 10.0, 0.0});
	m_scene.syncWorldPositions();
	PhysicCommand::init(m_scene);
	ASSERT_EQ(PhysicCommand::getRegion(ball), 0u);
	PhysicCommand::setVelocity3D(ball, {50.f, 0.f, 0.f});
	run(180);
	const double seconds = 180.0 * m_scene.getSimulationClock().getStepSeconds();
	EXPECT_NE(PhysicCommand::getRegion(ball), 0u);
	EXPECT_EQ(PhysicCommand::getRegionCount(m_scene), 1u);
	// The velocity went along and the motion is continuous.
	EXPECT_NEAR(locationOf(m_scene, ball).x(), 50.0 * seconds, 1e-2);
	EXPECT_NEAR(PhysicCommand::getVelocity3D(ball).x(), 50.f, 1e-3f);
	// It comes back to the main world when the scene origin follows it.
	m_scene.shiftWorldOrigin(locationOf(m_scene, ball));
	run(2);
	EXPECT_EQ(PhysicCommand::getRegion(ball), 0u);
	EXPECT_EQ(PhysicCommand::getRegionCount(m_scene), 0u);
	EXPECT_NEAR(PhysicCommand::getVelocity3D(ball).x(), 50.f, 1e-3f);
}

TEST_F(PhysicsRegionTest, AuthoredRegionsGroupBodiesWhateverTheirDistance) {
	auto first = addBall(m_scene, "first", {g_far, 0.0, 0.0});
	auto second = addBall(m_scene, "second", {g_far + 5.0, 0.0, 0.0});
	auto third = addBall(m_scene, "third", {0.0, 0.0, 0.0});
	first.addComponent<component::PhysicsRegion>().region = 7;
	second.addComponent<component::PhysicsRegion>().region = 7;
	third.addComponent<component::PhysicsRegion>().region = 9;
	m_scene.syncWorldPositions();
	PhysicCommand::init(m_scene);
	EXPECT_EQ(PhysicCommand::getRegion(first), 7u);
	EXPECT_EQ(PhysicCommand::getRegion(second), 7u);
	EXPECT_EQ(PhysicCommand::getRegion(third), 9u);
	EXPECT_EQ(PhysicCommand::getRegionCount(m_scene), 2u);
	ASSERT_TRUE(PhysicCommand::getRegionOrigin(m_scene, 7).has_value());
	EXPECT_NEAR(PhysicCommand::getRegionOrigin(m_scene, 7)->x(), g_far, 6.0);
	// Moving the authored id moves the body at the next step.
	third.getComponent<component::PhysicsRegion>().region = 7;
	run(2);
	EXPECT_EQ(PhysicCommand::getRegion(third), 7u);
	EXPECT_NEAR(locationOf(m_scene, third).x(), 0.0, 1e-3);
}

TEST_F(PhysicsRegionTest, BodiesOfARegionCollideAndTheComponentRoundTrips) {
	auto floor = m_scene.createEntity("floor");
	auto& [floorBody] = floor.addComponent<component::PhysicBody>();
	floorBody.type = SceneBody::BodyType::Static;
	floorBody.dimension = SceneBody::Dimension::Space;
	floorBody.shape = SceneBody::Shape::Box;
	floorBody.colliderSize = {100.f, 1.f, 100.f};
	floor.addComponent<component::WorldPosition>().position = {g_far, -0.5, 0.0};
	floor.addComponent<component::PhysicsRegion>().region = 3;
	auto ball = addBall(m_scene, "ball", {g_far, 3.0, 0.0});
	ball.addComponent<component::PhysicsRegion>().region = 3;
	m_scene.getPhysicsSettings().gravity = {0.f, -9.81f, 0.f};
	m_scene.syncWorldPositions();
	PhysicCommand::init(m_scene);
	run(240);
	EXPECT_NEAR(locationOf(m_scene, ball).y(), 0.25, 0.05);
	EXPECT_NEAR(locationOf(m_scene, ball).x(), g_far, 1e-3);
	const auto scene = mkShared<Scene>();
	scene->getPhysicsSettings().regionRadius = 5000.0;
	scene->createEntity("region").addComponent<component::PhysicsRegion>().region = 12;
	const auto text = SceneSerializer(scene).serializeToString();
	const auto loaded = mkShared<Scene>();
	ASSERT_TRUE(
			SceneSerializer(loaded).deserializeFromBuffer(std::vector<uint8_t>(text.begin(), text.end())).has_value());
	EXPECT_EQ(loaded->getPhysicsSettings().regionRadius, 5000.0);
	const auto regions = loaded->view<component::PhysicsRegion>();
	ASSERT_EQ(regions.size(), 1u);
	EXPECT_EQ(regions.get<component::PhysicsRegion>(regions.front()).region, 12u);
}

TEST_F(PhysicsRegionTest, ABodyOfASubspaceMovesOnlyWhenItsSubspaceSteps) {
	const auto base = addBall(m_scene, "base", {0.0, 10.0, 0.0});
	auto sub = addBall(m_scene, "sub", {0.0, 20.0, 0.0});
	sub.addComponent<component::Subspace>().id = 2;
	m_scene.syncWorldPositions();
	PhysicCommand::init(m_scene);
	PhysicCommand::setVelocity3D(base, {1.f, 0.f, 0.f});
	PhysicCommand::setVelocity3D(sub, {1.f, 0.f, 0.f});
	EXPECT_NE(PhysicCommand::getRegion(sub), 0u);
	EXPECT_EQ(PhysicCommand::getRegion(base), 0u);
	run(30);
	EXPECT_GT(locationOf(m_scene, base).x(), 0.4);
	EXPECT_NEAR(locationOf(m_scene, sub).x(), 0.0, 1e-9);
	for (int i = 0; i < 90; ++i) PhysicCommand::stepSubspace(m_scene, 2);
	const double seconds = 90.0 * m_scene.getSimulationClock().getStepSeconds();
	EXPECT_NEAR(locationOf(m_scene, sub).x(), seconds, 1e-3);
	EXPECT_LT(locationOf(m_scene, base).x(), 0.6);
}
