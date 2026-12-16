/**
 * @file PhysicSixDof_test.cpp
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <physics/PhysicCommand.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/component/components.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <numbers>

using namespace owl;
using namespace owl::physics;
using namespace owl::scene;

namespace {

void runFrames(Scene& ioScene, const int iFrames) {
	core::Timestep ts;
	ts.forceUpdate(std::chrono::microseconds(16'667));
	for (int f = 0; f < iFrames; ++f) PhysicCommand::frame(ioScene, ts);
}

auto placeOf(const Entity& iEntity) -> math::vec3f {
	return iEntity.getComponent<component::Transform>().transform.translation();
}

class SixDofTest : public testing::Test {
protected:
	void SetUp() override { core::Log::init(core::Log::Level::Off); }

	void TearDown() override {
		PhysicCommand::destroy(m_scene);
		core::Log::invalidate();
	}

	// A body hanging by a joint to the world, free on Y between the limits and locked elsewhere.
	auto addSprung(const float iGravityScale) -> SceneJoint& {
		m_body = m_scene.createEntity("body");
		m_body.getComponent<component::Transform>().transform.translation() = {0.f, 5.f, 0.f};
		auto& [body] = m_body.addComponent<component::PhysicBody>();
		body.type = SceneBody::BodyType::Dynamic;
		body.dimension = SceneBody::Dimension::Space;
		body.gravityScale = iGravityScale;
		auto& [joint] = m_body.addComponent<component::PhysicJoint>();
		joint.type = SceneJoint::Type::SixDof;
		joint.linearMode[1] = SceneJoint::AxisMode::Limited;
		joint.linearLower.y() = -1.f;
		joint.linearUpper.y() = 1.f;
		return joint;
	}

	Scene m_scene;
	Entity m_body;
};

}// namespace

TEST_F(SixDofTest, ASpringBringsTheLimitedAxisBackToRest) {
	auto& joint = addSprung(0.f);
	joint.springFrequency = 2.f;
	joint.springDamping = 0.4f;
	PhysicCommand::init(m_scene);
	PhysicCommand::setVelocity3D(m_body, {0.f, 3.f, 0.f});
	float highest = 0.f;
	for (int f = 0; f < 40; ++f) {
		runFrames(m_scene, 1);
		highest = std::max(highest, placeOf(m_body).y() - 5.f);
	}
	EXPECT_GT(highest, 0.1f);
	EXPECT_LE(highest, 1.05f);
	runFrames(m_scene, 400);
	EXPECT_NEAR(placeOf(m_body).y(), 5.f, 0.03f);
	EXPECT_NEAR(placeOf(m_body).x(), 0.f, 0.01f);
	EXPECT_NEAR(placeOf(m_body).z(), 0.f, 0.01f);
}

TEST_F(SixDofTest, TheSpringHoldsTheBodyWhereItsWeightBalancesIt) {
	auto& joint = addSprung(1.f);
	joint.springFrequency = 2.f;
	joint.springDamping = 0.6f;
	PhysicCommand::init(m_scene);
	runFrames(m_scene, 400);
	const float sag = 9.81f / std::pow(2.f * std::numbers::pi_v<float> * 2.f, 2.f);
	EXPECT_NEAR(placeOf(m_body).y(), 5.f - sag, 0.03f);
	EXPECT_NEAR(PhysicCommand::getJointPose(m_body)[1], -sag, 0.03f);
}

TEST_F(SixDofTest, TheLimitsHoldTheBody) {
	addSprung(1.f);
	PhysicCommand::init(m_scene);
	runFrames(m_scene, 120);
	EXPECT_NEAR(placeOf(m_body).y(), 4.f, 0.05f);
	EXPECT_NEAR(placeOf(m_body).x(), 0.f, 0.01f);
	EXPECT_NEAR(PhysicCommand::getJointPose(m_body)[1], -1.f, 0.05f);
}

TEST_F(SixDofTest, AFreeAxisMovesAndALockedOneDoesNot) {
	auto& joint = addSprung(0.f);
	joint.linearMode[1] = SceneJoint::AxisMode::Locked;
	joint.linearMode[0] = SceneJoint::AxisMode::Free;
	PhysicCommand::init(m_scene);
	PhysicCommand::setVelocity3D(m_body, {2.f, 2.f, 0.f});
	runFrames(m_scene, 60);
	EXPECT_GT(placeOf(m_body).x(), 1.f);
	EXPECT_NEAR(placeOf(m_body).y(), 5.f, 0.02f);
}

TEST_F(SixDofTest, ALimitedRotationHolds) {
	auto& joint = addSprung(0.f);
	joint.linearMode[1] = SceneJoint::AxisMode::Locked;
	joint.angularMode[2] = SceneJoint::AxisMode::Limited;
	joint.angularLower.z() = -0.3f;
	joint.angularUpper.z() = 0.3f;
	PhysicCommand::init(m_scene);
	PhysicCommand::setAngularVelocity3D(m_body, {0.f, 0.f, 4.f});
	runFrames(m_scene, 60);
	EXPECT_NEAR(std::abs(PhysicCommand::getJointPose(m_body)[5]), 0.3f, 0.05f);
}

TEST_F(SixDofTest, AnOverloadedJointBreaks) {
	auto& joint = addSprung(1.f);
	joint.linearMode[1] = SceneJoint::AxisMode::Locked;
	joint.breakForce = 20.f;
	m_body.getComponent<component::PhysicBody>().body.density = 10.f;
	PhysicCommand::init(m_scene);
	runFrames(m_scene, 30);
	EXPECT_EQ(m_body.getComponent<component::PhysicJoint>().joint.jointId, 0u);
	EXPECT_EQ(PhysicCommand::takeJointBreaks(m_scene).size(), 1u);
	EXPECT_LT(placeOf(m_body).y(), 4.f);
}

TEST_F(SixDofTest, AJointBelowItsBreakForceHolds) {
	auto& joint = addSprung(1.f);
	joint.linearMode[1] = SceneJoint::AxisMode::Locked;
	joint.breakForce = 500.f;
	PhysicCommand::init(m_scene);
	runFrames(m_scene, 60);
	EXPECT_NE(m_body.getComponent<component::PhysicJoint>().joint.jointId, 0u);
	EXPECT_NEAR(placeOf(m_body).y(), 5.f, 0.02f);
}
