/**
 * @file EngineContext_test.cpp
 * @author Silmaen
 * @date 08/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <renderer/Renderer.h>

#include <app/EngineContext.h>
#include <core/Log.h>
#include <input/KeyCodes.h>
#include <renderer/RendererVoxel.h>
#include <scene/Scene.h>
#include <scene/ScreenTransition.h>
#include <scene/SettingsManager.h>

#include <chrono>
#include <cstdint>
#include <filesystem>

using namespace owl;

TEST(EngineContext, ContextsAreIndependent) {
	app::EngineContext first;
	app::EngineContext second;
	first.getScreenTransition().start(scene::ScreenTransition::Type::FadeOut, 0.5f);
	first.getSettings().set("lives", int64_t{3});
	EXPECT_TRUE(first.getScreenTransition().isActive());
	EXPECT_FALSE(second.getScreenTransition().isActive());
	EXPECT_TRUE(first.getSettings().has("lives"));
	EXPECT_FALSE(second.getSettings().has("lives"));
	EXPECT_NE(&first.getVoxelMeshCache(), &second.getVoxelMeshCache());
	EXPECT_EQ(first.getRenderer().getVoxel().getStatistics(first.getVoxelMeshCache()).cachedMeshCount, 0u);
}

TEST(EngineContext, SceneWithoutApplicationHasNoneUntilGivenOne) {
	core::Log::init(core::Log::Level::Off);
	const auto scene = mkShared<scene::Scene>();
	EXPECT_EQ(scene->getEngineContext(), nullptr);
	// Without context, a rendered runtime frame skips the transition overlay and the voxel meshes.
	scene->onStartRuntime();
	core::Timestep step;
	step.forceUpdate(std::chrono::milliseconds(16));
	scene->onUpdateRuntime(step, true);
	scene->onEndRuntime();
	app::EngineContext context;
	scene->setEngineContext(&context);
	EXPECT_EQ(scene->getEngineContext(), &context);
	EXPECT_EQ(scene::Scene::copy(scene)->getEngineContext(), &context);
	core::Log::invalidate();
}

namespace {

auto keyHeld(const input::KeyCode iKey) -> input::InputState {
	input::InputState state;
	state.setKey(iKey, true);
	return state;
}

}// namespace

TEST(EngineContext, RebindCapturesTheNextInputAndKeepsItInTheBindingsFile) {
	const auto file = std::filesystem::temp_directory_path() / "owl_engine_context_rebind" / "input_actions.yml";
	std::filesystem::remove_all(file.parent_path());
	std::filesystem::create_directories(file.parent_path());
	{
		app::EngineContext context;
		context.setUserBindingsFile(file);
		ASSERT_FALSE(context.beginRebind("nothing", 0, {}));
		ASSERT_TRUE(context.beginRebind("jump", 0, input::InputState{}));
		EXPECT_TRUE(context.isRebinding());
		EXPECT_FALSE(context.updateRebind(input::InputState{}));
		EXPECT_TRUE(context.updateRebind(keyHeld(input::key::J)));
		EXPECT_FALSE(context.isRebinding());
		EXPECT_EQ(context.getActionMap()->find("jump")->bindings[0].code, input::key::J);
		EXPECT_TRUE(std::filesystem::exists(file));
	}
	app::EngineContext next;
	next.setUserBindingsFile(file);
	EXPECT_EQ(next.getActionMap()->find("jump")->bindings[0].code, input::key::J);
	next.resetBindings();
	EXPECT_NE(next.getActionMap()->find("jump")->bindings[0].code, input::key::J);
	EXPECT_FALSE(std::filesystem::exists(file));
	std::filesystem::remove_all(file.parent_path());
}

TEST(EngineContext, EscapeCancelsARebind) {
	app::EngineContext context;
	ASSERT_TRUE(context.beginRebind("jump", 0, input::InputState{}));
	const auto before = context.getActionMap()->find("jump")->bindings[0].code;
	EXPECT_FALSE(context.updateRebind(keyHeld(input::key::Escape)));
	EXPECT_FALSE(context.isRebinding());
	EXPECT_EQ(context.getActionMap()->find("jump")->bindings[0].code, before);
}

TEST(EngineContext, ProjectMapStaysTheBaseOfTheBindings) {
	app::EngineContext context;
	ASSERT_TRUE(context.beginRebind("jump", 0, input::InputState{}));
	ASSERT_TRUE(context.updateRebind(keyHeld(input::key::J)));
	context.resetBindings();
	EXPECT_NE(context.getActionMap()->find("jump")->bindings[0].code, input::key::J);
}
