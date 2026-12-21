/**
 * @file Subspace_test.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/SceneSerializer.h>
#include <scene/WorldHash.h>
#include <scene/component/components.h>

#include <chrono>
#include <cstdint>
#include <string>

using namespace owl;
using namespace owl::scene;

namespace {

auto makeFrame() -> core::Timestep {
	core::Timestep ts;
	ts.forceUpdate(std::chrono::microseconds(16'667));
	return ts;
}

class SubspaceTest : public testing::Test {
protected:
	void SetUp() override { core::Log::init(core::Log::Level::Off); }

	void TearDown() override { core::Log::invalidate(); }
};

auto addSpinner(Scene& ioScene, const std::string& iName, const uint32_t iSubspace) -> Entity {
	auto entity = ioScene.createEntity(iName);
	entity.addComponent<component::Subspace>().id = iSubspace;
	entity.addComponent<component::Spin>().period = 1000.0;
	return entity;
}

}// namespace

TEST_F(SubspaceTest, EachSubspaceTicksAtItsRate) {
	Scene scene;
	scene.setSubspaceRate(1, 8.0);
	scene.setSubspaceRate(2, 0.5);
	const auto base = addSpinner(scene, "base", 0);
	const auto fast = addSpinner(scene, "fast", 1);
	const auto slow = addSpinner(scene, "slow", 2);
	scene.onStartRuntime();
	for (int index = 0; index < 60; ++index) scene.onUpdateRuntime(makeFrame(), false);
	const auto baseTicks = static_cast<double>(scene.getSimulationClock().getTotalTickCount());
	EXPECT_GT(baseTicks, 50.0);
	EXPECT_NEAR(static_cast<double>(scene.getSubspaceClock(1).getTotalTickCount()) / baseTicks, 8.0, 0.5);
	EXPECT_NEAR(static_cast<double>(scene.getSubspaceClock(2).getTotalTickCount()) / baseTicks, 0.5, 0.1);
	const auto angle = [](const Entity& iEntity) -> double { return iEntity.getComponent<component::Spin>().angle; };
	EXPECT_NEAR(angle(fast) / angle(base), 8.0, 0.6);
	EXPECT_NEAR(angle(slow) / angle(base), 0.5, 0.1);
}

TEST_F(SubspaceTest, ASceneWithoutSubspacesHasNoSubspaceClock) {
	Scene scene;
	scene.onStartRuntime();
	for (int index = 0; index < 5; ++index) scene.onUpdateRuntime(makeFrame(), false);
	EXPECT_FALSE(scene.usesSubspaces());
	EXPECT_TRUE(scene.getSubspaceIds().empty());
	EXPECT_EQ(computeWorldHash(scene, 0), computeWorldHash(scene));
}

TEST_F(SubspaceTest, AStoppedSubspaceHoldsItsEntities) {
	Scene scene;
	scene.setSubspaceRate(1, 0.0);
	const auto still = addSpinner(scene, "still", 1);
	scene.onStartRuntime();
	for (int index = 0; index < 20; ++index) scene.onUpdateRuntime(makeFrame(), false);
	EXPECT_EQ(scene.getSubspaceClock(1).getTotalTickCount(), 0U);
	EXPECT_EQ(still.getComponent<component::Spin>().angle, 0.0);
}

TEST_F(SubspaceTest, TheHashOfASubspaceIgnoresTheOthers) {
	Scene scene;
	auto first = addSpinner(scene, "first", 1);
	auto second = addSpinner(scene, "second", 2);
	const auto before = computeWorldHash(scene, 1);
	const auto other = computeWorldHash(scene, 2);
	EXPECT_NE(before, other);
	second.getComponent<component::Spin>().angle = 12.0;
	EXPECT_EQ(computeWorldHash(scene, 1), before);
	EXPECT_NE(computeWorldHash(scene, 2), other);
	first.getComponent<component::Spin>().angle = 3.0;
	EXPECT_NE(computeWorldHash(scene, 1), before);
}

TEST_F(SubspaceTest, EntitiesFollowAPlayerThroughATransit) {
	Scene scene;
	auto ship = addSpinner(scene, "ship", 0);
	ship.getComponent<component::Subspace>().player = 7;
	auto other = addSpinner(scene, "other", 0);
	other.getComponent<component::Subspace>().player = 8;
	EXPECT_EQ(scene.beginSubspaceTransit(0, 7), 1U);
	EXPECT_EQ(scene.getSubspaceOf(ship), uint32_t{component::Subspace::transit});
	EXPECT_EQ(scene.getSubspaceOf(other), 0U);
	EXPECT_EQ(scene.endSubspaceTransit(7, 3, 5.0), 1U);
	EXPECT_EQ(scene.getSubspaceOf(ship), 3U);
}

TEST_F(SubspaceTest, TheComponentAndTheRatesSurviveTheScene) {
	const auto scene = mkShared<Scene>();
	auto entity = addSpinner(*scene, "ship", 4);
	entity.getComponent<component::Subspace>().player = 2;
	scene->setSubspaceRate(4, 8.0);
	scene->setSubspaceRate(5, 0.25);
	const auto saved = SceneSerializer(scene).serializeToString();
	const auto loaded = mkShared<Scene>();
	ASSERT_TRUE(SceneSerializer(loaded).deserializeFromBuffer({saved.begin(), saved.end()}));
	const auto ship = loaded->findEntityByUUID(entity.getUUID());
	ASSERT_TRUE(ship);
	EXPECT_EQ(ship.getComponent<component::Subspace>().id, 4U);
	EXPECT_EQ(ship.getComponent<component::Subspace>().player, 2U);
	EXPECT_EQ(loaded->getSubspaceRate(4), 8.0);
	EXPECT_EQ(loaded->getSubspaceRate(5), 0.25);
	EXPECT_EQ(loaded->getSubspaceRate(6), 1.0);
}
