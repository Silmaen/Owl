/**
 * @file AssemblyImpostor_test.cpp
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
#include <scene/SceneSerializer.h>
#include <scene/component/components.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>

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

// One frame, then the merges the workers built (the application loop runs them between frames).
void runFrame(scene::Scene& ioScene) {
	ioScene.onUpdateRuntime(makeStep());
	app::Application::get().getTaskScheduler().waitEmptyQueue();
}

auto engineRenderer() -> renderer::Renderer& { return app::Application::get().getRenderer(); }

class AssemblyImpostorTest : public testing::Test {
protected:
	static void SetUpTestSuite() {
		core::Log::init(core::Log::Level::Off);
		s_app = test::makeDummyApp("assemblyImpostor");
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
		engineRenderer().setQuality({});
	}

	void TearDown() override {
		app::Application::get().getEngineContext().getMeshCache().clear();
		engineRenderer().setRenderStack(renderer::RenderStack{});
		engineRenderer().setQuality({});
	}

	// A camera, one assembly of eight cubes next to it and `iFar` identical ones a kilometre away.
	static auto makeScene(const int iFar) -> shared<scene::Scene> {
		auto sc = mkShared<scene::Scene>();
		auto cam = sc->createEntity("Camera");
		cam.getComponent<scene::component::Transform>().transform.translation() = math::vec3{0.f, 0.f, 20.f};
		auto& camera = cam.addComponent<scene::component::Camera>();
		camera.primary = true;
		camera.camera.setPerspective(0.785f, 0.1f, 5000.f);
		for (int index = 0; index <= iFar; ++index) {
			auto root = sc->createEntity("Assembly" + std::to_string(index));
			root.getComponent<scene::component::Transform>().transform.translation() =
					index == 0 ? math::vec3{0.f, 0.f, 0.f}
							   : math::vec3{static_cast<float>(index) * 30.f - 300.f, 0.f, -1000.f};
			root.addComponent<scene::component::AssemblyDrawing>().impostor = true;
			for (int part = 0; part < 8; ++part) {
				auto child = sc->createEntity("Part");
				child.addComponent<scene::component::MeshRenderer>().setMeshPath(cubePath());
				sc->setParent(child, root);
				const int row = part / 4;
				child.getComponent<scene::component::Transform>().transform.translation() =
						math::vec3{static_cast<float>(part % 4) * 1.2f, static_cast<float>(row) * 1.2f, 0.f};
			}
		}
		sc->onViewportResize({320, 180});
		return sc;
	}

	inline static shared<app::Application> s_app;
};

}// namespace

TEST_F(AssemblyImpostorTest, RoundTripsThroughTheSceneFile) {
	const auto sc = mkShared<scene::Scene>();
	auto root = sc->createEntity("Root");
	root.addComponent<scene::component::AssemblyDrawing>().impostor = true;
	const auto yaml = scene::SceneSerializer::serializeEntityToString(root);
	const auto copy = mkShared<scene::Scene>();
	ASSERT_TRUE(scene::SceneSerializer::deserializeEntityFromString(copy, yaml));
	EXPECT_TRUE(copy->findEntityByUUID(root.getUUID()).getComponent<scene::component::AssemblyDrawing>().impostor);
}

TEST_F(AssemblyImpostorTest, FarIdenticalAssembliesShareOneImpostorDraw) {
	const auto sc = makeScene(20);
	sc->onStartRuntime();
	for (int frame = 0; frame < 4; ++frame) runFrame(*sc);
	const auto& stats = sc->getCullingStatistics();
	EXPECT_EQ(stats.impostors, 20u);
	EXPECT_EQ(stats.impostorDraws, 1u);
	// The near assembly stays merged: its parts are drawn, the far ones are not.
	EXPECT_EQ(stats.mergedParts, 8u);
	sc->onEndRuntime();
}

TEST_F(AssemblyImpostorTest, CardsWithDifferentLooksShareOneDraw) {
	const auto sc = makeScene(4);
	float glow = 0.f;
	for (const auto entity: sc->view<scene::component::AssemblyDrawing>()) {
		const auto part = scene::Entity{entity, sc.get()}.getComponent<scene::component::Hierarchy>().childrenIds[0];
		sc->findEntityByUUID(part).addComponent<scene::component::PartLook>().glow = glow;
		glow += 0.2f;
	}
	sc->onStartRuntime();
	for (int frame = 0; frame < 4; ++frame) runFrame(*sc);
	EXPECT_EQ(sc->getCullingStatistics().impostors, 4u);
	// The merge of the near assembly and the cards.
	EXPECT_EQ(engineRenderer().getMesh().getStatistics().instancedBatchCount, 2u);
	sc->onEndRuntime();
}

TEST_F(AssemblyImpostorTest, EachLayerDrawsItsOwnImpostors) {
	renderer::RendererStackConfig config;
	config.entries.push_back({.typeKey = "RendererMesh", .name = "mesh_world", .defaultConfig = {}});
	config.entries.push_back({.typeKey = "RendererMesh", .name = "mesh_fx", .defaultConfig = {}});
	engineRenderer().setRenderStack(renderer::RenderStack::buildFromConfig(config, renderer::EnabledRenderersConfig{}));
	const auto sc = makeScene(4);
	// The near assembly and its parts on `mesh_fx`, so that the layer has a pass.
	scene::Entity near;
	for (const auto entity: sc->view<scene::component::AssemblyDrawing>())
		if (const scene::Entity root{entity, sc.get()}; root.getName() == "Assembly0")
			near = root;
	near.addOrReplaceComponent<scene::component::RendererTag>().rendererName = "mesh_fx";
	for (const auto& child: near.getComponent<scene::component::Hierarchy>().childrenIds)
		sc->findEntityByUUID(child).addOrReplaceComponent<scene::component::RendererTag>().rendererName = "mesh_fx";
	sc->onStartRuntime();
	for (int frame = 0; frame < 4; ++frame) runFrame(*sc);
	EXPECT_EQ(sc->getCullingStatistics().impostors, 4u);
	// The last mesh pass is the one of `mesh_fx`: it draws none of them.
	EXPECT_EQ(sc->getCullingStatistics().impostorDraws, 0u);
	sc->onEndRuntime();
}

TEST_F(AssemblyImpostorTest, TheQualityThresholdTurnsThemOff) {
	auto quality = engineRenderer().getQuality();
	quality.impostorScreenSize = 0.f;
	engineRenderer().setQuality(quality);
	const auto sc = makeScene(5);
	sc->onStartRuntime();
	for (int frame = 0; frame < 4; ++frame) runFrame(*sc);
	EXPECT_EQ(sc->getCullingStatistics().impostors, 0u);
	EXPECT_EQ(sc->getCullingStatistics().mergedParts, 48u);
	sc->onEndRuntime();
}

TEST_F(AssemblyImpostorTest, ImpostorOffKeepsTheMerge) {
	const auto sc = makeScene(5);
	for (const auto entity: sc->view<scene::component::AssemblyDrawing>())
		scene::Entity{entity, sc.get()}.getComponent<scene::component::AssemblyDrawing>().impostor = false;
	sc->onStartRuntime();
	for (int frame = 0; frame < 4; ++frame) runFrame(*sc);
	EXPECT_EQ(sc->getCullingStatistics().impostors, 0u);
	EXPECT_EQ(sc->getCullingStatistics().impostorDraws, 0u);
	sc->onEndRuntime();
}
