/**
 * @file LuaPreview_test.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <app/Application.h>
#include <app/EngineContext.h>
#include <core/Log.h>
#include <renderer/gpu/RenderAPI.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/ScenePreview.h>
#include <scene/component/components.h>
#include <script/ScriptInstance.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <variant>
#include <vector>

using namespace owl;

namespace {

class LuaPreviewTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		mp_app = mkShared<app::Application>(app::AppParams{.args = nullptr,
														   .frameLogFrequency = 0,
														   .name = "LuaPreview",
														   .assetsPattern = "",
														   .icon = "",
														   .width = 0,
														   .height = 0,
														   .argCount = 0,
														   .renderer = renderer::gpu::RenderAPI::Type::Null,
														   .hasGui = false,
														   .useDebugging = false,
														   .isDummy = true});
		m_scene = mkShared<scene::Scene>();
		m_scene->setEngineContext(&app::Application::get().getEngineContext());
	}

	void TearDown() override {
		m_scene.reset();
		app::Application::invalidate();
		mp_app.reset();
		core::Log::invalidate();
	}

	void run(const std::string& iSource) const {
		const script::ScriptInstance instance;
		instance.setScene(m_scene.get());
		const std::vector<uint8_t> data{iSource.begin(), iSource.end()};
		ASSERT_TRUE(instance.createFromBuffer(data, "lua_preview", 1));
		instance.onCreate();
	}

	[[nodiscard]] auto getBool(const std::string& iKey) const -> bool {
		const auto value = m_scene->getGameState().get(iKey);
		return value && std::get<bool>(*value);
	}

	shared<app::Application> mp_app;
	shared<scene::Scene> m_scene;
};

}// namespace

TEST_F(LuaPreviewTest, AScriptDrawsAndRemovesAPreview) {
	const auto cube = (test::getTestAssetsPath("render_tests") / "meshes" / "textured_cube.glb").generic_string();
	run("function on_create()\n"
		"  gamestate.set('drawn', scene.render_preview('cube', '" +
		cube +
		"', 40, 24, -0.2, 1.0))\n"
		"  gamestate.set('has', scene.has_preview('cube'))\n"
		"  gamestate.set('again', scene.render_preview('cube', '" +
		cube +
		"', 40, 24, -0.2, 2.0))\n"
		"  gamestate.set('missing', scene.render_preview('nothing', 'meshes/nowhere.glb'))\n"
		"  gamestate.set('removed', scene.remove_preview('cube'))\n"
		"  gamestate.set('gone', not scene.has_preview('cube'))\n"
		"  gamestate.set('removed_again', scene.remove_preview('cube'))\n"
		"end\n");
	EXPECT_TRUE(getBool("drawn"));
	EXPECT_TRUE(getBool("has"));
	EXPECT_TRUE(getBool("again"));
	EXPECT_FALSE(getBool("missing"));
	EXPECT_TRUE(getBool("removed"));
	EXPECT_TRUE(getBool("gone"));
	EXPECT_FALSE(getBool("removed_again"));
}

TEST_F(LuaPreviewTest, AScriptShowsAMeshInAnImage) {
	auto widget = m_scene->createEntity("Thumb");
	widget.addComponent<scene::component::UiImage>();
	const auto cube = (test::getTestAssetsPath("render_tests") / "meshes" / "textured_cube.glb").generic_string();
	run("function on_create()\n"
		"  local image = scene.find_entity('Thumb')\n"
		"  local target = ui.set_image_preview(image, '" +
		cube +
		"', -0.3, 0.8)\n"
		"  gamestate.set('target', target)\n"
		"  gamestate.set('shown', scene.has_preview(target))\n"
		"  gamestate.set('stopped', ui.set_image_preview(image, '') == nil)\n"
		"end\n");
	const auto target = std::get<std::string>(*m_scene->getGameState().get("target"));
	EXPECT_EQ(widget.getComponent<scene::component::UiImage>().renderTarget, target);
	EXPECT_TRUE(getBool("shown"));
	EXPECT_TRUE(getBool("stopped"));
	EXPECT_FALSE(scene::hasPreview(*m_scene, target));
}
