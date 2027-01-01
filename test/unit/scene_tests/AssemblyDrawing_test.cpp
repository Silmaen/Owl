/**
 * @file AssemblyDrawing_test.cpp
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
#include <data/geometry/MeshLoader.h>
#include <physics/PhysicCommand.h>
#include <renderer/MeshCache.h>
#include <renderer/RenderStack.h>
#include <renderer/Renderer.h>
#include <renderer/RendererMesh.h>
#include <scene/ComponentRegistry.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/SceneSerializer.h>
#include <scene/component/components.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

using namespace owl;

namespace {

auto cubePath() -> std::filesystem::path {
	return test::getTestAssetsPath("render_tests") / "meshes" / "textured_cube.glb";
}

auto cubeParts() -> uint32_t {
	return static_cast<uint32_t>(data::geometry::MeshLoader::loadMesh(cubePath()).submeshes.size());
}

auto meshStats() -> renderer::RendererMesh::Statistics {
	return app::Application::get().getRenderer().getMesh().getStatistics();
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

class AssemblyDrawingTest : public testing::Test {
protected:
	static void SetUpTestSuite() {
		core::Log::init(core::Log::Level::Off);
		s_app = test::makeDummyApp("assemblyDrawing");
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
		app::Application::get().getRenderer().setRenderStack(
				renderer::RenderStack::buildFromConfig(config, renderer::EnabledRenderersConfig{}));
	}

	void TearDown() override {
		app::Application::get().getEngineContext().getMeshCache().clear();
		app::Application::get().getRenderer().setRenderStack(renderer::RenderStack{});
	}

	// A camera looking at a root and twenty cube parts, two of them tinted red.
	auto makeScene(const bool iMerged) -> shared<scene::Scene> {
		m_parts.clear();
		auto sc = mkShared<scene::Scene>();
		auto cam = sc->createEntity("Camera");
		cam.getComponent<scene::component::Transform>().transform.translation() = math::vec3{0.f, 0.f, 30.f};
		auto& camera = cam.addComponent<scene::component::Camera>();
		camera.primary = true;
		camera.camera.setPerspective(0.785f, 0.1f, 1000.f);
		auto root = sc->createEntity("Assembly");
		m_root = root;
		if (iMerged)
			root.addComponent<scene::component::AssemblyDrawing>();
		for (int index = 0; index < 20; ++index) {
			auto part = sc->createEntity("Part" + std::to_string(index));
			auto& mesh = part.addComponent<scene::component::MeshRenderer>();
			mesh.setMeshPath(cubePath());
			if (index < 2)
				mesh.color = {1.f, 0.f, 0.f, 1.f};
			sc->setParent(part, root);
			m_parts.push_back(part);
			const int row = index / 5;
			part.getComponent<scene::component::Transform>().transform.translation() =
					math::vec3{static_cast<float>(index % 5) * 1.5f - 3.f, static_cast<float>(row) * 1.5f, 0.f};
		}
		sc->onViewportResize({320, 180});
		return sc;
	}

	// The root becomes a 3D body and its cubes parts of it.
	void makeRigid() {
		const auto addBody = [](scene::Entity& ioEntity, const bool iPart) -> void {
			auto& [body] = ioEntity.addComponent<scene::component::PhysicBody>();
			body.type = scene::SceneBody::BodyType::Dynamic;
			body.dimension = scene::SceneBody::Dimension::Space;
			body.part = iPart;
		};
		addBody(m_root, false);
		for (auto& part: m_parts) addBody(part, true);
	}

	inline static shared<app::Application> s_app;
	scene::Entity m_root;
	std::vector<scene::Entity> m_parts;
};

}// namespace

TEST_F(AssemblyDrawingTest, RoundTripsThroughTheSceneFile) {
	const auto sc = mkShared<scene::Scene>();
	auto root = sc->createEntity("Root");
	root.addComponent<scene::component::AssemblyDrawing>().merge = false;
	const auto yaml = scene::SceneSerializer::serializeEntityToString(root);
	EXPECT_NE(yaml.find("AssemblyDrawing"), std::string::npos);
	const auto copy = mkShared<scene::Scene>();
	ASSERT_TRUE(scene::SceneSerializer::deserializeEntityFromString(copy, yaml));
	const auto restored = copy->findEntityByUUID(root.getUUID());
	ASSERT_TRUE(restored.hasComponent<scene::component::AssemblyDrawing>());
	EXPECT_FALSE(restored.getComponent<scene::component::AssemblyDrawing>().merge);
	const auto* desc = scene::ComponentRegistry::find("AssemblyDrawing");
	ASSERT_NE(desc, nullptr);
	EXPECT_TRUE(desc->optional);
}

TEST_F(AssemblyDrawingTest, MergesTheStaticPartsIntoOneDrawPerMaterialAndTint) {
	const auto separate = makeScene(false);
	separate->onStartRuntime();
	runFrame(*separate);
	EXPECT_EQ(meshStats().opaqueDrawCount, 20 * cubeParts());
	EXPECT_EQ(separate->getCullingStatistics().mergedParts, 0u);
	separate->onEndRuntime();

	const auto merged = makeScene(true);
	merged->onStartRuntime();
	runFrame(*merged);
	runFrame(*merged);
	const auto& stats = merged->getCullingStatistics();
	EXPECT_EQ(stats.mergedParts, 20u);
	// One batch per material and per tint: the submeshes of the cube share their material, twice (white, red).
	EXPECT_EQ(stats.mergedDraws, 2u);
	EXPECT_EQ(meshStats().opaqueDrawCount, 2u);
	merged->onEndRuntime();
}

TEST_F(AssemblyDrawingTest, APartThatMovesIsDrawnOnItsOwn) {
	const auto sc = makeScene(true);
	sc->onStartRuntime();
	runFrame(*sc);
	runFrame(*sc);
	ASSERT_EQ(sc->getCullingStatistics().mergedParts, 20u);
	auto servo = m_parts[7];
	servo.getComponent<scene::component::Transform>().transform.rotation() = math::vec3{0.f, 0.5f, 0.f};
	runFrame(*sc);
	runFrame(*sc);
	EXPECT_EQ(sc->getCullingStatistics().mergedParts, 19u);
	EXPECT_EQ(meshStats().opaqueDrawCount, 2u + cubeParts());
	// It keeps turning without merging the assembly again.
	servo.getComponent<scene::component::Transform>().transform.rotation() = math::vec3{0.f, 1.f, 0.f};
	runFrame(*sc);
	EXPECT_EQ(sc->getCullingStatistics().mergedParts, 19u);
	sc->onEndRuntime();
}

TEST_F(AssemblyDrawingTest, ARemovedOrHiddenPartLeavesTheMerge) {
	const auto sc = makeScene(true);
	sc->onStartRuntime();
	runFrame(*sc);
	runFrame(*sc);
	ASSERT_EQ(sc->getCullingStatistics().mergedParts, 20u);
	sc->destroyEntity(m_parts[3]);
	runFrame(*sc);
	runFrame(*sc);
	EXPECT_EQ(sc->getCullingStatistics().mergedParts, 19u);
	sc->setVisible(m_parts[4], false, false);
	runFrame(*sc);
	runFrame(*sc);
	EXPECT_EQ(sc->getCullingStatistics().mergedParts, 18u);
	EXPECT_EQ(meshStats().opaqueDrawCount, 2u);
	sc->onEndRuntime();
}

TEST_F(AssemblyDrawingTest, MergeOffDrawsEveryPart) {
	const auto sc = makeScene(true);
	m_root.getComponent<scene::component::AssemblyDrawing>().merge = false;
	sc->onStartRuntime();
	runFrame(*sc);
	EXPECT_EQ(sc->getCullingStatistics().mergedParts, 0u);
	EXPECT_EQ(meshStats().opaqueDrawCount, 20 * cubeParts());
	sc->onEndRuntime();
}

TEST_F(AssemblyDrawingTest, ThePartLooksAreUploadedOnlyWhenTheyChange) {
	using scene::component::PartLook;
	const auto sc = makeScene(true);
	sc->onStartRuntime();
	runFrame(*sc);
	runFrame(*sc);
	const auto& stats = sc->getCullingStatistics();
	ASSERT_EQ(stats.mergedParts, 20u);
	EXPECT_EQ(stats.partLookUploads, 0u);
	// A component without a value shows nothing.
	auto& look = m_parts[5].addComponent<PartLook>();
	runFrame(*sc);
	EXPECT_EQ(stats.partLookUploads, 0u);
	look.glow = 0.5f;
	runFrame(*sc);
	EXPECT_EQ(stats.partLookUploads, 1u);
	EXPECT_EQ(stats.mergedParts, 20u);
	EXPECT_EQ(meshStats().opaqueDrawCount, 2u);
	runFrame(*sc);
	EXPECT_EQ(stats.partLookUploads, 0u);
	// The glow follows the temperature once it passes the start.
	look.heatGlow = true;
	auto& thermal = m_parts[5].addComponent<scene::component::ThermalPart>();
	thermal.enabled = false;
	runFrame(*sc);
	EXPECT_EQ(stats.partLookUploads, 0u);
	thermal.temperature = 1400.0;
	runFrame(*sc);
	EXPECT_EQ(stats.partLookUploads, 1u);
	// A part that leaves the merge keeps the others merged, their looks written in the new order.
	sc->destroyEntity(m_parts[3]);
	runFrame(*sc);
	uint32_t uploads = stats.partLookUploads;
	runFrame(*sc);
	uploads += stats.partLookUploads;
	EXPECT_EQ(stats.mergedParts, 19u);
	EXPECT_EQ(uploads, 1u);
	sc->onEndRuntime();
}

TEST_F(AssemblyDrawingTest, WritesTheBendingOnlyWhenItDiffersFromTheDefaults) {
	const auto sc = mkShared<scene::Scene>();
	auto root = sc->createEntity("Root");
	auto& drawing = root.addComponent<scene::component::AssemblyDrawing>();
	const auto rigid = scene::SceneSerializer::serializeEntityToString(root);
	EXPECT_EQ(rigid.find("flexibility"), std::string::npos);
	EXPECT_EQ(rigid.find("maxBend"), std::string::npos);
	drawing.flexibility = 0.25f;
	drawing.maxBend = 20.f;
	const auto copy = mkShared<scene::Scene>();
	ASSERT_TRUE(scene::SceneSerializer::deserializeEntityFromString(
			copy, scene::SceneSerializer::serializeEntityToString(root)));
	const auto& restored = copy->findEntityByUUID(root.getUUID()).getComponent<scene::component::AssemblyDrawing>();
	EXPECT_FLOAT_EQ(restored.flexibility, 0.25f);
	EXPECT_FLOAT_EQ(restored.maxBend, 20.f);
}

TEST_F(AssemblyDrawingTest, APushedAssemblyBendsInItsDrawingAlone) {
	OWL_REQUIRE_MODULE(PHYSICS);
	const auto sc = makeScene(true);
	makeRigid();
	sc->getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	sc->onStartRuntime();
	const auto& stats = sc->getCullingStatistics();
	const auto place = m_parts[4].getComponent<scene::component::Transform>().transform.translation();
	const auto push = [&]() -> uint32_t {
		uint32_t uploads = 0;
		for (int frame = 0; frame < 10; ++frame) {
			physics::PhysicCommand::addForce(m_root, {0.f, 1e5f, 0.f});
			runFrame(*sc);
			uploads += stats.partBendUploads;
		}
		return uploads;
	};
	EXPECT_EQ(push(), 0u);
	m_root.getComponent<scene::component::AssemblyDrawing>().flexibility = 100.f;
	EXPECT_GT(push(), 0u);
	EXPECT_EQ(stats.mergedParts, 20u);
	EXPECT_EQ(meshStats().opaqueDrawCount, 2u);
	EXPECT_EQ(m_parts[4].getComponent<scene::component::Transform>().transform.translation(), place);
	// Without the push it swings back to its shape, and nothing more is written.
	for (int frame = 0; frame < 300; ++frame) runFrame(*sc);
	EXPECT_EQ(stats.partBendUploads, 0u);
	sc->onEndRuntime();
}

TEST_F(AssemblyDrawingTest, AFallingRigidAssemblyStaysMerged) {
	OWL_REQUIRE_MODULE(PHYSICS);
	const auto sc = makeScene(true);
	makeRigid();
	sc->onStartRuntime();
	for (int frame = 0; frame < 20; ++frame) runFrame(*sc);
	EXPECT_LT(m_root.getComponent<scene::component::Transform>().transform.translation().y(), -0.1f);
	EXPECT_EQ(sc->getCullingStatistics().mergedParts, 20u);
	sc->onEndRuntime();
}
