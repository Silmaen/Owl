/**
 * @file FreezeAtRest_test.cpp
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
#include <scene/SceneSerializer.h>
#include <scene/component/components.h>

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

using namespace owl;
using namespace owl::physics;
using namespace owl::scene;

namespace {

void runFrames(Scene& ioScene, const int iFrames) {
	core::Timestep step;
	step.forceUpdate(std::chrono::microseconds(16'667));
	for (int frame = 0; frame < iFrames; ++frame) ioScene.onUpdateRuntime(step, false);
}

// A smooth planet of 1 km, pulling toward its centre, its equator moving at about 10 m/s.
auto addPlanet(Scene& ioScene) -> Entity {
	ioScene.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	auto planet = ioScene.createEntity("Planet");
	planet.addComponent<component::WorldPosition>();
	auto& component = planet.addComponent<component::Planet>();
	component.settings.radius = 1000.0;
	component.settings.heightScale = 0.f;
	component.settings.seaLevel = 0.f;
	component.settings.detailAmplitude = 0.f;
	auto& source = planet.addComponent<component::GravitySource>();
	source.type = component::GravitySource::Type::Spherical;
	source.strength = 10.f;
	source.radius = 1000.f;
	planet.addComponent<component::Spin>().period = 600.0;
	return planet;
}

auto addBox(Scene& ioScene, const math::vec3f& iPosition, const bool iFreeze) -> Entity {
	auto box = ioScene.createEntity("Box");
	box.getComponent<component::Transform>().transform.translation() = iPosition;
	auto& [body] = box.addComponent<component::PhysicBody>();
	body.type = SceneBody::BodyType::Dynamic;
	body.dimension = SceneBody::Dimension::Space;
	body.friction = 1.f;
	body.freezeAtRest = iFreeze;
	return box;
}

auto toFloat(const math::vec3d& iVector) -> math::vec3f {
	return {static_cast<float>(iVector.x()), static_cast<float>(iVector.y()), static_cast<float>(iVector.z())};
}

class FreezeAtRestTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		OWL_REQUIRE_MODULE(PHYSICS);
		m_planet = addPlanet(m_scene);
		const auto ground = component::getPlanetGround(m_planet, {2000.0, 0.0, 0.0});
		ASSERT_TRUE(ground.has_value());
		m_ground = static_cast<float>(ground->point.norm());
	}

	void TearDown() override { core::Log::invalidate(); }

	[[nodiscard]] auto groundVelocity(const Entity& iEntity) const -> math::vec3f {
		return toFloat(component::getCarriedVelocity(m_scene, m_planet, m_scene.getEntityWorldPosition(iEntity)));
	}

	[[nodiscard]] auto localOf(const Entity& iEntity) const -> math::vec3d {
		return component::getPlanetFrame(m_scene, m_planet).toLocal(m_scene.getEntityWorldPosition(iEntity));
	}

	// Starts with the body on the ground, at the speed of the ground.
	void start(const Entity& iBox) {
		m_scene.onStartRuntime();
		PhysicCommand::setVelocity3D(iBox, groundVelocity(iBox));
	}

	Scene m_scene;
	Entity m_planet;
	float m_ground = 1000.f;
};

}// namespace

TEST_F(FreezeAtRestTest, OnATurningGroundOnlyAFrozenBodyLeavesTheSolver) {
	const auto box = addBox(m_scene, {m_ground + 0.5f, 0.f, 0.f}, true);
	const auto other = addBox(m_scene, {m_ground + 0.5f, 0.f, 10.f}, false);
	start(box);
	PhysicCommand::setVelocity3D(other, groundVelocity(other));
	runFrames(m_scene, 240);
	ASSERT_TRUE(PhysicCommand::isFrozen(box));
	// The solver never puts a body to sleep on a ground that moves.
	EXPECT_FALSE(PhysicCommand::isFrozen(other));
	EXPECT_TRUE(PhysicCommand::getSnapshot(other).awake);
	const auto place = localOf(box);
	runFrames(m_scene, 300);
	EXPECT_TRUE(PhysicCommand::isFrozen(box));
	EXPECT_LT((localOf(box) - place).norm(), 0.01);
	EXPECT_LT((PhysicCommand::getVelocity3D(box) - groundVelocity(box)).norm(), 0.05f);
	EXPECT_TRUE(PhysicCommand::isTouching(m_scene, box, m_planet));
	EXPECT_NEAR(PhysicCommand::getMass(box), 1.f, 1e-4f);
	m_scene.onEndRuntime();
}

TEST_F(FreezeAtRestTest, APushGivesItBackWithoutAJolt) {
	const auto box = addBox(m_scene, {m_ground + 0.5f, 0.f, 0.f}, true);
	start(box);
	runFrames(m_scene, 240);
	ASSERT_TRUE(PhysicCommand::isFrozen(box));
	PhysicCommand::addForce(box, {0.f, 0.f, 0.f});
	EXPECT_TRUE(PhysicCommand::isFrozen(box));
	const auto place = localOf(box);
	PhysicCommand::addForce(box, {0.f, 0.f, 0.01f});
	EXPECT_FALSE(PhysicCommand::isFrozen(box));
	runFrames(m_scene, 30);
	EXPECT_LT((localOf(box) - place).norm(), 0.02);
	EXPECT_LT((PhysicCommand::getVelocity3D(box) - groundVelocity(box)).norm(), 0.1f);
	EXPECT_TRUE(PhysicCommand::isTouching(m_scene, box, m_planet));
	runFrames(m_scene, 120);
	EXPECT_TRUE(PhysicCommand::isFrozen(box));
	// A jump: it leaves the ground.
	PhysicCommand::impulse3D(box, {3.f, 0.f, 0.f});
	runFrames(m_scene, 10);
	EXPECT_FALSE(PhysicCommand::isFrozen(box));
	EXPECT_GT(localOf(box).norm(), place.norm() + 0.2);
	m_scene.onEndRuntime();
}

TEST_F(FreezeAtRestTest, ABodyFallingOnItGivesItBack) {
	const auto box = addBox(m_scene, {m_ground + 0.5f, 0.f, 0.f}, true);
	start(box);
	runFrames(m_scene, 240);
	ASSERT_TRUE(PhysicCommand::isFrozen(box));
	const auto above = m_scene.getEntityWorldPosition(box) * (1.0 + 2.0 / static_cast<double>(m_ground));
	const auto falling = addBox(m_scene, toFloat(above), false);
	runFrames(m_scene, 1);
	PhysicCommand::setVelocity3D(falling, groundVelocity(falling));
	bool given = false;
	for (int frame = 0; frame < 90 && !given; ++frame) {
		runFrames(m_scene, 1);
		given = !PhysicCommand::isFrozen(box);
	}
	EXPECT_TRUE(given);
	m_scene.onEndRuntime();
}

TEST_F(FreezeAtRestTest, ATimeWarpKeepsItOnItsPlace) {
	const auto box = addBox(m_scene, {m_ground + 0.5f, 0.f, 0.f}, true);
	start(box);
	runFrames(m_scene, 240);
	ASSERT_TRUE(PhysicCommand::isFrozen(box));
	const auto place = localOf(box);
	m_scene.setTimeScale(1000.f);
	runFrames(m_scene, 30);
	ASSERT_TRUE(PhysicCommand::isOnRails(m_scene));
	EXPECT_LT((localOf(box) - place).norm(), 0.01);
	m_scene.setTimeScale(1.f);
	runFrames(m_scene, 30);
	EXPECT_TRUE(PhysicCommand::isFrozen(box));
	EXPECT_LT((localOf(box) - place).norm(), 0.01);
	m_scene.onEndRuntime();
}

TEST_F(FreezeAtRestTest, ARewindPutsItBackOnItsGround) {
	const auto box = addBox(m_scene, {m_ground + 0.5f, 0.f, 0.f}, true);
	start(box);
	runFrames(m_scene, 240);
	ASSERT_TRUE(PhysicCommand::isFrozen(box));
	const auto state = PhysicCommand::saveState(m_scene);
	PhysicCommand::impulse3D(box, {3.f, 0.f, 0.f});
	runFrames(m_scene, 5);
	ASSERT_FALSE(PhysicCommand::isFrozen(box));
	ASSERT_TRUE(PhysicCommand::restoreState(m_scene, state));
	EXPECT_TRUE(PhysicCommand::isFrozen(box));
	m_scene.onEndRuntime();
}

TEST_F(FreezeAtRestTest, JoinedBodiesFreezeTogether) {
	const auto box = addBox(m_scene, {m_ground + 0.5f, 0.f, 0.f}, true);
	auto leg = addBox(m_scene, {m_ground + 0.5f, 0.f, 1.5f}, false);
	auto& joint = leg.addComponent<component::PhysicJoint>().joint;
	joint.type = SceneJoint::Type::Hinge;
	joint.axis = {0.f, 1.f, 0.f};
	joint.connected = box.getUUID();
	start(box);
	PhysicCommand::setVelocity3D(leg, groundVelocity(leg));
	runFrames(m_scene, 300);
	EXPECT_TRUE(PhysicCommand::isFrozen(box));
	EXPECT_TRUE(PhysicCommand::isFrozen(leg));
	PhysicCommand::setJointTarget(leg, 0.1f, 2.f);
	EXPECT_FALSE(PhysicCommand::isFrozen(box));
	EXPECT_FALSE(PhysicCommand::isFrozen(leg));
	m_scene.onEndRuntime();
}

TEST_F(FreezeAtRestTest, OnAStillGroundItSleeps) {
	m_planet.getComponent<component::Spin>().enabled = false;
	const auto box = addBox(m_scene, {m_ground + 0.5f, 0.f, 0.f}, true);
	m_scene.onStartRuntime();
	runFrames(m_scene, 240);
	EXPECT_TRUE(PhysicCommand::isFrozen(box));
	PhysicCommand::impulse3D(box, {3.f, 0.f, 0.f});
	EXPECT_FALSE(PhysicCommand::isFrozen(box));
	m_scene.onEndRuntime();
}

TEST(FreezeAtRest, TheFieldIsSavedOnlyWhenSet) {
	core::Log::init(core::Log::Level::Off);
	const auto scene = mkShared<Scene>();
	addBox(*scene, {0.f, 0.f, 0.f}, false);
	EXPECT_EQ(SceneSerializer(scene).serializeToString().find("freezeAtRest"), std::string::npos);
	addBox(*scene, {0.f, 0.f, 0.f}, true);
	const auto text = SceneSerializer(scene).serializeToString();
	const auto loaded = mkShared<Scene>();
	ASSERT_TRUE(
			SceneSerializer(loaded).deserializeFromBuffer(std::vector<uint8_t>(text.begin(), text.end())).has_value());
	int asking = 0;
	for (const auto [handle, component]: loaded->view<component::PhysicBody>().each())
		asking += component.body.freezeAtRest ? 1 : 0;
	EXPECT_EQ(asking, 1);
	core::Log::invalidate();
}
