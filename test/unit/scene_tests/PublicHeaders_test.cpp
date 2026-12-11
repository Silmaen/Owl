/**
 * @file PublicHeaders_test.cpp
 * @author Silmaen
 * @date 10/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <core/Timestep.h>
#include <scene/NetworkHook.h>
#include <scene/Scene.h>
#include <scene/TilemapAsset.h>
#include <scene/ai/BehaviourTreeLibrary.h>
#include <scene/nav/NavDebugDraw.h>

#include <chrono>
#include <cstdint>
#include <string>

using namespace owl;
using namespace owl::scene;

namespace {

/// Counts what a scene tells its network hook.
class CountingHook final : public NetworkHook {
public:
	void onRuntimeStart([[maybe_unused]] Scene& ioScene) override { ++starts; }

	void onFrameBegin([[maybe_unused]] Scene& ioScene, [[maybe_unused]] const core::Timestep& iTimeStep) override {
		++begins;
	}

	void onTick([[maybe_unused]] Scene& ioScene, [[maybe_unused]] uint64_t iTick) override { ++ticks; }

	void onFrameEnd([[maybe_unused]] Scene& ioScene) override { ++ends; }

	int starts = 0;
	int begins = 0;
	int ticks = 0;
	int ends = 0;
};

}// namespace

TEST(NetworkHook, TheSceneCallsEveryHookInPlay) {
	core::Log::init(core::Log::Level::Off);
	const auto hook = mkShared<CountingHook>();
	Scene scene;
	scene.setNetworkHook(hook);
	EXPECT_EQ(scene.getNetworkHook(), hook.get());
	scene.onStartRuntime();
	EXPECT_EQ(hook->starts, 1);
	core::Timestep step;
	step.forceUpdate(std::chrono::milliseconds(50));
	for (int frame = 0; frame < 3; ++frame) scene.onUpdateRuntime(step, false);
	EXPECT_EQ(hook->begins, 3);
	EXPECT_EQ(hook->ends, 3);
	EXPECT_GT(hook->ticks, 0);
	scene.onEndRuntime();
	core::Log::invalidate();
}

TEST(NavDebugDraw, ACellCentreSitsHalfACellIn) {
	TilemapAsset asset;
	asset.resize(4, 4);
	const auto centre = nav::getCellCenter(asset, {10.f, 20.f, 0.f}, 2, 1);
	EXPECT_FLOAT_EQ(centre.x(), 12.5f);
	EXPECT_FLOAT_EQ(centre.y(), 21.5f);
	EXPECT_GT(centre.z(), 0.f);
}

TEST(NavDebugDraw, ASceneWithoutRendererDrawsNothing) {
	core::Log::init(core::Log::Level::Off);
	Scene scene;
	EXPECT_NO_THROW({
		nav::drawNavigationGraph(scene);
		nav::drawNavigationRoutes(scene);
		nav::drawWalkAreas(scene);
		nav::drawNavMeshes(scene);
	});
	core::Log::invalidate();
}

TEST(BehaviourTreeLibrary, ATreeIsLoadedOnceUntilInvalidated) {
	core::Log::init(core::Log::Level::Off);
	ai::BehaviourTreeLibrary library;
	const std::string path = (test::getRootPath() / "engine_demo" / "scripts" / "tavern" / "cellar_rat.owlbt").string();
	const auto first = library.get(path);
	ASSERT_NE(first, nullptr);
	EXPECT_EQ(library.get(path), first);
	EXPECT_EQ(library.getLoadCount(), 1U);
	library.invalidate(path);
	EXPECT_NE(library.get(path), nullptr);
	EXPECT_EQ(library.getLoadCount(), 2U);
	library.clear();
	EXPECT_EQ(library.get(""), nullptr);
	core::Log::invalidate();
}
