/**
 * @file RailsJoints_test.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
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

using namespace owl;
using namespace owl::physics;
using namespace owl::scene;

namespace {

constexpr float g_target = 0.5f;

void runFrames(Scene& ioScene, const int iFrames) {
	core::Timestep step;
	step.forceUpdate(std::chrono::microseconds(16'667));
	for (int frame = 0; frame < iFrames; ++frame) ioScene.onUpdateRuntime(step, false);
}

auto addBox(Scene& ioScene, const math::vec3f& iPosition) -> Entity {
	auto box = ioScene.createEntity("Box");
	box.getComponent<component::Transform>().transform.translation() = iPosition;
	auto& [body] = box.addComponent<component::PhysicBody>();
	body.type = SceneBody::BodyType::Dynamic;
	body.dimension = SceneBody::Dimension::Space;
	return box;
}

// A small body pulling 10 m/s2 at 5 m, and two boxes of 1 m joined by a servo.
class RailsJointsTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		OWL_REQUIRE_MODULE(PHYSICS);
		m_scene.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
		auto& source = m_scene.createEntity("Source").addComponent<component::GravitySource>();
		source.type = component::GravitySource::Type::Spherical;
		source.strength = 10.f;
		source.radius = 5.f;
	}

	void TearDown() override { core::Log::invalidate(); }

	void addPair() {
		m_hub = addBox(m_scene, {20.f, 0.f, 0.f});
		m_arm = addBox(m_scene, {21.5f, 0.f, 0.f});
		auto& joint = m_arm.addComponent<component::PhysicJoint>().joint;
		joint.type = SceneJoint::Type::Hinge;
		joint.connected = m_hub.getUUID();
		joint.anchor = {-0.75f, 0.f, 0.f};
		joint.axis = {0.f, 0.f, 1.f};
		joint.motor = true;
		joint.motorMode = SceneJoint::MotorMode::Position;
		joint.motorTarget = g_target;
	}

	void launch(const float iSpeed) {
		m_scene.onStartRuntime();
		PhysicCommand::setVelocity3D(m_hub, {0.f, iSpeed, 0.f});
		PhysicCommand::setVelocity3D(m_arm, {0.f, iSpeed, 0.f});
	}

	[[nodiscard]] auto gap() const -> double {
		return (m_scene.getEntityWorldPosition(m_arm) - m_scene.getEntityWorldPosition(m_hub)).norm();
	}

	Scene m_scene;
	Entity m_hub;
	Entity m_arm;
};

}// namespace

TEST_F(RailsJointsTest, AWarpKeepsThePoseOfAServoInOrbit) {
	addPair();
	launch(std::sqrt(250.f / 20.75f));
	runFrames(m_scene, 180);
	const float angle = PhysicCommand::getJointPosition(m_arm);
	ASSERT_NEAR(angle, g_target, 0.05f);
	const double distance = gap();
	const auto before = m_scene.getEntityWorldPosition(m_hub);
	m_scene.setTimeScale(1000.f);
	runFrames(m_scene, 20);
	ASSERT_TRUE(PhysicCommand::isOnRails(m_scene));
	EXPECT_NEAR(PhysicCommand::getJointPosition(m_arm), angle, 1e-3f);
	EXPECT_NEAR(gap(), distance, 1e-3);
	EXPECT_GT((m_scene.getEntityWorldPosition(m_hub) - before).norm(), 0.5);
	EXPECT_NEAR(m_scene.getEntityWorldPosition(m_hub).norm(), 20.75, 2.5);
	// Back in the solver the joint has nothing to pull together.
	m_scene.setTimeScale(1.f);
	runFrames(m_scene, 5);
	EXPECT_FALSE(PhysicCommand::isOnRails(m_scene));
	EXPECT_NEAR(PhysicCommand::getJointPosition(m_arm), angle, 0.02f);
	EXPECT_NEAR(gap(), distance, 0.01);
	EXPECT_LT(PhysicCommand::getAngularVelocity3D(m_hub).norm(), 0.3f);
	m_scene.onEndRuntime();
}

TEST_F(RailsJointsTest, JoinedBodiesLandTogether) {
	addPair();
	launch(0.f);
	runFrames(m_scene, 30);
	const float angle = PhysicCommand::getJointPosition(m_arm);
	const double distance = gap();
	m_scene.setTimeScale(1000.f);
	runFrames(m_scene, 20);
	EXPECT_NEAR(PhysicCommand::getJointPosition(m_arm), angle, 1e-3f);
	EXPECT_NEAR(gap(), distance, 1e-3);
	EXPECT_LT(m_scene.getEntityWorldPosition(m_hub).norm(), 8.0);
	EXPECT_GT(m_scene.getEntityWorldPosition(m_hub).norm(), 5.0);
	m_scene.onEndRuntime();
}

TEST_F(RailsJointsTest, ABodyJoinedToTheWorldStaysInPlace) {
	auto wheel = addBox(m_scene, {20.f, 0.f, 0.f});
	auto& joint = wheel.addComponent<component::PhysicJoint>().joint;
	joint.type = SceneJoint::Type::Hinge;
	joint.axis = {0.f, 0.f, 1.f};
	joint.motor = true;
	joint.motorSpeed = 1.f;
	m_scene.onStartRuntime();
	runFrames(m_scene, 30);
	m_scene.setTimeScale(1000.f);
	runFrames(m_scene, 20);
	EXPECT_LT((m_scene.getEntityWorldPosition(wheel) - math::vec3d{20.0, 0.0, 0.0}).norm(), 0.05);
	m_scene.onEndRuntime();
}
