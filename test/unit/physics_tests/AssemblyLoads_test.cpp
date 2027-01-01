/**
 * @file AssemblyLoads_test.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <core/UUID.h>
#include <physics/AssemblyLoads.h>
#include <physics/PhysicCommand.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/component/components.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <tuple>
#include <vector>

using namespace owl;
using namespace owl::physics;
using namespace owl::scene;

namespace {

// A fixed id: the order of the parts, and the bits of the sums, are the same in every run.
auto addBox(Scene& ioScene, const uint64_t iId, const math::vec3f& iPosition) -> Entity {
	auto entity = ioScene.createEntityWithUUID(core::UUID{iId}, "box");
	entity.getComponent<component::Transform>().transform.translation() = iPosition;
	auto& [body] = entity.addComponent<component::PhysicBody>();
	body.type = SceneBody::BodyType::Dynamic;
	body.dimension = SceneBody::Dimension::Space;
	body.density = 100.f;
	return entity;
}

// A hull and two boxes of 100 kg stacked on it, each one linked to the one below.
auto makeStack(Scene& ioScene) -> std::array<Entity, 3> {
	std::array<Entity, 3> stack{addBox(ioScene, 1, {0.f, 0.f, 0.f}), addBox(ioScene, 3, {0.f, 0.f, 0.f}),
								addBox(ioScene, 2, {0.f, 0.f, 0.f})};
	for (size_t index = 1; index < stack.size(); ++index) {
		stack[index].getComponent<component::PhysicBody>().body.part = true;
		ioScene.setParent(stack[index], stack[index - 1]);
		stack[index].getComponent<component::Transform>().transform.translation() = {0.f, 1.f, 0.f};
	}
	return stack;
}

auto addGround(Scene& ioScene) -> Entity {
	auto ground = addBox(ioScene, 4, {0.f, -1.5f, 0.f});
	auto& body = ground.getComponent<component::PhysicBody>().body;
	body.type = SceneBody::BodyType::Static;
	body.colliderSize = {20.f, 2.f, 20.f};
	return ground;
}

auto loadOf(const std::vector<PhysicCommand::PartLoad>& iLoads, const Entity& iPart) -> PhysicCommand::PartLoad {
	for (const auto& load: iLoads)
		if (load.part == iPart)
			return load;
	return {};
}

class AssemblyLoadsTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		OWL_REQUIRE_MODULE(PHYSICS);
	}

	void TearDown() override { core::Log::invalidate(); }
};

}// namespace

TEST(AssemblyLoads, TheThrustGoesThroughTheChain) {
	std::array<LoadNode, 3> nodes{};
	constexpr std::array masses{1.0, 2.0, 3.0};
	for (uint32_t index = 0; index < 3; ++index) {
		nodes[index].parent = index == 0 ? 0 : index - 1;
		nodes[index].mass = masses[index];
		nodes[index].centre = nodes[index].place = {0.0, 2.0 - static_cast<double>(index) - 4.0 / 6.0, 0.0};
	}
	nodes[2].applied.force = {0.0, 60.0, 0.0};
	LoadSolver solver;
	std::vector<LinkLoad> links;
	solver.solve(nodes, {}, links);
	ASSERT_EQ(links.size(), 3u);
	EXPECT_NEAR(links[2].force.y(), -30.0, 1e-9);
	EXPECT_NEAR(links[1].force.y(), -10.0, 1e-9);
	EXPECT_NEAR(links[0].force.norm(), 0.0, 1e-12);
}

TEST(AssemblyLoads, TheSpinPullsOnTheLink) {
	std::array<LoadNode, 2> nodes{};
	nodes[0].mass = 6.0;
	nodes[0].centre = {-1.0, 0.0, 0.0};
	nodes[1].mass = 2.0;
	nodes[1].centre = nodes[1].place = {3.0, 0.0, 0.0};
	LoadSolver solver;
	std::vector<LinkLoad> links;
	solver.solve(nodes, {.angularVelocity = {0.0, 0.0, 2.0}}, links);
	EXPECT_NEAR(links[1].force.x(), -24.0, 1e-9);
	EXPECT_NEAR(links[1].torque.norm(), 0.0, 1e-9);
}

TEST(AssemblyLoads, AForcePastTheLinkBendsIt) {
	std::array<LoadNode, 2> nodes{};
	nodes[0].mass = 1000.0;
	nodes[1].place = {1.0, 0.0, 0.0};
	nodes[1].centre = {2.0, 0.0, 0.0};
	nodes[1].applied = {.force = {0.0, 5.0, 0.0}, .torque = {0.0, 0.0, 10.0}};
	LoadSolver solver;
	std::vector<LinkLoad> links;
	solver.solve(nodes, {.fixedRotation = true}, links);
	EXPECT_NEAR(links[1].force.y(), -5.0, 1e-9);
	EXPECT_NEAR(links[1].torque.z(), -5.0, 1e-9);
}

TEST(AssemblyLoads, TheSupportsShareTheForceAndTheTorque) {
	std::array<LoadNode, 4> nodes{};
	std::array<LoadSupport, 4> supports{};
	for (uint32_t index = 0; index < 4; ++index)
		supports[index] = {.node = index, .arm = {index < 2 ? -1.0 : 1.0, -1.0, index % 2 == 0 ? -1.0 : 1.0}};
	shareSupports(nodes, supports, {.force = {0.0, 100.0, 0.0}, .torque = {0.0, 0.0, 50.0}});
	EXPECT_NEAR(nodes[0].applied.force.y(), 12.5, 1e-2);
	EXPECT_NEAR(nodes[3].applied.force.y(), 37.5, 1e-2);
	// A joint alone holds the torque no force at its point gives.
	nodes = {};
	shareSupports(nodes, std::span{supports}.first(1), {.force = {}, .torque = {0.0, 0.0, 50.0}});
	EXPECT_NEAR(nodes[0].applied.torque.norm(), 0.0, 1e-9);
	supports[0].holdsTorque = true;
	shareSupports(nodes, std::span{supports}.first(1), {.force = {}, .torque = {0.0, 0.0, 50.0}});
	EXPECT_NEAR(nodes[0].applied.torque.z(), 50.0, 1e-9);
}

TEST_F(AssemblyLoadsTest, TheEngineOfTheHullPushesTheStack) {
	Scene scn;
	scn.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	const auto stack = makeStack(scn);
	PhysicCommand::init(scn);
	std::vector<PhysicCommand::PartLoad> loads;
	EXPECT_FALSE(PhysicCommand::readLoads(stack[0], loads));
	ASSERT_EQ(loads.size(), 3u);
	PhysicCommand::addForce(stack[0], {0.f, 3000.f, 0.f});
	PhysicCommand::step(scn);
	ASSERT_TRUE(PhysicCommand::readLoads(stack[2], loads));
	const auto parts = PhysicCommand::getAssemblyParts(stack[0]);
	ASSERT_EQ(loads.size(), parts.size());
	for (size_t index = 0; index < parts.size(); ++index) EXPECT_EQ(loads[index].part, parts[index]);
	EXPECT_NEAR(loadOf(loads, stack[1]).force.y(), 2000.f, 1.f);
	EXPECT_NEAR(loadOf(loads, stack[2]).force.y(), 1000.f, 1.f);
	EXPECT_EQ(loads[loadOf(loads, stack[2]).parent].part, stack[1]);
	EXPECT_NEAR(loads[0].force.norm(), 0.f, 1e-6f);
	// Without the engine, nothing is left.
	PhysicCommand::step(scn);
	ASSERT_TRUE(PhysicCommand::readLoads(stack[0], loads));
	EXPECT_NEAR(loadOf(loads, stack[1]).force.norm(), 0.f, 1e-3f);
	PhysicCommand::destroy(scn);
}

TEST_F(AssemblyLoadsTest, TheForcesOfTheBatchCountPartByPart) {
	Scene scn;
	scn.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	const auto stack = makeStack(scn);
	PhysicCommand::init(scn);
	std::vector<PhysicCommand::PartLoad> loads;
	std::ignore = PhysicCommand::readLoads(stack[0], loads);
	// Every part pushed as much as it weighs: no link carries anything.
	const std::array<math::vec3f, 3> forces{math::vec3f{500.f, 0.f, 0.f}, {500.f, 0.f, 0.f}, {500.f, 0.f, 0.f}};
	PhysicCommand::addAssemblyForces(stack[0], forces, {});
	PhysicCommand::step(scn);
	ASSERT_TRUE(PhysicCommand::readLoads(stack[0], loads));
	for (const auto& load: loads) {
		EXPECT_NEAR(load.force.norm(), 0.f, 1e-1f);
		EXPECT_NEAR(load.torque.norm(), 0.f, 1e-1f);
	}
	PhysicCommand::destroy(scn);
}

TEST_F(AssemblyLoadsTest, TheFallLoadsNothingAndTheGroundCarriesTheStack) {
	Scene scn;
	scn.getPhysicsSettings().gravity = {0.f, -10.f, 0.f};
	auto stack = makeStack(scn);
	stack[0].getComponent<component::Transform>().transform.translation().y() = 0.5f;
	addGround(scn);
	PhysicCommand::init(scn);
	std::vector<PhysicCommand::PartLoad> loads;
	std::ignore = PhysicCommand::readLoads(stack[0], loads);
	PhysicCommand::step(scn);
	ASSERT_TRUE(PhysicCommand::readLoads(stack[0], loads));
	for (const auto& load: loads) EXPECT_NEAR(load.force.norm(), 0.f, 1.f);
	for (int step = 0; step < 150; ++step) {
		std::ignore = PhysicCommand::readLoads(stack[0], loads);
		PhysicCommand::step(scn);
	}
	ASSERT_TRUE(PhysicCommand::readLoads(stack[0], loads));
	EXPECT_NEAR(loadOf(loads, stack[1]).force.y(), 2000.f, 100.f);
	EXPECT_NEAR(loadOf(loads, stack[2]).force.y(), 1000.f, 50.f);
	PhysicCommand::destroy(scn);
}

TEST_F(AssemblyLoadsTest, TheJointOfThePartCarriesWhatHangs) {
	Scene scn;
	scn.getPhysicsSettings().gravity = {0.f, -10.f, 0.f};
	auto stack = makeStack(scn);
	stack[2].addComponent<component::PhysicJoint>().joint.type = SceneJoint::Type::Fixed;
	PhysicCommand::init(scn);
	std::vector<PhysicCommand::PartLoad> loads;
	for (int step = 0; step < 60; ++step) {
		std::ignore = PhysicCommand::readLoads(stack[0], loads);
		PhysicCommand::step(scn);
	}
	ASSERT_TRUE(PhysicCommand::readLoads(stack[0], loads));
	EXPECT_NEAR(loadOf(loads, stack[2]).force.y(), -2000.f, 100.f);
	EXPECT_NEAR(loadOf(loads, stack[1]).force.y(), -1000.f, 50.f);
	PhysicCommand::destroy(scn);
}

TEST_F(AssemblyLoadsTest, TheLoadsAreTheSameForEveryWorkerCount) {
	const auto run = [](const uint32_t iWorkers) -> std::vector<math::vec3f> {
		Scene scn;
		scn.getPhysicsSettings().workerCount = iWorkers;
		auto stack = makeStack(scn);
		auto& transform = stack[0].getComponent<component::Transform>().transform;
		transform.translation().y() = 0.3f;
		transform.rotation() = {0.1f, 0.2f, 0.3f};
		addGround(scn);
		PhysicCommand::init(scn);
		std::vector<math::vec3f> forces;
		std::vector<PhysicCommand::PartLoad> loads;
		for (int step = 0; step < 60; ++step) {
			std::ignore = PhysicCommand::readLoads(stack[0], loads);
			for (const size_t part: {size_t{1}, size_t{2}}) forces.push_back(loadOf(loads, stack[part]).force);
			PhysicCommand::step(scn);
		}
		PhysicCommand::destroy(scn);
		return forces;
	};
	EXPECT_EQ(run(1), run(4));
}
