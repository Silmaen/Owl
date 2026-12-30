/**
 * @file CameraEnabled_test.cpp
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <app/Application.h>
#include <core/Log.h>
#include <core/Timestep.h>
#include <renderer/RenderStack.h>
#include <renderer/Renderer.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/SceneSerializer.h>
#include <scene/component/components.h>
#include <script/EntityHandle.h>
#include <script/ScriptInstance.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <format>
#include <string>
#include <vector>

using namespace owl;

namespace {

class CameraEnabledTest : public testing::Test {
protected:
	static void SetUpTestSuite() {
		core::Log::init(core::Log::Level::Off);
		s_app = mkShared<app::Application>(app::AppParams{.args = nullptr,
														  .frameLogFrequency = 0,
														  .name = "cameraEnabled",
														  .assetsPattern = "",
														  .icon = "",
														  .width = 0,
														  .height = 0,
														  .argCount = 0,
														  .renderer = renderer::gpu::RenderAPI::Type::Null,
														  .hasGui = false,
														  .useDebugging = false,
														  .isDummy = true});
	}

	static void TearDownTestSuite() {
		app::Application::invalidate();
		s_app.reset();
		core::Log::invalidate();
	}

	void SetUp() override {
		renderer::RendererStackConfig config;
		config.entries.push_back({.typeKey = "RendererMesh", .name = "mesh_world", .defaultConfig = {}});
		app::Application::get().getRenderer().setRenderStack(
				renderer::RenderStack::buildFromConfig(config, renderer::EnabledRenderersConfig{}));
	}

	void TearDown() override { app::Application::get().getRenderer().setRenderStack(renderer::RenderStack{}); }

	static auto passes() -> std::vector<std::string> {
		return app::Application::get().getRenderer().getRenderGraph().getCompiledPasses();
	}

	static void renderFrame(const shared<scene::Scene>& iScene) {
		core::Timestep step;
		step.forceUpdate(std::chrono::milliseconds(16));
		iScene->onUpdateRuntime(step, true);
	}

	inline static shared<app::Application> s_app;
};

auto has(const std::vector<std::string>& iPasses, const std::string& iName) -> bool {
	return std::ranges::find(iPasses, iName) != iPasses.end();
}

}// namespace

TEST_F(CameraEnabledTest, aDisabledCameraIsWrittenAndReadBack) {
	const auto sc = mkShared<scene::Scene>();
	auto eye = sc->createEntity("Eye");
	auto& camera = eye.addComponent<scene::component::Camera>();
	EXPECT_EQ(scene::SceneSerializer::serializeComponentToString(eye, "Camera").find("enabled"), std::string::npos);
	camera.enabled = false;
	const auto text = scene::SceneSerializer::serializeComponentToString(eye, "Camera");
	EXPECT_NE(text.find("enabled: false"), std::string::npos);
}

TEST_F(CameraEnabledTest, aScriptSwitchesACameraOff) {
	OWL_REQUIRE_MODULE(SCRIPT);
	const auto sc = mkShared<scene::Scene>();
	auto eye = sc->createEntity("Eye");
	const auto& camera = eye.addComponent<scene::component::Camera>();
	const std::string script = "function on_create()\n"
							   "  off = entity.set_camera_enabled(entity_id, false)\n"
							   "  read = entity.is_camera_enabled(entity_id)\n"
							   "end\n";
	const std::vector<uint8_t> data(script.begin(), script.end());
	const script::ScriptInstance instance;
	instance.setScene(sc.get());
	ASSERT_TRUE(instance.createFromBuffer(data, "camera_enabled_test", static_cast<uint64_t>(eye.getUUID())));
	instance.onCreate();
	EXPECT_TRUE(instance.getPropertyBool("off").value_or(false));
	EXPECT_FALSE(instance.getPropertyBool("read").value_or(true));
	EXPECT_FALSE(camera.enabled);
}

TEST_F(CameraEnabledTest, aDisabledMainCameraDrawsOnlyTheHud) {
	const auto sc = mkShared<scene::Scene>();
	sc->createEntity("Crate").addComponent<scene::component::MeshRenderer>().setMeshPath(
			test::getTestAssetsPath("render_tests") / "meshes" / "textured_cube.glb");
	auto eye = sc->createEntity("Eye");
	eye.addComponent<scene::component::Camera>();
	sc->onViewportResize({320, 180});
	sc->onStartRuntime();
	renderFrame(sc);
	const auto drawn = passes();
	EXPECT_TRUE(has(drawn, "colour encode"));
	EXPECT_FALSE(has(drawn, "HUD over a cleared frame"));
	eye.getComponent<scene::component::Camera>().enabled = false;
	renderFrame(sc);
	const auto hidden = passes();
	EXPECT_TRUE(has(hidden, "HUD over a cleared frame"));
	EXPECT_FALSE(has(hidden, "colour encode"));
	EXPECT_FALSE(has(hidden, "scene clear"));
	EXPECT_TRUE(std::ranges::none_of(
			hidden, [](const std::string& iPass) -> bool { return iPass.find("shadow") != std::string::npos; }));
	sc->onEndRuntime();
}
