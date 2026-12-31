/**
 * @file IsometricLayerRender_test.cpp
 * @author Silmaen
 * @date 14/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <app/Application.h>
#include <core/Log.h>
#include <core/Timestep.h>
#include <math/linAlgebra.h>
#include <renderer/IsometricObjects.h>
#include <renderer/RenderStack.h>
#include <renderer/Renderer.h>
#include <renderer/Renderer2D.h>
#include <renderer/RendererIsometric.h>
#include <renderer/RendererIsometricLayer.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/component/components.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <string>
#include <utility>

using namespace owl;

namespace {

class IsometricLayerRenderTest : public testing::Test {
protected:
	static void SetUpTestSuite() {
		core::Log::init(core::Log::Level::Off);
		s_app = mkShared<app::Application>(app::AppParams{.args = nullptr,
														  .frameLogFrequency = 0,
														  .name = "isometricLayerRender",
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
		config.entries.push_back({.typeKey = "Renderer2D", .name = "world", .defaultConfig = {}});
		config.entries.push_back({.typeKey = "RendererIsometric", .name = "iso", .defaultConfig = "Zoom: 1"});
		app::Application::get().getRenderer().setRenderStack(
				renderer::RenderStack::buildFromConfig(config, renderer::EnabledRenderersConfig{}));
	}

	void TearDown() override { app::Application::get().getRenderer().setRenderStack(renderer::RenderStack{}); }

	inline static shared<app::Application> s_app;
};

auto makeStep() -> core::Timestep {
	core::Timestep ts;
	ts.forceUpdate(std::chrono::milliseconds(16));
	return ts;
}

void addSprite(scene::Scene& ioScene, const std::string& iName, const math::vec3& iPosition, const float iAlpha,
			   const std::string& iLayer) {
	auto entity = ioScene.createEntity(iName);
	entity.getComponent<scene::component::Transform>().transform.translation() = iPosition;
	entity.addComponent<scene::component::SpriteRenderer>().color = math::vec4{1.f, 1.f, 1.f, iAlpha};
	if (!iLayer.empty())
		entity.addComponent<scene::component::RendererTag>().rendererName = iLayer;
}

auto makeScene() -> shared<scene::Scene> {
	auto sc = mkShared<scene::Scene>();
	auto cam = sc->createEntity("Camera");
	cam.getComponent<scene::component::Transform>().transform.translation() = math::vec3{4.f, 4.f, 5.f};
	auto& camera = cam.addComponent<scene::component::Camera>();
	camera.primary = true;
	// Far enough for the sprites at z = 0, as the 2D scenes of the Engine Demo.
	camera.camera.setOrthographicFarClip(10.f);
	addSprite(*sc, "Flat", {0.f, 0.f, 0.f}, 1.f, "");
	addSprite(*sc, "House", {4.f, 4.f, 0.f}, 1.f, "iso");
	addSprite(*sc, "Smoke", {5.f, 4.f, 1.f}, 0.5f, "iso");
	sc->onViewportResize({640, 360});
	return sc;
}

constexpr auto g_sheet = R"({"zoom": "1x", "buildings": {
  "shed": {"footprint": [2, 1], "slices": [
    {"cell": [0, 0], "rect": [0, 0, 64, 128], "anchor": [32, 128], "box": {"min": [0, 0, 0], "max": [1, 1, 2]}},
    {"cell": [1, 0], "rect": [64, 0, 64, 128], "anchor": [32, 128], "box": {"min": [1, 0, 0], "max": [2, 1, 2]}}]}}})";

auto addObject(scene::Scene& ioScene, const math::vec3& iPosition, const std::string& iBuilding) -> scene::Entity {
	auto entity = ioScene.createEntity("Shed");
	entity.getComponent<scene::component::Transform>().transform.translation() = iPosition;
	auto& object = entity.addComponent<scene::component::IsometricObject>();
	object.building = iBuilding;
	object.atlasPath = "textures/shed.json";
	auto set = renderer::IsometricObjectSet::parse(g_sheet);
	object.atlas = mkShared<renderer::IsometricObjectSet>(std::move(*set));
	object.atlas->setTexture(
			renderer::gpu::Texture2D::create(app::Application::get().getRenderer().getDevice(),
											 renderer::gpu::Texture2D::Specification{.size = {128, 128}}));
	entity.addComponent<scene::component::RendererTag>().rendererName = "iso";
	return entity;
}

}// namespace

TEST_F(IsometricLayerRenderTest, isometricObjectDrawsOneSpritePerSlice) {
	const auto sc = makeScene();
	addObject(*sc, {3.f, 3.f, 0.f}, "shed");
	sc->status = scene::Scene::Status::Playing;
	sc->onRenderRuntime();
	EXPECT_EQ(app::Application::get().getRenderer().getIsometric().getStatistics().spriteCount, 1u + 2u);
}

TEST_F(IsometricLayerRenderTest, isometricObjectWithAnUnknownBuildingOrHiddenIsSkipped) {
	const auto sc = makeScene();
	addObject(*sc, {3.f, 3.f, 0.f}, "castle");
	auto hidden = addObject(*sc, {2.f, 2.f, 0.f}, "shed");
	hidden.addOrReplaceComponent<scene::component::Visibility>().gameVisible = false;
	sc->status = scene::Scene::Status::Playing;
	sc->onRenderRuntime();
	EXPECT_EQ(app::Application::get().getRenderer().getIsometric().getStatistics().spriteCount, 1u);
}

TEST_F(IsometricLayerRenderTest, aCameraCarriedByATurningPlanetIsDrawnFromItsPreciseSpot) {
	scene::Scene sc;
	auto planet = sc.createEntity("Planet");
	planet.addComponent<scene::component::WorldPosition>().position = {0.0, -600'000.0, 0.0};
	auto& spin = planet.addComponent<scene::component::Spin>();
	spin.axis = {0.3f, 0.2f, 1.f};
	sc.syncWorldPositions();
	auto camera = sc.createEntity("Camera");
	camera.addComponent<scene::component::Camera>().primary = true;
	sc.setParent(camera, planet);
	// By the origin of the scene, wherever the tilted pole puts it on the planet.
	const auto site = scene::component::getPlanetFrame(sc, planet).toLocal({0.0, 0.0, 0.0});
	camera.getComponent<scene::component::Transform>().transform.translation() = {
			static_cast<float>(site.x()), static_cast<float>(site.y()), static_cast<float>(site.z())};
	sc.onViewportResize({640, 360});
	sc.status = scene::Scene::Status::Playing;
	double single = 0.0;
	for (int frame = 0; frame < 20; ++frame) {
		spin.angle = 1e-3 * frame;
		planet.getComponent<scene::component::Transform>().transform.rotation() = spin.getEulerAngles();
		sc.onRenderRuntime();
		const auto view = camera.getComponent<scene::component::Camera>().camera.getView();
		const auto eye = math::inverse(view) * math::vec4{0.f, 0.f, 0.f, 1.f};
		const auto place = sc.getEntityWorldPosition(camera);
		const auto world = sc.getWorldTransform(camera).translation();
		for (size_t axis = 0; axis < 3; ++axis) {
			EXPECT_NEAR(static_cast<double>(eye[axis]), place[axis], 2e-3) << frame;
			single = std::max(single, std::abs(static_cast<double>(world[axis]) - place[axis]));
		}
	}
	// The matrix of the scene, in single precision, strays by centimetres so far from the centre.
	EXPECT_GT(single, 1e-2);
}

TEST_F(IsometricLayerRenderTest, selfDrawnLayerNeedsContent) {
	const auto sc = makeScene();
	const auto layer = sc->getSelfDrawnLayer();
	ASSERT_NE(layer, nullptr);
	EXPECT_STREQ(layer->getTypeKey(), "RendererIsometric");

	scene::Scene flat;
	addSprite(flat, "Flat", {0.f, 0.f, 0.f}, 1.f, "");
	EXPECT_EQ(flat.getSelfDrawnLayer(), nullptr);
}

TEST_F(IsometricLayerRenderTest, editorDrawsTheStackLayerByLayer) {
	const auto sc = makeScene();
	renderer::IsometricCamera camera;
	camera.setViewportSize({640, 360});
	camera.setTarget({4.f, 4.f, 0.f});
	sc->onUpdateEditor(makeStep(), camera);
	const auto stats = app::Application::get().getRenderer().getIsometric().getStatistics();
	EXPECT_EQ(stats.spriteCount, 1u);
	EXPECT_EQ(stats.translucentCount, 1u);
	// The 2D pass drew only the untagged sprite: the isometric ones are the layer's own.
	EXPECT_EQ(app::Application::get().getRenderer().get2D().getStats().quadCount, 1u);
}

TEST_F(IsometricLayerRenderTest, runtimeDrawsTheIsometricLayerWithTheSceneCamera) {
	const auto sc = makeScene();
	sc->status = scene::Scene::Status::Playing;
	sc->onRenderRuntime();
	const auto stats = app::Application::get().getRenderer().getIsometric().getStatistics();
	EXPECT_EQ(stats.spriteCount, 1u);
	EXPECT_EQ(stats.translucentCount, 1u);
	EXPECT_EQ(app::Application::get().getRenderer().get2D().getStats().quadCount, 1u);
}

TEST_F(IsometricLayerRenderTest, hiddenSpritesAreSkipped) {
	const auto sc = makeScene();
	for (const auto view = sc->view<scene::component::Tag>(); const auto entity: view) {
		if (view.get<scene::component::Tag>(entity).tag == "Smoke")
			scene::Entity{entity, sc.get()}.addOrReplaceComponent<scene::component::Visibility>().gameVisible = false;
	}
	sc->status = scene::Scene::Status::Playing;
	sc->onRenderRuntime();
	const auto stats = app::Application::get().getRenderer().getIsometric().getStatistics();
	EXPECT_EQ(stats.spriteCount, 1u);
	EXPECT_EQ(stats.translucentCount, 0u);
}
