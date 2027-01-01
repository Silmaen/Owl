/**
 * @file ScatterImpostor_test.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "DummyApp.h"
#include "testHelper.h"

#include <app/Application.h>
#include <app/EngineContext.h>
#include <core/Timestep.h>
#include <core/task/Scheduler.h>
#include <renderer/MeshCache.h>
#include <renderer/RenderStack.h>
#include <renderer/Renderer.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/component/components.h>

#include <chrono>
#include <string>

using namespace owl;

namespace {

auto meshPath(const std::string& iFile) -> std::string {
	return (test::getTestAssetsPath("render_tests") / "meshes" / iFile).generic_string();
}

// One frame, then what the workers built (the application loop runs them between frames).
void runFrame(scene::Scene& ioScene) {
	core::Timestep step;
	step.forceUpdate(std::chrono::milliseconds(16));
	ioScene.onUpdateRuntime(step);
	app::Application::get().getTaskScheduler().waitEmptyQueue();
}

class ScatterImpostorTest : public testing::Test {
protected:
	static void SetUpTestSuite() {
		core::Log::init(core::Log::Level::Off);
		s_app = test::makeDummyApp("scatterImpostor");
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

	void TearDown() override {
		app::Application::get().getEngineContext().getMeshCache().clear();
		app::Application::get().getRenderer().setRenderStack(renderer::RenderStack{});
	}

	inline static shared<app::Application> s_app;
};

}// namespace

TEST_F(ScatterImpostorTest, TheRulesOfAMeshShareOneAtlas) {
	const auto sc = mkShared<scene::Scene>();
	auto cam = sc->createEntity("Camera");
	auto& camera = cam.addComponent<scene::component::Camera>();
	camera.primary = true;
	camera.camera.setPerspective(0.785f, 0.1f, 5000.f);
	auto body = sc->createEntity("Body");
	body.getComponent<scene::component::Transform>().transform.translation() = {0.f, -1002.f, 0.f};
	auto& planet = body.addComponent<scene::component::Planet>();
	planet.settings.radius = 1000.0;
	planet.settings.heightScale = 0.f;
	// No planet layer asks for the ground in this scene.
	EXPECT_TRUE(planet.hasSurface());
	renderer::PlanetScatterRule rule;
	rule.mesh = meshPath("textured_cube.glb");
	rule.density = 0.01f;
	rule.distance = 100.f;
	planet.settings.scatter.push_back(rule);
	sc->onViewportResize({320, 180});
	sc->onStartRuntime();
	for (int frame = 0; frame < 3; ++frame) runFrame(*sc);
	EXPECT_EQ(sc->getCullingStatistics().scatterAtlases, 0u);
	auto& scatter = body.getComponent<scene::component::Planet>().settings.scatter;
	scatter.front().impostorDistance = 30.f;
	rule.seed = 9;
	rule.impostorDistance = 60.f;
	scatter.push_back(rule);
	for (int frame = 0; frame < 3; ++frame) runFrame(*sc);
	EXPECT_EQ(sc->getCullingStatistics().scatterAtlases, 1u);
	rule.mesh = meshPath("scatter_ball.glb");
	scatter.push_back(rule);
	for (int frame = 0; frame < 3; ++frame) runFrame(*sc);
	EXPECT_EQ(sc->getCullingStatistics().scatterAtlases, 2u);
	// Released with the last rule using it.
	scatter.pop_back();
	scatter.front().impostorDistance = 0.f;
	runFrame(*sc);
	EXPECT_EQ(sc->getCullingStatistics().scatterAtlases, 1u);
	scatter.back().impostorDistance = 0.f;
	runFrame(*sc);
	EXPECT_EQ(sc->getCullingStatistics().scatterAtlases, 0u);
	sc->onEndRuntime();
}
