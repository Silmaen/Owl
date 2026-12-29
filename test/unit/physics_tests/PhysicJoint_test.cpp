/**
 * @file PhysicJoint_test.cpp
 * @author Silmaen
 * @date 05/11/2026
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
#include <cmath>
#include <cstdint>
#include <numbers>
#include <string>
#include <vector>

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

auto distance(const math::vec3f& iFirst, const math::vec3f& iSecond) -> float {
	const math::vec3f delta = iFirst - iSecond;
	return std::sqrt(delta.x() * delta.x() + delta.y() * delta.y() + delta.z() * delta.z());
}

class PhysicJointTest : public testing::Test {
protected:
	void SetUp() override { core::Log::init(core::Log::Level::Off); }

	void TearDown() override {
		PhysicCommand::destroy(m_scene);
		core::Log::invalidate();
	}

	auto addBox(const std::string& iName, const math::vec3f& iPosition, const SceneBody::Dimension iDimension)
			-> Entity {
		auto entity = m_scene.createEntity(iName);
		entity.getComponent<component::Transform>().transform.translation() = iPosition;
		auto& [body] = entity.addComponent<component::PhysicBody>();
		body.type = SceneBody::BodyType::Dynamic;
		body.dimension = iDimension;
		return entity;
	}

	auto addJoint(Entity iEntity, const SceneJoint::Type iType) -> SceneJoint& {
		auto& [joint] = iEntity.addComponent<component::PhysicJoint>();
		joint.type = iType;
		return joint;
	}

	Scene m_scene;
};

}// namespace

TEST_F(PhysicJointTest, AHingeToTheWorldSwingsAroundItsAnchor) {
	auto bob = addBox("bob", {2.f, 5.f, 0.f}, SceneBody::Dimension::Plane);
	addJoint(bob, SceneJoint::Type::Hinge).anchor = {-2.f, 0.f, 0.f};
	PhysicCommand::init(m_scene);
	const math::vec3f pivot{0.f, 5.f, 0.f};
	runFrames(m_scene, 30);
	EXPECT_NEAR(distance(placeOf(bob), pivot), 2.f, 0.02f);
	EXPECT_LT(placeOf(bob).y(), 4.f);
	EXPECT_NE(PhysicCommand::getJointPosition(bob), 0.f);
}

TEST_F(PhysicJointTest, ADistanceJointKeepsTwoBodiesApart) {
	auto top = addBox("top", {0.f, 5.f, 0.f}, SceneBody::Dimension::Space);
	top.getComponent<component::PhysicBody>().body.type = SceneBody::BodyType::Static;
	auto weight = addBox("weight", {1.5f, 3.f, 0.f}, SceneBody::Dimension::Space);
	auto& joint = addJoint(weight, SceneJoint::Type::Distance);
	joint.connected = top.getUUID();
	PhysicCommand::init(m_scene);
	const float length = distance(placeOf(weight), placeOf(top));
	runFrames(m_scene, 90);
	EXPECT_NEAR(distance(placeOf(weight), placeOf(top)), length, 0.03f);
	EXPECT_LT(placeOf(weight).x(), 1.4f);
}

TEST_F(PhysicJointTest, AFixedJointMovesTheBodiesAsOne) {
	auto left = addBox("left", {0.f, 5.f, 0.f}, SceneBody::Dimension::Plane);
	auto right = addBox("right", {1.f, 5.f, 0.f}, SceneBody::Dimension::Plane);
	addJoint(right, SceneJoint::Type::Fixed).connected = left.getUUID();
	PhysicCommand::init(m_scene);
	PhysicCommand::setVelocity(left, {3.f, 0.f});
	runFrames(m_scene, 30);
	EXPECT_NEAR(distance(placeOf(left), placeOf(right)), 1.f, 0.01f);
	EXPECT_GT(placeOf(right).x(), 1.5f);
}

TEST_F(PhysicJointTest, ASliderMotorDrivesTheBodyAlongItsAxis) {
	auto cart = addBox("cart", {0.f, 5.f, 0.f}, SceneBody::Dimension::Plane);
	auto& joint = addJoint(cart, SceneJoint::Type::Slider);
	joint.axis = {1.f, 0.f, 0.f};
	joint.motor = true;
	joint.motorSpeed = 2.f;
	joint.motorForce = 1000.f;
	PhysicCommand::init(m_scene);
	runFrames(m_scene, 60);
	PhysicCommand::syncSimulatedTransforms(m_scene);
	EXPECT_NEAR(placeOf(cart).y(), 5.f, 0.01f);
	EXPECT_NEAR(placeOf(cart).x(), 2.f, 0.1f);
	EXPECT_NEAR(PhysicCommand::getJointPosition(cart), placeOf(cart).x(), 0.01f);
	PhysicCommand::setJointMotor(cart, true, -2.f);
	runFrames(m_scene, 60);
	EXPECT_NEAR(placeOf(cart).x(), 0.f, 0.1f);
}

TEST_F(PhysicJointTest, APositionMotorHoldsTheJointAtItsTarget) {
	auto cart = addBox("cart", {0.f, 5.f, 0.f}, SceneBody::Dimension::Plane);
	auto& joint = addJoint(cart, SceneJoint::Type::Slider);
	joint.axis = {1.f, 0.f, 0.f};
	joint.motor = true;
	joint.motorMode = SceneJoint::MotorMode::Position;
	joint.motorTarget = 1.5f;
	joint.motorGain = 4.f;
	joint.motorForce = 1000.f;
	PhysicCommand::init(m_scene);
	runFrames(m_scene, 180);
	PhysicCommand::syncSimulatedTransforms(m_scene);
	EXPECT_NEAR(placeOf(cart).x(), 1.5f, 0.05f);
	EXPECT_NEAR(PhysicCommand::getJointPosition(cart), 1.5f, 0.05f);
	PhysicCommand::setJointTarget(cart, -1.f, 4.f);
	runFrames(m_scene, 180);
	EXPECT_NEAR(placeOf(cart).x(), -1.f, 0.05f);
}

TEST_F(PhysicJointTest, APositionMotorOfAHingeAndItsYamlRoundTrip) {
	m_scene.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	auto arm = addBox("arm", {2.f, 5.f, 0.f}, SceneBody::Dimension::Plane);
	auto& joint = addJoint(arm, SceneJoint::Type::Hinge);
	joint.anchor = {-2.f, 0.f, 0.f};
	joint.motor = true;
	joint.motorMode = SceneJoint::MotorMode::Position;
	joint.motorTarget = 0.6f;
	joint.motorGain = 6.f;
	joint.motorForce = 1.e5f;
	const auto scene = mkShared<Scene>();
	auto copy = scene->createEntity("copy");
	copy.addComponent<component::PhysicJoint>().joint = joint;
	const auto text = SceneSerializer(scene).serializeToString();
	const auto loaded = mkShared<Scene>();
	ASSERT_TRUE(
			SceneSerializer(loaded).deserializeFromBuffer(std::vector<uint8_t>(text.begin(), text.end())).has_value());
	const auto joints = loaded->view<component::PhysicJoint>();
	ASSERT_EQ(joints.size(), 1u);
	const auto& read = joints.get<component::PhysicJoint>(joints.front()).joint;
	EXPECT_EQ(read.motorMode, SceneJoint::MotorMode::Position);
	EXPECT_EQ(read.motorTarget, 0.6f);
	EXPECT_EQ(read.motorGain, 6.f);
	PhysicCommand::init(m_scene);
	runFrames(m_scene, 240);
	PhysicCommand::syncSimulatedTransforms(m_scene);
	EXPECT_NEAR(PhysicCommand::getJointPosition(arm), 0.6f, 0.05f);
}

TEST_F(PhysicJointTest, AJointWithoutTheConnectedBodyIsNotBuilt) {
	auto box = addBox("box", {0.f, 5.f, 0.f}, SceneBody::Dimension::Plane);
	addJoint(box, SceneJoint::Type::Hinge).connected = core::UUID{1234};
	PhysicCommand::init(m_scene);
	runFrames(m_scene, 30);
	EXPECT_EQ(box.getComponent<component::PhysicJoint>().joint.jointId, 0u);
	EXPECT_LT(placeOf(box).y(), 4.f);
}

TEST_F(PhysicJointTest, JointsAreRestoredWithTheState) {
	auto bob = addBox("bob", {2.f, 5.f, 0.f}, SceneBody::Dimension::Plane);
	addJoint(bob, SceneJoint::Type::Hinge).anchor = {-2.f, 0.f, 0.f};
	PhysicCommand::init(m_scene);
	runFrames(m_scene, 10);
	const auto state = PhysicCommand::saveState(m_scene);
	runFrames(m_scene, 40);
	PhysicCommand::syncSimulatedTransforms(m_scene);
	const auto first = placeOf(bob);
	ASSERT_TRUE(PhysicCommand::restoreState(m_scene, state));
	runFrames(m_scene, 40);
	PhysicCommand::syncSimulatedTransforms(m_scene);
	EXPECT_EQ(placeOf(bob), first);
}

TEST_F(PhysicJointTest, AJointRemovedFreesTheBody) {
	auto bob = addBox("bob", {2.f, 5.f, 0.f}, SceneBody::Dimension::Plane);
	addJoint(bob, SceneJoint::Type::Fixed);
	PhysicCommand::init(m_scene);
	runFrames(m_scene, 20);
	EXPECT_NEAR(placeOf(bob).y(), 5.f, 0.01f);
	bob.removeComponent<component::PhysicJoint>();
	runFrames(m_scene, 20);
	EXPECT_LT(placeOf(bob).y(), 4.5f);
}

TEST_F(PhysicJointTest, TheJointRoundTrips) {
	auto box = addBox("box", {0.f, 0.f, 0.f}, SceneBody::Dimension::Space);
	auto& joint = addJoint(box, SceneJoint::Type::Slider);
	joint.connected = core::UUID{42};
	joint.anchor = {1.f, 2.f, 3.f};
	joint.axis = {0.f, 1.f, 0.f};
	joint.limited = true;
	joint.lowerLimit = -1.f;
	joint.upperLimit = 2.f;
	joint.motor = true;
	joint.motorSpeed = 0.5f;
	const auto scene = mkShared<Scene>();
	scene->createEntityWithUUID(core::UUID{7}, "copy")
			.addComponent<component::PhysicJoint>(box.getComponent<component::PhysicJoint>());
	const std::string text = SceneSerializer(scene).serializeToString();
	const auto loaded = mkShared<Scene>();
	ASSERT_TRUE(SceneSerializer(loaded).deserializeFromBuffer(std::vector<uint8_t>(text.begin(), text.end()), "mem"));
	const auto copy = loaded->findEntityByUUID(core::UUID{7});
	ASSERT_TRUE(copy.hasComponent<component::PhysicJoint>());
	const auto& read = copy.getComponent<component::PhysicJoint>().joint;
	EXPECT_EQ(read.type, SceneJoint::Type::Slider);
	EXPECT_EQ(read.connected, core::UUID{42});
	EXPECT_EQ(read.anchor, (math::vec3f{1.f, 2.f, 3.f}));
	EXPECT_EQ(read.axis, (math::vec3f{0.f, 1.f, 0.f}));
	EXPECT_TRUE(read.limited);
	EXPECT_FLOAT_EQ(read.upperLimit, 2.f);
	EXPECT_TRUE(read.motor);
	EXPECT_FLOAT_EQ(read.motorSpeed, 0.5f);
}

TEST_F(PhysicJointTest, JointChildrenGiveABodySeveralJoints) {
	auto left = addBox("left", {-2.f, 5.f, 0.f}, SceneBody::Dimension::Space);
	left.getComponent<component::PhysicBody>().body.type = SceneBody::BodyType::Static;
	auto right = addBox("right", {2.f, 5.f, 0.f}, SceneBody::Dimension::Space);
	right.getComponent<component::PhysicBody>().body.type = SceneBody::BodyType::Static;
	auto bar = addBox("bar", {0.f, 5.f, 0.f}, SceneBody::Dimension::Space);
	auto first = m_scene.createEntity("first joint");
	m_scene.setParent(first, bar);
	addJoint(first, SceneJoint::Type::Distance).connected = left.getUUID();
	auto second = m_scene.createEntity("second joint");
	m_scene.setParent(second, bar);
	addJoint(second, SceneJoint::Type::Distance).connected = right.getUUID();
	auto lonely = m_scene.createEntity("lonely joint");
	addJoint(lonely, SceneJoint::Type::Fixed);
	PhysicCommand::init(m_scene);
	runFrames(m_scene, 90);
	EXPECT_NE(first.getComponent<component::PhysicJoint>().joint.jointId, 0u);
	EXPECT_NE(second.getComponent<component::PhysicJoint>().joint.jointId, 0u);
	EXPECT_EQ(lonely.getComponent<component::PhysicJoint>().joint.jointId, 0u);
	// Held from both sides, the bar hangs where it was.
	EXPECT_NEAR(placeOf(bar).y(), 5.f, 0.05f);
	first.removeComponent<component::PhysicJoint>();
	second.removeComponent<component::PhysicJoint>();
	runFrames(m_scene, 30);
	EXPECT_LT(placeOf(bar).y(), 4.f);
}

TEST_F(PhysicJointTest, AJointedGroupMovesAsOne) {
	m_scene.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	m_scene.getPhysicsSettings().interpolate = false;
	auto core = addBox("core", {0.f, 0.f, 0.f}, SceneBody::Dimension::Space);
	auto arm = addBox("arm", {2.f, 0.f, 0.f}, SceneBody::Dimension::Space);
	addJoint(arm, SceneJoint::Type::Fixed).connected = core.getUUID();
	auto tip = addBox("tip", {4.f, 0.f, 0.f}, SceneBody::Dimension::Space);
	auto holder = m_scene.createEntity("tip joint");
	m_scene.setParent(holder, tip);
	addJoint(holder, SceneJoint::Type::Hinge).connected = arm.getUUID();
	const auto loose = addBox("loose", {0.f, 10.f, 0.f}, SceneBody::Dimension::Space);
	PhysicCommand::init(m_scene);
	runFrames(m_scene, 2);
	const auto moved = PhysicCommand::setIslandTransform(core, {100.f, 0.f, 0.f},
														 {0.f, std::numbers::pi_v<float> / 2.f, 0.f}, {0.f, 0.f, 3.f});
	EXPECT_EQ(moved, 3u);
	runFrames(m_scene, 1);
	EXPECT_NEAR(placeOf(core).x(), 100.f, 0.1f);
	// A quarter turn about Y takes +X to -Z.
	EXPECT_NEAR(placeOf(arm).x(), 100.f, 0.1f);
	EXPECT_NEAR(placeOf(arm).z(), -2.f + 3.f / 60.f, 0.1f);
	EXPECT_NEAR(placeOf(tip).z(), -4.f + 3.f / 60.f, 0.1f);
	EXPECT_NEAR(PhysicCommand::getVelocity3D(tip).z(), 3.f, 0.05f);
	EXPECT_NEAR(placeOf(loose).y(), 10.f, 1e-4f);
	EXPECT_NEAR(placeOf(loose).x(), 0.f, 1e-4f);
}
