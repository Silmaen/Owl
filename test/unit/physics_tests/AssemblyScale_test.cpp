/**
 * @file AssemblyScale_test.cpp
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
#include <scene/component/components.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <format>
#include <string>
#include <vector>

using namespace owl;
using namespace owl::physics;
using namespace owl::scene;

namespace {

constexpr int g_parts = 200;

using Clock = std::chrono::steady_clock;

auto millisecondsSince(const Clock::time_point iStart) -> double {
	return std::chrono::duration<double, std::milli>(Clock::now() - iStart).count();
}

auto addBox(Scene& ioScene, const std::string& iName, const math::vec3f& iPosition, const SceneBody::BodyType iType)
		-> Entity {
	auto entity = ioScene.createEntity(iName);
	entity.getComponent<component::Transform>().transform.translation() = iPosition;
	auto& [body] = entity.addComponent<component::PhysicBody>();
	body.type = iType;
	body.dimension = SceneBody::Dimension::Space;
	body.shape = SceneBody::Shape::Box;
	body.colliderSize = {1.f, 0.5f, 0.5f};
	return entity;
}

auto addWeld(Entity& ioEntity, const Entity& iConnected) -> void {
	auto& joint = ioEntity.addComponent<component::PhysicJoint>().joint;
	joint.type = SceneJoint::Type::Fixed;
	joint.connected = iConnected.getUUID();
	joint.breakForce = 1.e9f;
}

// A beam of boxes, each welded to the previous one by a breakable fixed joint, the first one held by a static anchor.
auto buildChain(Scene& ioScene) -> std::vector<Entity> {
	std::vector<Entity> chain;
	chain.push_back(addBox(ioScene, "anchor", {0.f, 0.f, 0.f}, SceneBody::BodyType::Static));
	for (int i = 1; i <= g_parts; ++i) {
		auto link = addBox(ioScene, "link" + std::to_string(i), {static_cast<float>(i), 0.f, 0.f},
						   SceneBody::BodyType::Dynamic);
		addWeld(link, chain.back());
		chain.push_back(link);
	}
	return chain;
}

// The same beam as one rigid assembly: a root and 199 parts, welded to the static anchor by one breakable joint.
auto buildAssembly(Scene& ioScene) -> std::vector<Entity> {
	std::vector<Entity> beam;
	beam.push_back(addBox(ioScene, "anchor", {0.f, 0.f, 0.f}, SceneBody::BodyType::Static));
	auto root = addBox(ioScene, "root", {1.f, 0.f, 0.f}, SceneBody::BodyType::Dynamic);
	addWeld(root, beam.front());
	beam.push_back(root);
	for (int i = 2; i <= g_parts; ++i) {
		auto part = addBox(ioScene, "part" + std::to_string(i), {static_cast<float>(i), 0.f, 0.f},
						   SceneBody::BodyType::Dynamic);
		part.getComponent<component::PhysicBody>().body.part = true;
		ioScene.setParent(part, root);
		beam.push_back(part);
	}
	return beam;
}

class AssemblyScaleTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		OWL_REQUIRE_MODULE(PHYSICS);
	}

	void TearDown() override { core::Log::invalidate(); }
};

}// namespace

TEST_F(AssemblyScaleTest, DetachingOnePartOfA200PartAssemblyIsCheap) {
	Scene scene;
	scene.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	scene.getPhysicsSettings().interpolate = false;
	auto root = addBox(scene, "root", {0.f, 0.f, 0.f}, SceneBody::BodyType::Dynamic);
	std::vector<Entity> parts;
	for (int i = 1; i < g_parts; ++i) {
		auto part = addBox(scene, "part" + std::to_string(i), {static_cast<float>(i), 0.f, 0.f},
						   SceneBody::BodyType::Dynamic);
		part.getComponent<component::PhysicBody>().body.part = true;
		scene.setParent(part, root);
		parts.push_back(part);
	}
	const auto buildStart = Clock::now();
	PhysicCommand::init(scene);
	const double build = millisecondsSince(buildStart);
	ASSERT_NEAR(PhysicCommand::getMass(root), static_cast<float>(g_parts) * 0.25f, 0.5f);
	double total = 0.0;
	double worst = 0.0;
	constexpr int detaches = 20;
	for (int i = 0; i < detaches; ++i) {
		const auto start = Clock::now();
		PhysicCommand::detach(parts[static_cast<size_t>(i) * 5]);
		const double elapsed = millisecondsSince(start);
		total += elapsed;
		worst = std::max(worst, elapsed);
	}
	std::fputs(std::format("[measure] 200-part assembly: built in {:.2f} ms, detach of one part {:.3f} ms on average, "
						   "{:.3f} ms at most\n",
						   build, total / detaches, worst)
					   .c_str(),
			   stdout);
	// The bound holds for a plain build; a sanitizer, coverage or stack-trace build runs several times slower.
#if !defined(OWL_SANITIZER) && !defined(OWL_COVERAGE) && !defined(OWL_STACKTRACE)
	EXPECT_LT(worst, 50.0);
#endif
	EXPECT_NEAR(PhysicCommand::getMass(root), static_cast<float>(g_parts - detaches) * 0.25f, 0.5f);
	PhysicCommand::destroy(scene);
}

TEST_F(AssemblyScaleTest, ARigidAssemblyDoesNotSagWhereAWeldedBeamDoes) {
	const auto tipSag = [](const bool iAssembly, const uint32_t iVelocitySteps, const uint32_t iPositionSteps,
						   double& oStepMs) -> double {
		Scene scene;
		scene.getPhysicsSettings().interpolate = false;
		scene.getPhysicsSettings().velocitySteps = iVelocitySteps;
		scene.getPhysicsSettings().positionSteps = iPositionSteps;
		const auto beam = iAssembly ? buildAssembly(scene) : buildChain(scene);
		PhysicCommand::init(scene);
		const auto start = Clock::now();
		for (int i = 0; i < 300; ++i) PhysicCommand::step(scene);
		oStepMs = millisecondsSince(start) / 300.0;
		PhysicCommand::writeFrameTransforms(scene);
		// The assembly writes its parts through the hierarchy: the tip is the last part.
		const double sag = -static_cast<double>(scene.getWorldTransform(beam.back()).translation().y());
		PhysicCommand::destroy(scene);
		return sag;
	};
	double chainDefault = 0.0;
	double chainStiff = 0.0;
	double assembly = 0.0;
	const double chainDefaultSag = tipSag(false, 10, 2, chainDefault);
	const double chainStiffSag = tipSag(false, 64, 64, chainStiff);
	const double assemblySag = tipSag(true, 10, 2, assembly);
	std::fputs(
			std::format("[measure] 200 welded bodies, 10 + 2 solver iterations: tip sag {:.3f} m, {:.3f} ms per step\n",
						chainDefaultSag, chainDefault)
					.c_str(),
			stdout);
	std::fputs(std::format(
					   "[measure] 200 welded bodies, 64 + 64 solver iterations: tip sag {:.3f} m, {:.3f} ms per step\n",
					   chainStiffSag, chainStiff)
					   .c_str(),
			   stdout);
	std::fputs(std::format("[measure] one 200-part assembly welded once: tip sag {:.3f} m, {:.3f} ms per step\n",
						   assemblySag, assembly)
					   .c_str(),
			   stdout);
	EXPECT_GT(chainDefaultSag, 1.0);
	EXPECT_LT(assemblySag, chainDefaultSag);
}
