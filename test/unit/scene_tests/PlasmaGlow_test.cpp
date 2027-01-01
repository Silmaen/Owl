/**
 * @file PlasmaGlow_test.cpp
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
#include <math/box.h>
#include <math/linAlgebra.h>
#include <math/matrixCreation.h>
#include <renderer/MeshCache.h>
#include <renderer/PlasmaPass.h>
#include <renderer/RenderStack.h>
#include <renderer/Renderer.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/SceneSerializer.h>
#include <scene/component/components.h>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <string>

using namespace owl;

namespace {

void runFrame(scene::Scene& ioScene) {
	core::Timestep ts;
	ts.forceUpdate(std::chrono::milliseconds(16));
	ioScene.onUpdateRuntime(ts);
}

class PlasmaGlowTest : public testing::Test {
protected:
	static void SetUpTestSuite() {
		core::Log::init(core::Log::Level::Off);
		s_app = test::makeDummyApp("plasmaGlow");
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
		m_scene = mkShared<scene::Scene>();
		auto cam = m_scene->createEntity("Camera");
		cam.getComponent<scene::component::Transform>().transform.translation() = math::vec3{0.f, 0.f, 30.f};
		auto& camera = cam.addComponent<scene::component::Camera>();
		camera.primary = true;
		camera.camera.setPerspective(0.785f, 0.1f, 1000.f);
		m_scene->onViewportResize({320, 180});
	}

	void TearDown() override {
		m_scene.reset();
		app::Application::get().getEngineContext().getMeshCache().clear();
		app::Application::get().getRenderer().setRenderStack(renderer::RenderStack{});
	}

	// A cube with a glow driven by the author.
	auto addCraft(const math::vec3& iPlace) -> scene::Entity {
		auto craft = m_scene->createEntity("Craft");
		craft.getComponent<scene::component::Transform>().transform.translation() = iPlace;
		craft.addComponent<scene::component::MeshRenderer>().setMeshPath(test::getTestAssetsPath("render_tests") /
																		 "meshes" / "textured_cube.glb");
		craft.addComponent<scene::component::PlasmaGlow>().automatic = false;
		return craft;
	}

	auto drawnGlows() -> uint32_t {
		runFrame(*m_scene);
		return m_scene->getCullingStatistics().plasmaGlows;
	}

	inline static shared<app::Application> s_app;
	shared<scene::Scene> m_scene;
};

}// namespace

TEST(PlasmaGlow, TheStrengthFollowsTheHeatingOfTheAir) {
	using scene::component::PlasmaGlow;
	PlasmaGlow glow;
	glow.strength = 2.f;
	// Seven kilometres per second in the thin air where a craft from orbit glows the most.
	EXPECT_NEAR(PlasmaGlow::heatingOf(2.e-4, 7000.0), 8.45e5, 1.e4);
	EXPECT_FLOAT_EQ(glow.strengthIn(2.e-4, 7000.0), 2.f);
	EXPECT_FLOAT_EQ(glow.strengthIn(1.2, 300.0), 0.f);
	EXPECT_FLOAT_EQ(glow.strengthIn(0.0, 7000.0), 0.f);
	glow.startHeating = 1.f;
	glow.fullHeating = static_cast<float>(PlasmaGlow::heatingOf(1.0, 1000.0));
	// Half way by ratio: the heating grows with the cube of the speed.
	const double half = 1000.0 / std::pow(static_cast<double>(glow.fullHeating), 1.0 / 6.0);
	EXPECT_NEAR(glow.strengthIn(1.0, half), 1.f, 1e-3f);
	glow.fullHeating = 0.f;
	EXPECT_FLOAT_EQ(glow.strengthIn(1.0, 1000.0), 2.f);
}

TEST(PlasmaGlow, WritesOnlyWhatDiffersFromTheDefaults) {
	const auto sc = mkShared<scene::Scene>();
	auto entity = sc->createEntity("Craft");
	entity.addComponent<scene::component::PlasmaGlow>().look.wakeLength = 3.f;
	const auto yaml = scene::SceneSerializer::serializeEntityToString(entity);
	EXPECT_NE(yaml.find("wakeLength"), std::string::npos);
	for (const auto* key: {"automatic", "strength", "heading", "startHeating", "frontColor", "standoff", "preview"})
		EXPECT_EQ(yaml.find(key), std::string::npos) << key;
}

TEST(PlasmaFlow, TheFrameFollowsTheWindAndTheCraft) {
	const auto flow = [] -> renderer::PlasmaFlow {
		auto placed = renderer::makePlasmaFlow({0.f, 0.f, 5.f}, math::identity<float, 4>());
		placed.place({math::vec3{-2.f, -0.5f, 1.f}, math::vec3{2.f, 0.5f, 7.f}});
		return placed;
	}();
	EXPECT_FLOAT_EQ(flow.along.z(), 1.f);
	EXPECT_NEAR(flow.right * flow.along, 0.f, 1e-6f);
	EXPECT_NEAR(flow.up.y(), 1.f, 1e-6f);
	EXPECT_FLOAT_EQ(flow.size, 1.f);
	EXPECT_FLOAT_EQ(flow.length, 6.f);
	EXPECT_GT(flow.halfWidth, 2.f);
	// The foremost point of the craft is the origin of the flow, whatever the eye the points are relative to.
	const math::vec3 eye{10.f, -3.f, 4.f};
	const math::vec4 front = flow.toFlow(eye) * math::vec4{-10.f, 3.f, -3.f, 1.f};
	EXPECT_NEAR(front.x(), 0.f, 1e-5f);
	EXPECT_NEAR(front.y(), 0.f, 1e-5f);
	EXPECT_NEAR(front.z(), 0.f, 1e-5f);
	// The wind sees the near end of the craft first: near 1, far 0.
	const auto camera = flow.getCamera();
	const math::vec4 nose = camera.getViewProjection() * math::vec4{0.f, 0.f, 1.f, 1.f};
	const math::vec4 rear = camera.getViewProjection() * math::vec4{0.f, 0.f, 7.f, 1.f};
	EXPECT_GT(nose.z(), 0.95f);
	EXPECT_LT(nose.z(), 1.f);
	EXPECT_LT(rear.z(), 0.05f);
	EXPECT_GT(rear.z(), 0.f);
	// A wind along the up axis of the craft still gives two axes across it.
	const auto falling = renderer::makePlasmaFlow({0.f, 1.f, 0.f}, math::identity<float, 4>());
	EXPECT_NEAR(falling.right.norm(), 1.f, 1e-6f);
	EXPECT_NEAR(falling.up.norm(), 1.f, 1e-6f);
}

TEST(PlasmaFlow, ABoxCoversARectangleOfTheScreen) {
	const auto view = math::orthoReversedZ(-10.f, 10.f, -10.f, 10.f, 0.f, 10.f);
	const auto cover = renderer::coverOfBox(view, {math::vec3{-5.f, 0.f, -2.f}, math::vec3{5.f, 20.f, -1.f}});
	ASSERT_TRUE(cover.has_value());
	EXPECT_NEAR(cover->x(), -0.5f, 1e-6f);
	EXPECT_NEAR(cover->y(), 0.f, 1e-6f);
	EXPECT_NEAR(cover->z(), 0.5f, 1e-6f);
	EXPECT_NEAR(cover->w(), 1.f, 1e-6f);
	EXPECT_FALSE(renderer::coverOfBox(view, {math::vec3{11.f, 0.f, -2.f}, math::vec3{12.f, 1.f, -1.f}}).has_value());
}

TEST_F(PlasmaGlowTest, OnlyTheGlowsThatShowTheMostAreDrawn) {
	EXPECT_EQ(drawnGlows(), 0u);
	auto first = addCraft({0.f, 0.f, 0.f});
	EXPECT_EQ(drawnGlows(), 1u);
	auto& glow = first.getComponent<scene::component::PlasmaGlow>();
	glow.strength = 0.f;
	EXPECT_EQ(drawnGlows(), 0u);
	glow.strength = 1.f;
	glow.enabled = false;
	EXPECT_EQ(drawnGlows(), 0u);
	glow.enabled = true;
	// Behind the camera, nothing shows.
	addCraft({0.f, 0.f, 300.f});
	EXPECT_EQ(drawnGlows(), 1u);
	for (int index = 0; index < 6; ++index) addCraft({static_cast<float>(index) * 2.f - 6.f, 3.f, 0.f});
	EXPECT_EQ(drawnGlows(), renderer::g_maxPlasmas);
}

TEST_F(PlasmaGlowTest, AnAutomaticGlowNeedsHotAir) {
	OWL_REQUIRE_MODULE(PHYSICS);
	auto craft = addCraft({0.f, 0.f, 0.f});
	craft.getComponent<scene::component::PlasmaGlow>().automatic = true;
	EXPECT_EQ(drawnGlows(), 0u);
	auto world = m_scene->createEntity("World");
	world.addComponent<scene::component::WorldPosition>().position = {0.0, -100'000.0, 0.0};
	auto& source = world.addComponent<scene::component::GravitySource>();
	source.strength = 0.f;
	source.radius = 100'000.f;
	auto& air = world.addComponent<scene::component::Atmosphere>();
	air.height = 50'000.f;
	EXPECT_EQ(drawnGlows(), 0u);
	// A craft at rest in a wind as fast as a reentry.
	air.wind = {3000.f, 0.f, 0.f};
	air.windAloft = air.wind;
	// While the scene is edited, it shows in the preview only.
	EXPECT_EQ(drawnGlows(), 0u);
	auto& glow = craft.getComponent<scene::component::PlasmaGlow>();
	glow.preview = true;
	EXPECT_EQ(drawnGlows(), 1u);
	glow.preview = false;
	m_scene->onStartRuntime();
	EXPECT_EQ(drawnGlows(), 1u);
	world.getComponent<scene::component::Atmosphere>().wind = {0.f, 0.f, 0.f};
	world.getComponent<scene::component::Atmosphere>().windAloft = {0.f, 0.f, 0.f};
	EXPECT_EQ(drawnGlows(), 0u);
	m_scene->onEndRuntime();
}
