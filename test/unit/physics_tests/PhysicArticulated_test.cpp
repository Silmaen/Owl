/**
 * @file PhysicArticulated_test.cpp
 * @author Silmaen
 * @date 09/11/2026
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
#include <cstddef>
#include <cstdint>
#include <filesystem>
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

class PhysicArticulatedTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		OWL_REQUIRE_MODULE(PHYSICS);
	}

	void TearDown() override {
		PhysicCommand::destroy(m_scene);
		core::Log::invalidate();
	}

	auto addBox(const std::string& iName, const math::vec3f& iPosition, const SceneBody::Dimension iDimension,
				const SceneBody::BodyType iType = SceneBody::BodyType::Dynamic) -> Entity {
		auto entity = m_scene.createEntity(iName);
		entity.getComponent<component::Transform>().transform.translation() = iPosition;
		auto& [body] = entity.addComponent<component::PhysicBody>();
		body.type = iType;
		body.dimension = iDimension;
		return entity;
	}

	// A unit box hanging from a static anchor by a distance joint breaking above `iBreakForce`.
	auto hang(const float iBreakForce) -> Entity {
		const auto anchor = addBox("anchor", {0.f, 5.f, 0.f}, SceneBody::Dimension::Plane, SceneBody::BodyType::Static);
		auto weight = addBox("weight", {0.f, 3.f, 0.f}, SceneBody::Dimension::Plane);
		auto& [joint] = weight.addComponent<component::PhysicJoint>();
		joint.type = SceneJoint::Type::Distance;
		joint.connected = anchor.getUUID();
		joint.breakForce = iBreakForce;
		return weight;
	}

	Scene m_scene;
};

}// namespace

TEST_F(PhysicArticulatedTest, aJointBeyondItsBreakForceBreaksAndIsReported) {
	const auto weight = hang(5.f);
	PhysicCommand::init(m_scene);
	runFrames(m_scene, 10);
	EXPECT_EQ(weight.getComponent<component::PhysicJoint>().joint.jointId, 0u);
	const auto breaks = PhysicCommand::takeJointBreaks(m_scene);
	ASSERT_EQ(breaks.size(), 1u);
	EXPECT_EQ(breaks.front().entity, weight.getUUID());
	EXPECT_GT(breaks.front().force, 5.f);
	EXPECT_TRUE(PhysicCommand::takeJointBreaks(m_scene).empty());
	runFrames(m_scene, 30);
	EXPECT_LT(weight.getComponent<component::Transform>().transform.translation().y(), 2.f);
}

TEST_F(PhysicArticulatedTest, aJointWithinItsThresholdsHolds) {
	const auto weight = hang(50.f);
	weight.getComponent<component::PhysicJoint>().joint.breakTorque = 50.f;
	PhysicCommand::init(m_scene);
	runFrames(m_scene, 60);
	EXPECT_NE(weight.getComponent<component::PhysicJoint>().joint.jointId, 0u);
	EXPECT_TRUE(PhysicCommand::takeJointBreaks(m_scene).empty());
	EXPECT_NEAR(weight.getComponent<component::Transform>().transform.translation().y(), 3.f, 0.05f);
}

TEST_F(PhysicArticulatedTest, aForceOffTheCentreTurnsTheBody) {
	m_scene.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	const auto centred = addBox("centred", {0.f, 0.f, 0.f}, SceneBody::Dimension::Space);
	const auto pushed = addBox("pushed", {10.f, 0.f, 0.f}, SceneBody::Dimension::Space);
	const auto spun = addBox("spun", {20.f, 0.f, 0.f}, SceneBody::Dimension::Space);
	PhysicCommand::init(m_scene);
	for (int tick = 0; tick < 10; ++tick) {
		PhysicCommand::addForce(centred, {0.f, 10.f, 0.f});
		PhysicCommand::addForceAtPoint(pushed, {0.f, 10.f, 0.f}, {10.5f, 0.f, 0.f});
		PhysicCommand::addTorque(spun, {0.f, 0.f, 5.f});
		PhysicCommand::step(m_scene);
	}
	EXPECT_GT(PhysicCommand::getVelocity3D(centred).y(), 0.5f);
	EXPECT_NEAR(PhysicCommand::getVelocity3D(pushed).y(), PhysicCommand::getVelocity3D(centred).y(), 1e-4f);
	PhysicCommand::syncSimulatedTransforms(m_scene);
	EXPECT_NEAR(centred.getComponent<component::Transform>().transform.rotation().z(), 0.f, 1e-5f);
	EXPECT_GT(pushed.getComponent<component::Transform>().transform.rotation().z(), 0.01f);
	EXPECT_GT(spun.getComponent<component::Transform>().transform.rotation().z(), 0.01f);
	EXPECT_NEAR(PhysicCommand::getVelocity3D(spun).y(), 0.f, 1e-6f);
}

TEST_F(PhysicArticulatedTest, aPartMergesIntoItsAncestorAndBreaksOff) {
	m_scene.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	const auto hull = addBox("hull", {0.f, 0.f, 0.f}, SceneBody::Dimension::Plane);
	auto wing = addBox("wing", {2.f, 0.f, 0.f}, SceneBody::Dimension::Plane);
	wing.getComponent<component::PhysicBody>().body.part = true;
	m_scene.setParent(wing, hull);
	PhysicCommand::init(m_scene);
	EXPECT_EQ(wing.getComponent<component::PhysicBody>().body.bodyId, 0u);
	EXPECT_EQ(PhysicCommand::getAssemblyRoot(wing), hull.getUUID());
	EXPECT_EQ(PhysicCommand::getAssemblyRoot(hull), core::UUID{0});
	EXPECT_NEAR(PhysicCommand::getMass(hull), 2.f, 1e-3f);
	EXPECT_NEAR(PhysicCommand::getMass(wing), 2.f, 1e-3f);
	EXPECT_NEAR(PhysicCommand::getCenterOfMass(hull).x(), 1.f, 1e-3f);
	// A force on the part pushes the whole assembly at the part: it moves and turns.
	for (int tick = 0; tick < 10; ++tick) {
		PhysicCommand::addForce(wing, {0.f, 20.f, 0.f});
		PhysicCommand::step(m_scene);
	}
	EXPECT_GT(PhysicCommand::getVelocity(hull).y(), 0.5f);
	PhysicCommand::detach(wing);
	EXPECT_FALSE(wing.getComponent<component::PhysicBody>().body.part);
	EXPECT_NE(wing.getComponent<component::PhysicBody>().body.bodyId, 0u);
	EXPECT_EQ(PhysicCommand::getAssemblyRoot(wing), core::UUID{0});
	EXPECT_NEAR(PhysicCommand::getMass(hull), 1.f, 1e-3f);
	EXPECT_NEAR(PhysicCommand::getMass(wing), 1.f, 1e-3f);
	// The part flies on at the speed its point had, faster than the hull's centre since the assembly turns.
	EXPECT_GT(PhysicCommand::getVelocity(wing).y(), PhysicCommand::getVelocity(hull).y());
	EXPECT_TRUE(PhysicCommand::attach(wing));
	EXPECT_EQ(PhysicCommand::getAssemblyRoot(wing), hull.getUUID());
	EXPECT_NEAR(PhysicCommand::getMass(hull), 2.f, 1e-3f);
	EXPECT_TRUE(PhysicCommand::attach(wing));
}

TEST_F(PhysicArticulatedTest, aPartWithoutAncestorBodyKeepsItsOwn) {
	auto loose = addBox("loose", {0.f, 0.f, 0.f}, SceneBody::Dimension::Plane);
	loose.getComponent<component::PhysicBody>().body.part = true;
	PhysicCommand::init(m_scene);
	EXPECT_NE(loose.getComponent<component::PhysicBody>().body.bodyId, 0u);
	EXPECT_FALSE(PhysicCommand::attach(loose));
	EXPECT_FALSE(loose.getComponent<component::PhysicBody>().body.part);
}

TEST_F(PhysicArticulatedTest, removingAPartOrItsRootRebuildsTheAssembly) {
	m_scene.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	const auto hull = addBox("hull", {0.f, 0.f, 0.f}, SceneBody::Dimension::Space);
	auto first = addBox("first", {1.f, 0.f, 0.f}, SceneBody::Dimension::Space);
	auto second = addBox("second", {-1.f, 0.f, 0.f}, SceneBody::Dimension::Space);
	for (auto part: {first, second}) {
		part.getComponent<component::PhysicBody>().body.part = true;
		m_scene.setParent(part, hull);
	}
	PhysicCommand::init(m_scene);
	EXPECT_NEAR(PhysicCommand::getMass(hull), 3.f, 1e-3f);
	first.removeComponent<component::PhysicBody>();
	PhysicCommand::step(m_scene);
	EXPECT_NEAR(PhysicCommand::getMass(hull), 2.f, 1e-3f);
	auto hullCopy = hull;
	hullCopy.removeComponent<component::PhysicBody>();
	PhysicCommand::step(m_scene);
	EXPECT_NE(second.getComponent<component::PhysicBody>().body.bodyId, 0u);
	EXPECT_NEAR(PhysicCommand::getMass(second), 1.f, 1e-3f);
}

TEST_F(PhysicArticulatedTest, aJointOnAPartHoldsTheAssembly) {
	const auto hull = addBox("hull", {0.f, 5.f, 0.f}, SceneBody::Dimension::Plane);
	auto hook = addBox("hook", {1.f, 5.f, 0.f}, SceneBody::Dimension::Plane);
	hook.getComponent<component::PhysicBody>().body.part = true;
	m_scene.setParent(hook, hull);
	hook.addComponent<component::PhysicJoint>().joint.type = SceneJoint::Type::Hinge;
	PhysicCommand::init(m_scene);
	EXPECT_NE(hook.getComponent<component::PhysicJoint>().joint.jointId, 0u);
	runFrames(m_scene, 30);
	// Hung at the hook, the assembly swings under it instead of falling.
	const auto& place = hull.getComponent<component::Transform>().transform.translation();
	EXPECT_NEAR(std::hypot(place.x() - 1.f, place.y() - 5.f), 1.f, 0.05f);
	PhysicCommand::detach(hook);
	EXPECT_NE(hook.getComponent<component::PhysicJoint>().joint.jointId, 0u);
}

TEST_F(PhysicArticulatedTest, solverIterationsAndBreakThresholdsAreSaved) {
	m_scene.getPhysicsSettings().velocitySteps = 30;
	m_scene.getPhysicsSettings().positionSteps = 500;
	auto weight = hang(12.5f);
	weight.getComponent<component::PhysicJoint>().joint.breakTorque = 3.f;
	weight.getComponent<component::PhysicBody>().body.part = true;
	const auto file = std::filesystem::temp_directory_path() / "owl_articulated_test.owl";
	const auto scene = mkShared<Scene>();
	scene->getPhysicsSettings() = m_scene.getPhysicsSettings();
	auto copy = scene->createEntityWithUUID(weight.getUUID(), "weight");
	copy.addComponent<component::PhysicBody>() = weight.getComponent<component::PhysicBody>();
	copy.addComponent<component::PhysicJoint>() = weight.getComponent<component::PhysicJoint>();
	ASSERT_TRUE(SceneSerializer(scene).serialize(file));
	const auto loaded = mkShared<Scene>();
	ASSERT_TRUE(SceneSerializer(loaded).deserialize(file));
	std::filesystem::remove(file);
	EXPECT_EQ(loaded->getPhysicsSettings().velocitySteps, 30u);
	EXPECT_EQ(loaded->getPhysicsSettings().positionSteps, uint32_t{PhysicsSettings::maxSolverIterations});
	const auto entity = loaded->findEntityByUUID(weight.getUUID());
	ASSERT_TRUE(entity);
	EXPECT_FLOAT_EQ(entity.getComponent<component::PhysicJoint>().joint.breakForce, 12.5f);
	EXPECT_FLOAT_EQ(entity.getComponent<component::PhysicJoint>().joint.breakTorque, 3.f);
	EXPECT_TRUE(entity.getComponent<component::PhysicBody>().body.part);
	PhysicCommand::init(m_scene);
	EXPECT_EQ(PhysicCommand::getSettings(m_scene).positionSteps, uint32_t{PhysicsSettings::maxSolverIterations});
}

TEST_F(PhysicArticulatedTest, PartMassChangesTheAssemblyAndKeepsItsVelocity) {
	m_scene.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	const auto hull = addBox("hull", {0.f, 0.f, 0.f}, SceneBody::Dimension::Plane);
	hull.getComponent<component::PhysicBody>().body.density = 100.f;
	auto tank = addBox("tank", {2.f, 0.f, 0.f}, SceneBody::Dimension::Plane);
	tank.getComponent<component::PhysicBody>().body.part = true;
	tank.getComponent<component::PhysicBody>().body.density = 1000.f;
	m_scene.setParent(tank, hull);
	PhysicCommand::init(m_scene);
	EXPECT_NEAR(PhysicCommand::getMass(hull), 1100.f, 1.f);
	EXPECT_GT(PhysicCommand::getCenterOfMass(hull).x(), 1.5f);
	PhysicCommand::setVelocity(hull, {3.f, 1.f});
	EXPECT_TRUE(PhysicCommand::setPartMass(tank, 100.f));
	EXPECT_NEAR(PhysicCommand::getMass(hull), 200.f, 0.5f);
	EXPECT_NEAR(PhysicCommand::getMass(tank), 200.f, 0.5f);
	EXPECT_NEAR(PhysicCommand::getCenterOfMass(hull).x(), 1.f, 0.01f);
	EXPECT_NEAR(PhysicCommand::getVelocity(hull).x(), 3.f, 1e-3f);
	EXPECT_NEAR(PhysicCommand::getVelocity(hull).y(), 1.f, 1e-3f);
	EXPECT_FALSE(PhysicCommand::setPartMass(tank, 0.f));
}

namespace {

// A 3D hull and three parts off its axes, one turned and one a sphere: an assembly with a full inertia matrix.
auto buildAsymmetricAssembly(Scene& ioScene) -> std::vector<Entity> {
	ioScene.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	const auto add = [&ioScene](const std::string& iName, const math::vec3f& iPosition) -> Entity {
		auto entity = ioScene.createEntity(iName);
		entity.getComponent<component::Transform>().transform.translation() = iPosition;
		auto& [body] = entity.addComponent<component::PhysicBody>();
		body.dimension = SceneBody::Dimension::Space;
		return entity;
	};
	const auto hull = add("hull", {0.f, 0.f, 0.f});
	std::vector entities{hull, add("tank", {2.f, 1.f, 0.f}), add("engine", {-1.f, 0.f, 1.5f}),
						 add("panel", {0.5f, -1.f, -1.f})};
	entities[1].getComponent<component::Transform>().transform.rotation() = {0.3f, 0.5f, 0.2f};
	entities[2].getComponent<component::PhysicBody>().body.shape = SceneBody::Shape::Sphere;
	entities[3].getComponent<component::PhysicBody>().body.colliderSize = {2.f, 0.2f, 1.f};
	for (size_t i = 1; i < entities.size(); ++i) {
		entities[i].getComponent<component::PhysicBody>().body.part = true;
		ioScene.setParent(entities[i], hull);
	}
	PhysicCommand::init(ioScene);
	return entities;
}

// The spin a torque gives to the body over one frame, which the inertia sets.
auto spinOf(Scene& ioScene, const Entity& iEntity) -> math::vec3f {
	PhysicCommand::addTorque(iEntity, {3.f, -2.f, 5.f});
	runFrames(ioScene, 1);
	return PhysicCommand::getAngularVelocity3D(iEntity);
}

}// namespace

TEST_F(PhysicArticulatedTest, aPartMassMatchesTheRebuiltAssembly) {
	const auto kept = buildAsymmetricAssembly(m_scene);
	Scene rebuiltScene;
	const auto rebuilt = buildAsymmetricAssembly(rebuiltScene);
	for (const auto* entities: {&kept, &rebuilt}) {
		ASSERT_TRUE(PhysicCommand::setPartMass((*entities)[1], 7.f));
		ASSERT_TRUE(PhysicCommand::setPartMass((*entities)[3], 0.5f));
		ASSERT_TRUE(PhysicCommand::setPartMass((*entities)[0], 3.f));
		ASSERT_TRUE(PhysicCommand::setPartMass((*entities)[1], 4.f));
	}
	// A part leaving and coming back rebuilds every collider with the masses set.
	PhysicCommand::detach(rebuilt[2]);
	ASSERT_TRUE(PhysicCommand::attach(rebuilt[2]));
	const float sphere = PhysicCommand::getMass(rebuilt[0]) - 3.f - 4.f - 0.5f;
	EXPECT_GT(sphere, 0.f);
	EXPECT_NEAR(PhysicCommand::getMass(kept[0]), PhysicCommand::getMass(rebuilt[0]), 1e-4f);
	const auto centre = PhysicCommand::getCenterOfMass(kept[0]);
	const auto expected = PhysicCommand::getCenterOfMass(rebuilt[0]);
	for (size_t i = 0; i < 3; ++i) EXPECT_NEAR(centre[i], expected[i], 1e-4f);
	const auto spin = spinOf(m_scene, kept[0]);
	const auto expectedSpin = spinOf(rebuiltScene, rebuilt[0]);
	EXPECT_GT(std::abs(expectedSpin.x()) + std::abs(expectedSpin.y()) + std::abs(expectedSpin.z()), 1e-3f);
	for (size_t i = 0; i < 3; ++i) EXPECT_NEAR(spin[i], expectedSpin[i], 1e-4f);
	PhysicCommand::destroy(rebuiltScene);
}

TEST_F(PhysicArticulatedTest, aSubtreeDetachesAsOneBody) {
	m_scene.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	const auto hull = addBox("hull", {0.f, 0.f, 0.f}, SceneBody::Dimension::Space);
	auto panel = addBox("panel", {-2.f, 0.f, 0.f}, SceneBody::Dimension::Space);
	auto decoupler = addBox("decoupler", {2.f, 0.f, 0.f}, SceneBody::Dimension::Space);
	auto tank = addBox("tank", {3.f, 0.f, 0.f}, SceneBody::Dimension::Space);
	auto engine = addBox("engine", {4.f, 0.f, 0.f}, SceneBody::Dimension::Space);
	for (auto part: {panel, decoupler, tank, engine}) part.getComponent<component::PhysicBody>().body.part = true;
	m_scene.setParent(panel, hull);
	m_scene.setParent(decoupler, hull);
	m_scene.setParent(tank, decoupler);
	m_scene.setParent(engine, tank);
	PhysicCommand::init(m_scene);
	ASSERT_TRUE(PhysicCommand::setPartMass(tank, 5.f));
	EXPECT_NEAR(PhysicCommand::getMass(hull), 9.f, 1e-3f);
	PhysicCommand::setVelocity3D(hull, {0.f, 2.f, 0.f});
	const float stageMass = 1.f + 5.f + 1.f;
	PhysicCommand::detach(decoupler, {.subtree = true});
	EXPECT_FALSE(decoupler.getComponent<component::PhysicBody>().body.part);
	EXPECT_NE(decoupler.getComponent<component::PhysicBody>().body.bodyId, 0u);
	EXPECT_EQ(PhysicCommand::getAssemblyRoot(decoupler), core::UUID{0});
	EXPECT_EQ(PhysicCommand::getAssemblyRoot(tank), decoupler.getUUID());
	EXPECT_EQ(PhysicCommand::getAssemblyRoot(engine), decoupler.getUUID());
	EXPECT_EQ(PhysicCommand::getAssemblyRoot(panel), hull.getUUID());
	EXPECT_NEAR(PhysicCommand::getMass(decoupler), stageMass, 1e-3f);
	EXPECT_NEAR(PhysicCommand::getMass(engine), stageMass, 1e-3f);
	EXPECT_NEAR(PhysicCommand::getMass(hull), 9.f - stageMass, 1e-3f);
	EXPECT_NEAR(PhysicCommand::getCenterOfMass(decoupler).x(), 3.f, 1e-3f);
	EXPECT_NEAR(PhysicCommand::getCenterOfMass(hull).x(), -1.f, 1e-3f);
	EXPECT_NEAR(PhysicCommand::getVelocity3D(decoupler).y(), 2.f, 1e-3f);
	// A plain detach of a part of the stage leaves the rest of it whole.
	PhysicCommand::detach(engine, {});
	EXPECT_EQ(PhysicCommand::getAssemblyRoot(engine), core::UUID{0});
	EXPECT_NEAR(PhysicCommand::getMass(decoupler), 6.f, 1e-3f);
}

TEST_F(PhysicArticulatedTest, severalPartsDetachInOneCall) {
	m_scene.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	const auto hull = addBox("hull", {0.f, 0.f, 0.f}, SceneBody::Dimension::Space);
	auto panel = addBox("panel", {-2.f, 0.f, 0.f}, SceneBody::Dimension::Space);
	auto antenna = addBox("antenna", {0.f, 2.f, 0.f}, SceneBody::Dimension::Space);
	auto decoupler = addBox("decoupler", {2.f, 0.f, 0.f}, SceneBody::Dimension::Space);
	auto tank = addBox("tank", {3.f, 0.f, 0.f}, SceneBody::Dimension::Space);
	auto engine = addBox("engine", {4.f, 0.f, 0.f}, SceneBody::Dimension::Space);
	for (auto part: {panel, antenna, decoupler, tank, engine})
		part.getComponent<component::PhysicBody>().body.part = true;
	m_scene.setParent(panel, hull);
	m_scene.setParent(antenna, hull);
	m_scene.setParent(decoupler, hull);
	m_scene.setParent(tank, decoupler);
	m_scene.setParent(engine, tank);
	auto lone = addBox("lone", {0.f, -5.f, 0.f}, SceneBody::Dimension::Space);
	PhysicCommand::init(m_scene);
	ASSERT_TRUE(PhysicCommand::setPartMass(tank, 5.f));
	PhysicCommand::setVelocity3D(hull, {0.f, 2.f, 0.f});
	const std::vector<DetachRequest> requests{{.part = panel, .options = {}},
											  {.part = decoupler, .options = {.subtree = true}},
											  {.part = engine, .options = {}},
											  {.part = lone, .options = {}},
											  {.part = Entity{}, .options = {}}};
	PhysicCommand::detach(requests);
	EXPECT_EQ(PhysicCommand::getAssemblyRoot(panel), core::UUID{0});
	EXPECT_EQ(PhysicCommand::getAssemblyRoot(decoupler), core::UUID{0});
	EXPECT_EQ(PhysicCommand::getAssemblyRoot(tank), decoupler.getUUID());
	EXPECT_EQ(PhysicCommand::getAssemblyRoot(engine), core::UUID{0});
	EXPECT_EQ(PhysicCommand::getAssemblyRoot(antenna), hull.getUUID());
	EXPECT_NEAR(PhysicCommand::getMass(hull), 2.f, 1e-3f);
	EXPECT_NEAR(PhysicCommand::getCenterOfMass(hull).y(), 1.f, 1e-3f);
	EXPECT_NEAR(PhysicCommand::getMass(decoupler), 6.f, 1e-3f);
	EXPECT_NEAR(PhysicCommand::getCenterOfMass(decoupler).x(), 17.f / 6.f, 1e-3f);
	EXPECT_NEAR(PhysicCommand::getMass(engine), 1.f, 1e-3f);
	EXPECT_NEAR(PhysicCommand::getMass(panel), 1.f, 1e-3f);
	for (const auto& part: {panel, decoupler, engine}) EXPECT_NEAR(PhysicCommand::getVelocity3D(part).y(), 2.f, 1e-3f);
	EXPECT_NEAR(PhysicCommand::getMass(lone), 1.f, 1e-3f);
	EXPECT_FALSE(lone.getComponent<component::PhysicBody>().body.part);
}
