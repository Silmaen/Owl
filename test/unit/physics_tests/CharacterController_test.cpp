/**
 * @file CharacterController_test.cpp
 * @author Silmaen
 * @date 20/12/2026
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

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

using namespace owl;
using namespace owl::physics;
using namespace owl::scene;

namespace {

auto addFloor(Scene& ioScene) -> Entity {
	auto entity = ioScene.createEntity("floor");
	entity.getComponent<component::Transform>().transform.translation() = {0.f, -0.5f, 0.f};
	auto& [body] = entity.addComponent<component::PhysicBody>();
	body.type = SceneBody::BodyType::Static;
	body.dimension = SceneBody::Dimension::Space;
	body.shape = SceneBody::Shape::Box;
	body.colliderSize = {100.f, 1.f, 100.f};
	return entity;
}

auto addWalker(Scene& ioScene, const math::vec3f& iPosition) -> Entity {
	auto entity = ioScene.createEntity("walker");
	entity.getComponent<component::Transform>().transform.translation() = iPosition;
	entity.addComponent<component::CharacterController>();
	return entity;
}

void run(Scene& ioScene, const int iSteps) {
	for (int i = 0; i < iSteps; ++i) PhysicCommand::step(ioScene);
}

class CharacterControllerTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		OWL_REQUIRE_MODULE(PHYSICS);
		m_scene.getPhysicsSettings().interpolate = false;
	}

	void TearDown() override {
		PhysicCommand::destroy(m_scene);
		core::Log::invalidate();
	}

	Scene m_scene;
};

}// namespace

TEST_F(CharacterControllerTest, ItStandsOnTheFloor) {
	addFloor(m_scene);
	const auto walker = addWalker(m_scene, {0.f, 1.5f, 0.f});
	PhysicCommand::init(m_scene);
	run(m_scene, 120);
	const auto& character = walker.getComponent<component::CharacterController>();
	EXPECT_TRUE(character.m_grounded);
	EXPECT_NEAR(walker.getComponent<component::Transform>().transform.translation().y(), 0.9f, 0.1f);
	EXPECT_NEAR(character.m_up.y(), 1.f, 1e-4f);
}

TEST_F(CharacterControllerTest, ItWalksAndJumps) {
	addFloor(m_scene);
	const auto walker = addWalker(m_scene, {0.f, 0.95f, 0.f});
	PhysicCommand::init(m_scene);
	run(m_scene, 30);
	auto& character = walker.getComponent<component::CharacterController>();
	character.m_moveInput = {0.f, 1.f};
	run(m_scene, 60);
	const auto walked = walker.getComponent<component::Transform>().transform.translation();
	// Forward is -Z for an entity that is not turned; one second at the walk speed.
	EXPECT_NEAR(walked.z(), -character.walkSpeed, 0.5f);
	EXPECT_NEAR(walked.x(), 0.f, 0.05f);
	character.m_moveInput = {0.f, 0.f};
	character.m_jump = true;
	float highest = walked.y();
	for (int i = 0; i < 40; ++i) {
		PhysicCommand::step(m_scene);
		highest = std::max(highest, walker.getComponent<component::Transform>().transform.translation().y());
	}
	EXPECT_GT(highest, walked.y() + 0.5f);
	run(m_scene, 80);
	EXPECT_TRUE(character.m_grounded);
}

TEST_F(CharacterControllerTest, ItClimbsAStepAndStopsAtAWall) {
	addFloor(m_scene);
	auto step = m_scene.createEntity("step");
	step.getComponent<component::Transform>().transform.translation() = {0.f, 0.15f, -3.f};
	auto& [body] = step.addComponent<component::PhysicBody>();
	body.type = SceneBody::BodyType::Static;
	body.dimension = SceneBody::Dimension::Space;
	body.colliderSize = {4.f, 0.3f, 1.f};
	const auto walker = addWalker(m_scene, {0.f, 0.95f, 0.f});
	PhysicCommand::init(m_scene);
	run(m_scene, 30);
	walker.getComponent<component::CharacterController>().m_moveInput = {0.f, 1.f};
	run(m_scene, 50);
	const auto position = walker.getComponent<component::Transform>().transform.translation();
	EXPECT_LT(position.z(), -2.8f);
	EXPECT_GT(position.z(), -3.5f);
	EXPECT_NEAR(position.y(), 0.3f + 0.9f, 0.1f);
}

TEST_F(CharacterControllerTest, ItsUpFollowsARadialGravityField) {
	m_scene.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	auto planet = m_scene.createEntity("planet");
	auto& source = planet.addComponent<component::GravitySource>();
	source.type = component::GravitySource::Type::Point;
	source.strength = 10.f;
	source.radius = 10.f;
	const auto walker = addWalker(m_scene, {20.f, 0.f, 0.f});
	PhysicCommand::init(m_scene);
	run(m_scene, 5);
	const auto& character = walker.getComponent<component::CharacterController>();
	EXPECT_NEAR(character.m_up.x(), 1.f, 1e-3f);
	EXPECT_NEAR(character.m_up.y(), 0.f, 1e-3f);
	auto& transform = walker.getComponent<component::Transform>().transform;
	transform.translation() = {0.f, 0.f, 20.f};
	PhysicCommand::destroy(m_scene);
	PhysicCommand::init(m_scene);
	run(m_scene, 5);
	EXPECT_NEAR(character.m_up.z(), 1.f, 1e-3f);
	// Falling toward the planet: the walker moves along -up.
	EXPECT_LT(walker.getComponent<component::Transform>().transform.translation().z(), 20.f);
}

TEST_F(CharacterControllerTest, ItsUpPointsToTheAxisOfATurningHabitat) {
	m_scene.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	auto ring = m_scene.createEntity("ring");
	auto& source = ring.addComponent<component::GravitySource>();
	source.type = component::GravitySource::Type::Axial;
	source.direction = {0.f, 0.f, 1.f};
	source.strength = 9.81f;
	source.radius = 50.f;
	const auto walker = addWalker(m_scene, {0.f, -45.f, 3.f});
	PhysicCommand::init(m_scene);
	run(m_scene, 5);
	const auto& character = walker.getComponent<component::CharacterController>();
	EXPECT_NEAR(character.m_up.y(), 1.f, 1e-3f);
	EXPECT_NEAR(character.m_up.z(), 0.f, 1e-3f);
	EXPECT_LT(walker.getComponent<component::Transform>().transform.translation().y(), -45.f);
}

TEST_F(CharacterControllerTest, TheComponentRoundTrips) {
	const auto scene = mkShared<Scene>();
	auto walker = scene->createEntity("walker");
	auto& character = walker.addComponent<component::CharacterController>();
	character.radius = 0.3f;
	character.height = 1.6f;
	character.maxSlope = 35.f;
	character.stepHeight = 0.25f;
	character.walkSpeed = 2.5f;
	character.jumpSpeed = 7.f;
	character.mass = 55.f;
	character.gravityScale = 0.5f;
	const auto text = SceneSerializer(scene).serializeToString();
	const auto loaded = mkShared<Scene>();
	ASSERT_TRUE(
			SceneSerializer(loaded).deserializeFromBuffer(std::vector<uint8_t>(text.begin(), text.end())).has_value());
	const auto walkers = loaded->view<component::CharacterController>();
	ASSERT_EQ(walkers.size(), 1u);
	const auto& read = walkers.get<component::CharacterController>(walkers.front());
	EXPECT_EQ(read.radius, 0.3f);
	EXPECT_EQ(read.height, 1.6f);
	EXPECT_EQ(read.maxSlope, 35.f);
	EXPECT_EQ(read.stepHeight, 0.25f);
	EXPECT_EQ(read.walkSpeed, 2.5f);
	EXPECT_EQ(read.jumpSpeed, 7.f);
	EXPECT_EQ(read.mass, 55.f);
	EXPECT_EQ(read.gravityScale, 0.5f);
}

TEST_F(CharacterControllerTest, AFloatingCharacterKeepsItsVelocityAndThrusts) {
	m_scene.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	const auto astronaut = addWalker(m_scene, {0.f, 0.f, 0.f});
	auto& character = astronaut.getComponent<component::CharacterController>();
	character.freeFloat = true;
	PhysicCommand::init(m_scene);
	character.m_newVelocity = {1.f, 0.f, 0.f};
	character.m_setVelocity = true;
	run(m_scene, 60);
	const auto& place = astronaut.getComponent<component::Transform>().transform.translation();
	EXPECT_NEAR(place.x(), 1.f, 0.05f);
	EXPECT_NEAR(character.m_velocity.x(), 1.f, 1e-3f);
	character.m_thrust = {0.f, 2.f, 0.f};
	run(m_scene, 60);
	EXPECT_NEAR(astronaut.getComponent<component::Transform>().transform.translation().y(), 1.f, 0.1f);
	character.m_thrust = {0.f, 0.f, 0.f};
	character.m_impulse = {-1.f, 0.f, 0.f};
	run(m_scene, 2);
	EXPECT_NEAR(character.m_velocity.x(), 0.f, 1e-3f);
	EXPECT_FALSE(character.m_grounded);
}

TEST_F(CharacterControllerTest, AGrabbingCharacterMovesWithWhatItHolds) {
	m_scene.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	auto station = m_scene.createEntity("station");
	station.getComponent<component::Transform>().transform.translation() = {10.f, 0.f, 0.f};
	auto& [body] = station.addComponent<component::PhysicBody>();
	body.type = SceneBody::BodyType::Dynamic;
	body.dimension = SceneBody::Dimension::Space;
	const auto astronaut = addWalker(m_scene, {0.f, 0.f, 0.f});
	auto& character = astronaut.getComponent<component::CharacterController>();
	character.freeFloat = true;
	PhysicCommand::init(m_scene);
	PhysicCommand::setVelocity3D(station, {0.f, 0.f, 2.f});
	character.m_grab = station.getUUID();
	character.m_grabPoint = {0.f, 2.f, 0.f};
	run(m_scene, 30);
	const auto& place = astronaut.getComponent<component::Transform>().transform.translation();
	const auto& held = station.getComponent<component::Transform>().transform.translation();
	EXPECT_NEAR(place.x(), held.x(), 0.05f);
	EXPECT_NEAR(place.y(), held.y() + 2.f, 0.1f);
	EXPECT_NEAR(place.z(), held.z(), 0.1f);
	EXPECT_NEAR(character.m_velocity.z(), 2.f, 0.05f);
	character.m_grab = core::UUID{0};
	run(m_scene, 30);
	EXPECT_NEAR(character.m_velocity.z(), 2.f, 0.05f) << "the velocity of the hold is kept";
}
