/**
 * @file SaveAsync_test.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <core/Timestep.h>
#include <core/task/Scheduler.h>
#include <physics/PhysicCommand.h>
#include <scene/Entity.h>
#include <scene/SaveManager.h>
#include <scene/Scene.h>
#include <scene/component/components.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <string>
#include <tuple>

using namespace owl;
using namespace owl::scene;

namespace {

// Scene with `iCount` entities: a save of it has the same bytes each time, apart from its timestamp.
auto sceneWith(const uint32_t iCount) -> shared<Scene> {
	auto scene = mkShared<Scene>();
	for (uint32_t i = 0; i < iCount; ++i) std::ignore = scene->createEntity(std::format("Entity{}", i));
	return scene;
}

// The text of a slot file without its timestamp line, the only field that changes between two saves.
auto slotText(const uint32_t iSlot) -> std::string {
	std::ifstream file(SaveManager::getSaveDirectory() / std::format("save_{}.owl_save", iSlot), std::ios::binary);
	std::string text{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
	const auto begin = text.find("timestamp:");
	const auto end = begin == std::string::npos ? std::string::npos : text.find('\n', begin);
	if (end != std::string::npos)
		text.erase(begin, end - begin);
	return text;
}

struct SaveAsyncFixture : testing::Test {
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		SaveManager::setGameName("OwlSaveAsyncTest");
		clearSlots();
	}
	void TearDown() override {
		clearSlots();
		SaveManager::setGameName("");
		core::Log::invalidate();
	}
	static void clearSlots() {
		for (const uint32_t slot: {1U, 2U, 5U, 6U, 9U}) {
			SaveManager::waitWrites(slot);
			SaveManager::deleteSave(slot);
		}
	}
};

}// namespace

TEST_F(SaveAsyncFixture, WithoutSchedulerTheFileIsWrittenBeforeReturning) {
	const auto scene = sceneWith(3);
	ASSERT_TRUE(SaveManager::save(1, scene, "level.owl"));
	ASSERT_TRUE(SaveManager::saveAsync(2, scene, "level.owl", nullptr));
	EXPECT_EQ(SaveManager::getWriteState(2), SaveManager::WriteState::Written);
	EXPECT_FALSE(slotText(1).empty());
	EXPECT_EQ(slotText(2), slotText(1));
}

TEST_F(SaveAsyncFixture, WorkerWritesTheSameBytesAsTheSynchronousSave) {
	core::task::Scheduler scheduler;
	const core::Timestep timestep;
	const auto scene = sceneWith(3);
	ASSERT_TRUE(SaveManager::save(1, scene, "level.owl"));
	ASSERT_TRUE(SaveManager::saveAsync(2, scene, "level.owl", &scheduler));
	// Nothing is written before a worker runs the write.
	EXPECT_EQ(SaveManager::getWriteState(2), SaveManager::WriteState::Pending);
	scheduler.frame(timestep);
	scheduler.waitRunning();
	EXPECT_EQ(SaveManager::getWriteState(2), SaveManager::WriteState::Written);
	EXPECT_EQ(slotText(2), slotText(1));
}

TEST_F(SaveAsyncFixture, TwoSavesOfOneSlotKeepTheirOrder) {
	core::task::Scheduler scheduler;
	const core::Timestep timestep;
	ASSERT_TRUE(SaveManager::saveAsync(5, sceneWith(1), "first.owl", &scheduler));
	ASSERT_TRUE(SaveManager::saveAsync(5, sceneWith(2), "second.owl", &scheduler));
	scheduler.frame(timestep);
	scheduler.waitRunning();
	EXPECT_EQ(SaveManager::getScenePath(5), "second.owl");
	EXPECT_EQ(SaveManager::getWriteState(5), SaveManager::WriteState::Written);
}

TEST_F(SaveAsyncFixture, LoadWaitsForTheWriteOfItsSlot) {
	core::task::Scheduler scheduler;
	ASSERT_TRUE(SaveManager::saveAsync(6, sceneWith(2), "level.owl", &scheduler));
	// The write has not started: the load writes it first, so it reads the whole file.
	const auto result = SaveManager::load(6, mkShared<Scene>());
	EXPECT_TRUE(result.success);
	EXPECT_FALSE(result.fromBackup);
	EXPECT_EQ(SaveManager::getWriteState(6), SaveManager::WriteState::Written);
}

TEST_F(SaveAsyncFixture, FailedWriteIsReported) {
	// A directory where the slot file should be: the atomic rename cannot replace it.
	std::filesystem::create_directories(SaveManager::getSaveDirectory() / "save_9.owl_save");
	const auto scene = sceneWith(1);
	EXPECT_TRUE(SaveManager::saveAsync(9, scene, "", nullptr));
	EXPECT_EQ(SaveManager::getWriteState(9), SaveManager::WriteState::Failed);
	EXPECT_NE(SaveManager::getWriteError(9).find("slot 9"), std::string::npos);
	EXPECT_FALSE(SaveManager::save(9, scene, ""));
	EXPECT_EQ(SaveManager::getWriteState(9), SaveManager::WriteState::Failed);
}

TEST_F(SaveAsyncFixture, LargeSceneWritesTheSameBytesWithAndWithoutScheduler) {
	core::task::Scheduler scheduler;
	const core::Timestep timestep;
	const auto scene = sceneWith(200);
	// The velocities of the bodies are written after the scene.
	for (size_t rank = 0; auto entity: scene->getAllEntities()) {
		if (rank++ % 20 == 0)
			entity.addComponent<component::PhysicBody>();
		else
			entity.addComponent<component::SpriteRenderer>();
	}
	physics::PhysicCommand::init(*scene);
	scene->setTaskScheduler(nullptr);
	ASSERT_TRUE(SaveManager::save(1, scene, "level.owl"));
	const auto expected = slotText(1);
	ASSERT_NE(expected.find("Entity199"), std::string::npos);
	EXPECT_EQ(expected.contains("PhysicsSnapshots"), physics::PhysicCommand::isInitialized(*scene));
	ASSERT_TRUE(SaveManager::saveAsync(2, scene, "level.owl", &scheduler));
	scheduler.frame(timestep);
	scheduler.waitRunning();
	EXPECT_EQ(slotText(2), expected);
	scene->setTaskScheduler(&scheduler);
	ASSERT_TRUE(SaveManager::save(5, scene, "level.owl"));
	EXPECT_EQ(slotText(5), expected);
	scene->setTaskScheduler(nullptr);
}
