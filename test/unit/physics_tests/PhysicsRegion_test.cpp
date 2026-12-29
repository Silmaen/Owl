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

namespace {

// A static floor, a car and a walker of an authored region far from the scene origin, on a pull towards -Y.
struct FarSite {
	Entity floor;
	Entity car;
	Entity walker;
};

auto addFarSite(Scene& ioScene, const math::vec3d& iAt, const uint32_t iRegion) -> FarSite {
	FarSite site;
	site.floor = ioScene.createEntity("floor");
	auto& [floor] = site.floor.addComponent<component::PhysicBody>();
	floor.type = SceneBody::BodyType::Static;
	floor.dimension = SceneBody::Dimension::Space;
	floor.colliderSize = {400.f, 1.f, 400.f};
	floor.friction = 1.f;
	site.floor.addComponent<component::WorldPosition>().position = iAt + math::vec3d{0.0, -0.5, 0.0};
	site.floor.addComponent<component::PhysicsRegion>().region = iRegion;
	site.car = ioScene.createEntity("car");
	auto& [body] = site.car.addComponent<component::PhysicBody>();
	body.type = SceneBody::BodyType::Dynamic;
	body.dimension = SceneBody::Dimension::Space;
	body.colliderSize = {2.f, 0.5f, 4.f};
	body.density = 250.f;
	site.car.addComponent<component::WorldPosition>().position = iAt + math::vec3d{0.0, 0.9, 0.0};
	site.car.addComponent<component::PhysicsRegion>().region = iRegion;
	auto& vehicle = site.car.addComponent<component::WheeledVehicle>();
	for (const float x: {-1.f, 1.f})
		for (const float z: {-1.5f, 1.5f}) {
			component::WheeledVehicle::Wheel wheel;
			wheel.attachment = {x, -0.25f, z};
			wheel.steerable = z < 0.f;
			wheel.driven = z > 0.f;
			vehicle.wheels.push_back(wheel);
		}
	site.walker = ioScene.createEntity("walker");
	site.walker.addComponent<component::WorldPosition>().position = iAt + math::vec3d{20.0, 1.5, 0.0};
	site.walker.addComponent<component::PhysicsRegion>().region = iRegion;
	site.walker.addComponent<component::CharacterController>();
	ioScene.syncWorldPositions();
	return site;
}

}// namespace

TEST_F(PhysicsRegionTest, AVehicleAndACharacterRollAndWalkInTheirRegion) {
	m_scene.getPhysicsSettings().gravity = {0.f, -9.81f, 0.f};
	const math::vec3d at{g_far, 0.0, 3.0e5};
	auto site = addFarSite(m_scene, at, 7);
	PhysicCommand::init(m_scene);
	run(240);
	EXPECT_EQ(PhysicCommand::getRegion(site.car), 7u);
	ASSERT_NE(site.car.getComponent<component::WheeledVehicle>().vehicleId, 0u);
	for (const auto& wheel: site.car.getComponent<component::WheeledVehicle>().wheels) EXPECT_TRUE(wheel.m_contact);
	const auto& character = site.walker.getComponent<component::CharacterController>();
	EXPECT_NE(character.m_characterId, 0u);
	EXPECT_TRUE(character.m_grounded);
	const math::vec3d stood = locationOf(m_scene, site.walker);
	EXPECT_NEAR(stood.y(), 0.9, 0.1);
	EXPECT_NEAR(stood.x(), at.x() + 20.0, 1e-3);
	EXPECT_NEAR(stood.z(), at.z(), 1e-3);
	// The walker walks a second at its speed, exactly, two thousand kilometres away.
	site.walker.getComponent<component::CharacterController>().m_moveInput = {0.f, 1.f};
	run(60);
	EXPECT_NEAR(locationOf(m_scene, site.walker).z(), at.z() - static_cast<double>(character.walkSpeed), 0.5);
	m_scene.destroyEntity(site.walker);
	m_scene.destroyEntity(site.car);
	run(2);
}

TEST_F(PhysicsRegionTest, ARayFromAFarPointHitsTheBodiesOfItsRegion) {
	const math::vec3d at{g_far, 0.0, 3.0e5};
	const auto site = addFarSite(m_scene, at, 7);
	PhysicCommand::init(m_scene);
	run(1);
	const math::vec3d above = at + math::vec3d{100.0, 10.0, 50.0};
	EXPECT_EQ(PhysicCommand::getRegionAt(m_scene, above), 7u);
	EXPECT_EQ(PhysicCommand::getRegionAt(m_scene, {0.0, 0.0, 0.0}), 0u);
	const auto hit = PhysicCommand::raycastInRegion(m_scene, 7, above, {0.f, -1.f, 0.f}, 50.f);
	ASSERT_TRUE(hit.has_value());
	EXPECT_EQ(hit->entity, site.floor.getUUID());
	EXPECT_NEAR(hit->point.x(), above.x(), 1e-6);
	EXPECT_NEAR(hit->point.y(), 0.0, 1e-3);
	EXPECT_NEAR(hit->normal.y(), 1.f, 1e-4f);
	EXPECT_FALSE(PhysicCommand::raycastInRegion(m_scene, 0, above, {0.f, -1.f, 0.f}, 50.f).has_value());
	EXPECT_FALSE(PhysicCommand::raycastInRegion(m_scene, 99, above, {0.f, -1.f, 0.f}, 50.f).has_value());
}
