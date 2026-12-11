/**
 * @file PhysicMultiThread_test.cpp
 * @author Silmaen
 * @date 05/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/task/Scheduler.h>
#include <physics/PhysicCommand.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/component/components.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <thread>
#include <vector>

using namespace owl;
using namespace owl::physics;
using namespace owl::scene;

namespace {

auto makeFrame(const int64_t iMicroseconds) -> core::Timestep {
	core::Timestep ts;
	ts.forceUpdate(std::chrono::microseconds(iMicroseconds));
	return ts;
}

struct RunResult {
	std::vector<math::vec3f> positions;
	uint32_t workers = 0;
	size_t collisions = 0;
};

auto simulatePile(const uint32_t iWorkers, core::task::Scheduler* ipScheduler = nullptr, const int iFrames = 240)
		-> RunResult {
	Scene scene;
	scene.setTaskScheduler(ipScheduler);
	scene.getPhysicsSettings().workerCount = iWorkers;
	auto ground = scene.createEntity("ground");
	ground.getComponent<component::Transform>().transform.scale() = {120.f, 1.f, 1.f};
	ground.addComponent<component::PhysicBody>().body.type = SceneBody::BodyType::Static;
	std::vector<Entity> boxes;
	for (uint32_t i = 0; i < 600; ++i) {
		auto box = scene.createEntity("box");
		const auto column = static_cast<float>(i % 60);
		const uint32_t rowIndex = i / 60;
		const auto row = static_cast<float>(rowIndex);
		box.getComponent<component::Transform>().transform.translation() = {-45.f + 1.5f * column, 2.f + 1.5f * row,
																			0.f};
		box.addComponent<component::PhysicBody>().body.type = SceneBody::BodyType::Dynamic;
		boxes.push_back(box);
	}
	RunResult result;
	PhysicCommand::init(scene);
	result.workers = PhysicCommand::getWorkerCount(scene);
	for (int f = 0; f < iFrames; ++f) {
		PhysicCommand::frame(scene, makeFrame(16'667));
		result.collisions += PhysicCommand::takeCollisionEvents(scene).size();
	}
	PhysicCommand::syncSimulatedTransforms(scene);
	for (const auto& box: boxes)
		result.positions.push_back(box.getComponent<component::Transform>().transform.translation());
	PhysicCommand::destroy(scene);
	return result;
}

}// namespace

TEST(PhysicMultiThread, SolverGivesTheSingleThreadResult) {
	core::Log::init(core::Log::Level::Off);
	const auto mono = simulatePile(1);
	const auto multi = simulatePile(4);
	const auto again = simulatePile(4);
	EXPECT_EQ(mono.workers, 1u);
	EXPECT_EQ(multi.workers, 4u);
	ASSERT_EQ(mono.positions.size(), multi.positions.size());
	// Jolt solves in an order that does not depend on the worker count: the same bits with 1 or 4 workers.
	for (size_t i = 0; i < mono.positions.size(); ++i) {
		EXPECT_EQ(mono.positions[i], multi.positions[i]) << "box " << i;
		EXPECT_EQ(multi.positions[i], again.positions[i]) << "box " << i;
	}
	EXPECT_EQ(mono.collisions, multi.collisions);
	EXPECT_GT(mono.collisions, 0u);
	core::Log::invalidate();
}

TEST(PhysicMultiThread, WorkerCountSettings) {
	core::Log::init(core::Log::Level::Off);
	PhysicsSettings settings;
	EXPECT_EQ(settings.getEffectiveWorkerCount(10), 1u);
	EXPECT_GE(settings.getEffectiveWorkerCount(PhysicsSettings::autoThreadingMinBodies), 1u);
	EXPECT_LE(settings.getEffectiveWorkerCount(PhysicsSettings::autoThreadingMinBodies),
			  uint32_t{PhysicsSettings::maxAutoWorkerCount});
	settings.workerCount = 1;
	EXPECT_EQ(settings.getEffectiveWorkerCount(0), 1u);
	settings.workerCount = 1000;
	EXPECT_EQ(settings.getEffectiveWorkerCount(0), uint32_t{PhysicsSettings::maxWorkerCount});
	EXPECT_EQ(settings.clamped().workerCount, uint32_t{PhysicsSettings::maxWorkerCount});
	Scene scene;
	EXPECT_EQ(PhysicCommand::getWorkerCount(scene), 0u);
	scene.getPhysicsSettings().workerCount = 2;
	PhysicCommand::init(scene);
	EXPECT_EQ(PhysicCommand::getWorkerCount(scene), 2u);
	PhysicCommand::frame(scene, makeFrame(16'667));
	scene.getPhysicsSettings().workerCount = 3;
	PhysicCommand::init(scene);
	EXPECT_EQ(PhysicCommand::getWorkerCount(scene), 3u);
	PhysicCommand::frame(scene, makeFrame(16'667));
	PhysicCommand::destroy(scene);
	core::Log::invalidate();
}

// Above 1 024 bodies a multi-threaded world copies the poses to the entities in parallel: every box, and a child
// body converted to its parent's space in the serial pass, must match the single-threaded copy.
TEST(PhysicMultiThread, ParallelPoseCopyMatchesSerialCopy) {
	core::Log::init(core::Log::Level::Off);
	const auto run = [](const uint32_t iWorkers) -> std::vector<math::vec3f> {
		Scene scene;
		scene.getPhysicsSettings().workerCount = iWorkers;
		auto ground = scene.createEntity("ground");
		ground.getComponent<component::Transform>().transform.scale() = {400.f, 1.f, 1.f};
		ground.addComponent<component::PhysicBody>().body.type = SceneBody::BodyType::Static;
		auto parent = scene.createEntity("parent");
		parent.getComponent<component::Transform>().transform.translation() = {10.f, 0.f, 0.f};
		std::vector<Entity> boxes;
		for (uint32_t i = 0; i < 1200; ++i) {
			auto box = scene.createEntity("box");
			const uint32_t rowIndex = i / 200;
			box.getComponent<component::Transform>().transform.translation() = {
					-150.f + 1.5f * static_cast<float>(i % 200), 2.f + 1.5f * static_cast<float>(rowIndex), 0.f};
			box.addComponent<component::PhysicBody>().body.type = SceneBody::BodyType::Dynamic;
			boxes.push_back(box);
		}
		scene.setParent(boxes.back(), parent);
		PhysicCommand::init(scene);
		for (int f = 0; f < 30; ++f) PhysicCommand::frame(scene, makeFrame(16'667));
		std::vector<math::vec3f> positions;
		positions.reserve(boxes.size());
		for (const auto& box: boxes)
			positions.push_back(box.getComponent<component::Transform>().transform.translation());
		PhysicCommand::destroy(scene);
		return positions;
	};
	const auto mono = run(1);
	const auto multi = run(4);
	ASSERT_EQ(mono.size(), multi.size());
	for (size_t i = 0; i < mono.size(); ++i) { EXPECT_EQ(mono[i], multi[i]) << "box " << i; }
	// The child box (world x near 148.5) is written in its parent's space: minus the parent's 10.
	EXPECT_NEAR(multi.back().x(), 138.5f, 0.5f);
	core::Log::invalidate();
}

TEST(PhysicMultiThread, TheSchedulerWorkersGiveTheSameBits) {
	core::Log::init(core::Log::Level::Off);
	core::task::Scheduler scheduler;
	const auto mono = simulatePile(1);
	const auto shared = simulatePile(4, &scheduler);
	EXPECT_EQ(shared.workers, std::min(4u, std::max(scheduler.getWorkerCount(), 2u)));
	ASSERT_EQ(mono.positions.size(), shared.positions.size());
	for (size_t i = 0; i < mono.positions.size(); ++i) EXPECT_EQ(mono.positions[i], shared.positions[i]) << i;
	EXPECT_EQ(mono.collisions, shared.collisions);
	core::Log::invalidate();
}

TEST(PhysicMultiThread, AStepEndsWhileSchedulerJobsHoldEveryWorker) {
	core::Log::init(core::Log::Level::Off);
	core::task::Scheduler scheduler;
	std::atomic<bool> release{false};
	std::atomic<uint32_t> busy{0};
	const uint32_t slots = std::max(std::thread::hardware_concurrency(), 1u);
	for (uint32_t index = 0; index < slots; ++index)
		scheduler.pushTask(core::task::Task([&] -> void {
			++busy;
			release.wait(false);
		}));
	core::Timestep step;
	step.forceUpdate(std::chrono::milliseconds(16));
	scheduler.frame(step);
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
	while (busy.load() < std::min(slots, scheduler.getWorkerCount()) && std::chrono::steady_clock::now() < deadline)
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	// Every worker waits: the stepping thread runs the whole step, and the world goes without waiting for them.
	const auto start = std::chrono::steady_clock::now();
	const auto result = simulatePile(4, &scheduler, 30);
	EXPECT_EQ(result.positions.size(), 600U);
	// The jobs the workers never started are released after each step: the job storage never fills up.
	EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(10));
	release = true;
	release.notify_all();
	scheduler.waitEmptyQueue();
	core::Log::invalidate();
}
