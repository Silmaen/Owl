/**
 * @file SceneShadowCache_test.cpp
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "DummyApp.h"
#include "testHelper.h"

#include <app/Application.h>
#include <app/EngineContext.h>
#include <core/Timestep.h>
#include <core/task/Scheduler.h>
#include <renderer/MeshCache.h>
#include <renderer/QualitySettings.h>
#include <renderer/RenderStack.h>
#include <renderer/Renderer.h>
#include <renderer/RendererMesh.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/component/components.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <utility>

using namespace owl;

namespace {

auto cubePath() -> std::filesystem::path {
	return test::getTestAssetsPath("render_tests") / "meshes" / "textured_cube.glb";
}

auto makeStep() -> core::Timestep {
	core::Timestep ts;
	ts.forceUpdate(std::chrono::milliseconds(16));
	return ts;
}

// One frame, then what the workers built (the application loop runs them between frames).
void runFrame(scene::Scene& ioScene) {
	ioScene.onUpdateRuntime(makeStep());
	app::Application::get().getTaskScheduler().waitEmptyQueue();
}

auto engineRenderer() -> renderer::Renderer& { return app::Application::get().getRenderer(); }

class SceneShadowCacheTest : public testing::Test {
protected:
	static void SetUpTestSuite() {
		core::Log::init(core::Log::Level::Off);
		s_app = test::makeDummyApp("sceneShadowCache");
	}

	static void TearDownTestSuite() {
		app::Application::invalidate();
		s_app.reset();
		core::Log::invalidate();
	}

	void SetUp() override {
		app::Application::get().getEngineContext().getMeshCache().clear();
		renderer::RendererStackConfig config;
		config.entries.push_back({.typeKey = "RendererMesh", .name = "mesh_world", .defaultConfig = {}});
		engineRenderer().setRenderStack(
				renderer::RenderStack::buildFromConfig(config, renderer::EnabledRenderersConfig{}));
		// Thirty frames: no map is drawn for its age within a test.
		engineRenderer().setQuality({.shadowCacheFrames = 30});
	}

	void TearDown() override {
		app::Application::get().getEngineContext().getMeshCache().clear();
		engineRenderer().setRenderStack(renderer::RenderStack{});
		engineRenderer().setQuality({});
	}

	// A sun casting four cascades over 200 m.
	static auto makeScene() -> shared<scene::Scene> {
		auto sc = mkShared<scene::Scene>();
		auto cam = sc->createEntity("Camera");
		auto& camera = cam.addComponent<scene::component::Camera>();
		camera.primary = true;
		camera.camera.setPerspective(0.785f, 0.1f, 5000.f);
		auto& light = sc->createEntity("Sun").addComponent<scene::component::Light>();
		light.type = scene::component::Light::Type::Directional;
		light.castShadows = true;
		light.shadowDistance = 200.f;
		light.cascadeCount = 4;
		light.shadowResolution = 2048;
		sc->onViewportResize({320, 180});
		return sc;
	}

	static auto placeOf(scene::Entity iEntity) -> math::vec3& {
		return iEntity.getComponent<scene::component::Transform>().transform.translation();
	}

	static auto addCube(scene::Scene& ioScene, const math::vec3& iPlace) -> scene::Entity {
		auto cube = ioScene.createEntity("Cube");
		cube.addComponent<scene::component::MeshRenderer>().setMeshPath(cubePath());
		placeOf(cube) = iPlace;
		return cube;
	}

	// Far cascades drawn, then composed, over twelve frames, `iMove` run before each, once the first maps are drawn.
	static auto countFar(scene::Scene& ioScene, const std::function<void()>& iMove) -> std::pair<uint32_t, uint32_t> {
		ioScene.onStartRuntime();
		for (int frame = 0; frame < 4; ++frame) {
			iMove();
			runFrame(ioScene);
		}
		uint32_t redraws = 0;
		uint32_t composed = 0;
		for (int frame = 0; frame < 12; ++frame) {
			iMove();
			runFrame(ioScene);
			const auto stats = ioScene.getShadowStatistics();
			EXPECT_EQ(stats.cascadesDrawn + stats.cascadesReused, 4u);
			redraws += stats.cascadesDrawn - 1;
			composed += stats.cascadesComposed;
		}
		ioScene.onEndRuntime();
		return {redraws, composed};
	}

	static auto countFarRedraws(scene::Scene& ioScene, const std::function<void()>& iMove = [] -> void {}) -> uint32_t {
		return countFar(ioScene, iMove).first;
	}

	// A planet of a kilometre with its ground two metres under the eye, turning in five minutes.
	static void addPlanet(scene::Scene& ioScene, const bool iSpinning) {
		auto body = ioScene.createEntity("Body");
		auto& planet = body.addComponent<scene::component::Planet>();
		planet.settings.radius = 1000.0;
		planet.settings.heightScale = 0.f;
		// No planet layer asks for the ground in these scenes.
		EXPECT_TRUE(planet.hasSurface());
		body.addComponent<scene::component::Spin>() = {.enabled = iSpinning, .axis = {0.f, 0.f, 1.f}, .period = 300.0};
		placeOf(body) = {0.f, -1002.f, 0.f};
	}

	inline static shared<app::Application> s_app;
};

}// namespace

TEST_F(SceneShadowCacheTest, AStillWorldKeepsItsFarCascades) {
	const auto sc = makeScene();
	addCube(*sc, {0.f, 0.f, -60.f});
	EXPECT_EQ(countFar(*sc, [] -> void {}), std::pair(0u, 0u));
}

TEST_F(SceneShadowCacheTest, AMovingMeshIsDrawnOverTheKeptMaps) {
	const auto sc = makeScene();
	auto cube = addCube(*sc, {0.f, 0.f, -60.f});
	addCube(*sc, {3.f, 0.f, -60.f});
	const auto [redraws, composed] = countFar(*sc, [&cube] -> void { placeOf(cube).x() += 0.02f; });
	EXPECT_LE(redraws, 2u);
	EXPECT_GE(composed, 12u);
}

TEST_F(SceneShadowCacheTest, AMeshAloneIsDrawnInTheMapsNotOverThem) {
	const auto sc = makeScene();
	auto cube = addCube(*sc, {0.f, 0.f, -60.f});
	const auto [redraws, composed] = countFar(*sc, [&cube] -> void { placeOf(cube).x() += 2.f; });
	EXPECT_GE(redraws, 12u);
	EXPECT_EQ(composed, 0u);
}

TEST_F(SceneShadowCacheTest, ACraftCarryingTheCameraKeepsItsShadowsOnItsOrbit) {
	const auto fly = [](const bool iStation) -> std::pair<uint32_t, uint32_t> {
		const auto sc = makeScene();
		auto craft = addCube(*sc, {0.f, 0.f, 0.f});
		auto wing = addCube(*sc, {2.f, 0.f, -40.f});
		sc->setParent(wing, craft);
		sc->setParent(sc->getPrimaryCamera(), craft);
		if (iStation)
			addCube(*sc, {30.f, 0.f, -80.f});
		return countFar(*sc, [craft] -> void { placeOf(craft).x() += 1.5f; });
	};
	EXPECT_EQ(fly(false), std::pair(0u, 0u));
	// A station standing still beside the craft: the maps stay in the world and the craft is drawn over them.
	EXPECT_GT(fly(true).second, 0u);
}

TEST_F(SceneShadowCacheTest, TheGroundOfASpinningPlanetMovesInTheMapsOfAStillWorld) {
	const auto stand = [](const bool iSpinning, const bool iCube) -> uint32_t {
		const auto sc = makeScene();
		addPlanet(*sc, iSpinning);
		if (iCube)
			addCube(*sc, {0.f, 0.f, -60.f});
		return countFarRedraws(*sc);
	};
	EXPECT_EQ(stand(false, true), 0u);
	// The ground alone: the maps ride it, until the eye, still in the world, leaves the smallest of them.
	EXPECT_LE(stand(true, false), 2u);
	// With a cube that does not turn with it, the ground slides under the cube.
	EXPECT_GT(stand(true, true), 12u);
}
