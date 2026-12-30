/**
 * @file MeshRenderer_test.cpp
 * @author Silmaen
 * @date 21/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "scene/RegistryAccess.h"
#include "testHelper.h"

#include <app/Application.h>
#include <app/EngineContext.h>
#include <core/Log.h>
#include <core/Timestep.h>
#include <data/geometry/MeshLoader.h>
#include <renderer/CameraEditor.h>
#include <renderer/MeshCache.h>
#include <renderer/RenderStack.h>
#include <renderer/Renderer.h>
#include <renderer/RendererMesh.h>
#include <renderer/TemporalAntiAliasing.h>
#include <scene/ComponentRegistry.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/SceneSerializer.h>
#include <scene/component/components.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

using namespace owl;

namespace {

auto cubePath() -> std::filesystem::path {
	return test::getTestAssetsPath("render_tests") / "meshes" / "textured_cube.glb";
}

// One draw per submesh of the cube file: the counts of a scene scale with it.
auto cubeParts() -> uint32_t {
	return static_cast<uint32_t>(data::geometry::MeshLoader::loadMesh(cubePath()).submeshes.size());
}

auto meshCache() -> renderer::MeshCache& { return app::Application::get().getEngineContext().getMeshCache(); }

auto makeStep(const int iMs) -> core::Timestep {
	core::Timestep ts;
	ts.forceUpdate(std::chrono::milliseconds(iMs));
	return ts;
}

class MeshRendererTest : public testing::Test {
protected:
	static void SetUpTestSuite() {
		core::Log::init(core::Log::Level::Off);
		s_app = mkShared<app::Application>(app::AppParams{.args = nullptr,
														  .frameLogFrequency = 0,
														  .name = "meshRenderer",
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

	void SetUp() override { meshCache().clear(); }

	void TearDown() override {
		meshCache().clear();
		app::Application::get().getRenderer().setRenderStack(renderer::RenderStack{});
	}

	// A 2D world layer first, then the mesh layer, as the Engine Demo stack.
	static void useStack(const bool iMeshFirst, const std::string& iMeshConfig = {}) {
		renderer::RendererStackConfig config;
		if (!iMeshFirst)
			config.entries.push_back({.typeKey = "Renderer2D", .name = "world", .defaultConfig = {}});
		config.entries.push_back({.typeKey = "RendererMesh", .name = "mesh_world", .defaultConfig = iMeshConfig});
		app::Application::get().getRenderer().setRenderStack(
				renderer::RenderStack::buildFromConfig(config, renderer::EnabledRenderersConfig{}));
	}

	// A perspective camera looking at three cubes: one opaque, two blended.
	static auto makeScene(const bool iTagged) -> shared<scene::Scene> {
		auto sc = mkShared<scene::Scene>();
		auto cam = sc->createEntity("Camera");
		cam.getComponent<scene::component::Transform>().transform.translation() = math::vec3{0.f, 0.f, 10.f};
		auto& camera = cam.addComponent<scene::component::Camera>();
		camera.primary = true;
		camera.camera.setPerspective(0.785f, 0.1f, 1000.f);
		for (const auto& [name, transparent]:
			 {std::pair{"Opaque", false}, std::pair{"GlassA", true}, std::pair{"GlassB", true}}) {
			auto crate = sc->createEntity(name);
			if (iTagged)
				crate.addComponent<scene::component::RendererTag>().rendererName = "mesh_world";
			auto& mesh = crate.addComponent<scene::component::MeshRenderer>();
			mesh.setMeshPath(cubePath());
			mesh.transparent = transparent;
		}
		sc->onViewportResize({320, 180});
		return sc;
	}

	inline static shared<app::Application> s_app;
};

}// namespace

TEST_F(MeshRendererTest, serializationRoundTripsEveryField) {
	const auto sc = mkShared<scene::Scene>();
	auto crate = sc->createEntity("Crate");
	auto& mesh = crate.addComponent<scene::component::MeshRenderer>();
	mesh.setMeshPath("meshes/crate.glb");
	mesh.color = {0.25f, 0.5f, 0.75f, 0.5f};
	mesh.transparent = true;
	const auto yaml = scene::SceneSerializer::serializeEntityToString(crate);
	EXPECT_NE(yaml.find("MeshRenderer"), std::string::npos);
	EXPECT_NE(yaml.find("meshes/crate.glb"), std::string::npos);

	const auto copy = mkShared<scene::Scene>();
	ASSERT_TRUE(scene::SceneSerializer::deserializeEntityFromString(copy, yaml));
	const auto restored = copy->findEntityByUUID(crate.getUUID());
	ASSERT_TRUE(restored);
	ASSERT_TRUE(restored.hasComponent<scene::component::MeshRenderer>());
	const auto& read = restored.getComponent<scene::component::MeshRenderer>();
	EXPECT_EQ(read.meshPath.generic_string(), "meshes/crate.glb");
	EXPECT_EQ(read.color, (math::vec4{0.25f, 0.5f, 0.75f, 0.5f}));
	EXPECT_TRUE(read.transparent);
	EXPECT_EQ(read.texture, nullptr);
	EXPECT_EQ(read.mesh, nullptr);
}

TEST_F(MeshRendererTest, isAnOptionalComponentOfTheRegistry) {
	const auto* desc = scene::ComponentRegistry::find("MeshRenderer");
	ASSERT_NE(desc, nullptr);
	EXPECT_TRUE(desc->optional);
	EXPECT_EQ(scene::ComponentRegistry::find("Mesh Renderer"), desc);
}

TEST_F(MeshRendererTest, framesDrawOpaqueThenBlendedMeshesSharingOneResource) {
	useStack(false);
	const auto sc = makeScene(true);
	sc->onStartRuntime();
	sc->onUpdateRuntime(makeStep(16));
	EXPECT_EQ(meshCache().size(), 1u);
	const auto resource = meshCache().find(cubePath());
	ASSERT_NE(resource, nullptr);
	for (const auto entity: sc->view<scene::component::MeshRenderer>())
		EXPECT_EQ(scene::RegistryAccess::get(*sc).get<scene::component::MeshRenderer>(entity).mesh, resource);
	const auto stats = app::Application::get().getRenderer().getMesh().getStatistics();
	EXPECT_EQ(stats.opaqueDrawCount, cubeParts());
	EXPECT_EQ(stats.transparentDrawCount, 2 * cubeParts());
	sc->onEndRuntime();
}

TEST_F(MeshRendererTest, untaggedMeshesBelongToAFirstMeshLayer) {
	useStack(true);
	const auto sc = makeScene(false);
	sc->onRenderRuntime();
	EXPECT_EQ(app::Application::get().getRenderer().getMesh().getStatistics().opaqueDrawCount, cubeParts());
	EXPECT_EQ(app::Application::get().getRenderer().getMesh().getStatistics().transparentDrawCount, 2 * cubeParts());
}

TEST_F(MeshRendererTest, editorFramesDrawTheMeshLayerToo) {
	useStack(false);
	const auto sc = makeScene(true);
	renderer::CameraEditor camera{45.f, 1.778f, 0.1f, 1000.f};
	camera.setViewportSize({320, 180});
	sc->onUpdateEditor(makeStep(16), camera);
	EXPECT_EQ(app::Application::get().getRenderer().getMesh().getStatistics().opaqueDrawCount, cubeParts());
	EXPECT_EQ(app::Application::get().getRenderer().getMesh().getStatistics().transparentDrawCount, 2 * cubeParts());
}

TEST_F(MeshRendererTest, aSecondEditorViewDrawsTheSameMeshes) {
	useStack(false);
	const auto sc = makeScene(true);
	renderer::CameraEditor camera{45.f, 1.778f, 0.1f, 1000.f};
	camera.setViewportSize({320, 180});
	sc->renderEditorView(camera);
	EXPECT_EQ(app::Application::get().getRenderer().getMesh().getStatistics().opaqueDrawCount, cubeParts());
	EXPECT_EQ(app::Application::get().getRenderer().getMesh().getStatistics().transparentDrawCount, 2 * cubeParts());
}

TEST_F(MeshRendererTest, anEditorViewRunsTheWorldThroughTheFrameGraph) {
	useStack(false);
	const auto sc = makeScene(true);
	renderer::CameraEditor camera{45.f, 1.778f, 0.1f, 1000.f};
	camera.setViewportSize({320, 180});
	sc->onViewportResize({320, 180});
	sc->renderEditorView(camera);
	const auto passes = app::Application::get().getRenderer().getRenderGraph().getCompiledPasses();
	ASSERT_GE(passes.size(), 4u);
	EXPECT_EQ(passes.front(), "scene clear");
	EXPECT_EQ(passes[passes.size() - 3], "colour encode");
	EXPECT_EQ(passes[passes.size() - 2], "entity ids and depth");
	EXPECT_EQ(passes.back(), "overlays and HUD");
	EXPECT_GE(app::Application::get().getRenderer().getRenderGraph().getPooledTargetCount(), 1u);
}

TEST_F(MeshRendererTest, aColourVisionFilterIsTheLastPassOfTheFrame) {
	useStack(false);
	const auto sc = makeScene(true);
	renderer::CameraEditor camera{45.f, 1.778f, 0.1f, 1000.f};
	camera.setViewportSize({320, 180});
	sc->onViewportResize({320, 180});
	sc->setColorVisionPreview(
			{.deficiency = renderer::ColorDeficiency::Tritanopia, .mode = renderer::ColorVisionMode::Simulate});
	sc->renderEditorView(camera);
	const auto passes = app::Application::get().getRenderer().getRenderGraph().getCompiledPasses();
	ASSERT_GE(passes.size(), 5u);
	EXPECT_EQ(passes[passes.size() - 2], "overlays and HUD");
	EXPECT_EQ(passes.back(), "colour vision");
	sc->setColorVisionPreview({});
	sc->renderEditorView(camera);
	EXPECT_EQ(app::Application::get().getRenderer().getRenderGraph().getCompiledPasses().back(), "overlays and HUD");
}

TEST_F(MeshRendererTest, occlusionCullingDrawsTheOccludersBeforeTheMeshLayer) {
	const auto passesOf = [](const std::string& iConfig) -> std::vector<std::string> {
		useStack(false, iConfig);
		const auto sc = makeScene(true);
		sc->onRenderRuntime();
		return app::Application::get().getRenderer().getRenderGraph().getCompiledPasses();
	};
	const auto plain = passesOf({});
	EXPECT_EQ(std::ranges::find(plain, "occluder depth"), plain.end());
	const auto passes = passesOf("OcclusionCulling: true\nOcclusionScale: 0.5");
	const auto depth = std::ranges::find(passes, "occluder depth");
	const auto pyramid = std::ranges::find(passes, "occlusion pyramid");
	const auto meshes = std::ranges::find(passes, "mesh_world");
	ASSERT_NE(depth, passes.end());
	ASSERT_NE(pyramid, passes.end());
	ASSERT_NE(meshes, passes.end());
	EXPECT_LT(depth, pyramid);
	EXPECT_LT(pyramid, meshes);
	// The Null backend has no compute: the meshes are still drawn, culled by frustum only.
	EXPECT_EQ(app::Application::get().getRenderer().getMesh().getStatistics().opaqueDrawCount, cubeParts());
	EXPECT_EQ(app::Application::get().getRenderer().getMesh().getStatistics().occlusionLevelCount, 0u);
}

TEST_F(MeshRendererTest, aHotReloadedFileIsFetchedAgain) {
	useStack(false);
	const auto sc = makeScene(true);
	sc->onRenderRuntime();
	const auto before = meshCache().find(cubePath());
	ASSERT_NE(before, nullptr);
	const auto report = app::Application::get().getHotReload().reloadFile(cubePath());
	EXPECT_EQ(report.reloaded, 1u);
	EXPECT_TRUE(before->isStale());
	sc->onRenderRuntime();
	const auto after = meshCache().find(cubePath());
	ASSERT_NE(after, nullptr);
	EXPECT_NE(after, before);
	for (const auto entity: sc->view<scene::component::MeshRenderer>())
		EXPECT_EQ(scene::RegistryAccess::get(*sc).get<scene::component::MeshRenderer>(entity).mesh, after);
}

TEST_F(MeshRendererTest, aMissingFileDrawsNothing) {
	useStack(false);
	const auto sc = makeScene(true);
	for (const auto entity: sc->view<scene::component::MeshRenderer>())
		scene::RegistryAccess::get(*sc).get<scene::component::MeshRenderer>(entity).setMeshPath("meshes/missing.glb");
	sc->onRenderRuntime();
	for (const auto entity: sc->view<scene::component::MeshRenderer>())
		EXPECT_EQ(scene::RegistryAccess::get(*sc).get<scene::component::MeshRenderer>(entity).mesh, nullptr);
	EXPECT_EQ(app::Application::get().getRenderer().getMesh().getStatistics().opaqueDrawCount, 0u);
}

TEST_F(MeshRendererTest, theMotionBlurFollowsTheCameraInPlayOnly) {
	useStack(true);
	const auto sc = makeScene(false);
	for (const auto handle: sc->view<scene::component::Camera>()) {
		auto& camera = scene::RegistryAccess::get(*sc).get<scene::component::Camera>(handle).camera;
		auto post = camera.getPostProcess();
		post.motionBlur = true;
		post.depthOfField = true;
		camera.setPostProcess(post);
	}
	const auto passCount = [](const std::string& iName) -> size_t {
		const auto passes = app::Application::get().getRenderer().getRenderGraph().getCompiledPasses();
		return static_cast<size_t>(std::ranges::count(passes, iName));
	};
	sc->onRenderRuntime();
	EXPECT_EQ(passCount("depth of field"), 1u);
	EXPECT_EQ(passCount("motion blur"), 0u);
	sc->onStartRuntime();
	sc->onRenderRuntime();
	EXPECT_EQ(passCount("motion blur"), 0u);
	sc->onRenderRuntime();
	EXPECT_EQ(passCount("motion blur"), 1u);
	// The effects read the depth of the scene colour: no pass draws the scene again for them.
	EXPECT_EQ(passCount("post depth"), 0u);
	sc->onEndRuntime();
}

TEST_F(MeshRendererTest, theTemporalResolveFollowsTheBodyOfTheCamera) {
	useStack(true);
	auto& engineRenderer = app::Application::get().getRenderer();
	const auto quality = engineRenderer.getQuality();
	engineRenderer.setQuality({.temporalAntiAliasing = true});
	const auto sc = makeScene(false);
	const auto addBody = [&sc](const std::string& iName, const float iX, const bool iPart) -> scene::Entity {
		auto entity = sc->createEntity(iName);
		entity.getComponent<scene::component::Transform>().transform.translation() = {iX, 0.f, 0.f};
		auto& body = entity.addComponent<scene::component::PhysicBody>().body;
		body.dimension = scene::SceneBody::Dimension::Space;
		body.gravityScale = 0.f;
		body.part = iPart;
		return entity;
	};
	auto near = addBody("Near", 20.f, false);
	auto far = addBody("Far", 60.f, false);
	auto part = addBody("Part", 1.f, true);
	sc->setParent(part, far);
	const auto anchor = [&]() -> uint64_t {
		sc->onRenderRuntime();
		return engineRenderer.getTemporalAntiAliasing().getAnchorId();
	};
	sc->onStartRuntime();
	// The nearest body of its own: a part counts for its root.
	EXPECT_EQ(anchor(), static_cast<uint64_t>(near.getUUID()));
	// A camera on a turret of the far craft follows that craft.
	auto turret = sc->createEntity("Turret");
	sc->setParent(turret, far);
	sc->setParent(sc->getPrimaryCamera(), turret);
	EXPECT_EQ(anchor(), static_cast<uint64_t>(far.getUUID()));
	sc->onEndRuntime();
	engineRenderer.setQuality(quality);
}

TEST_F(MeshRendererTest, anActorOfADepthSortedWalkAreaIsDrawnFlatInDepth) {
	const auto flatDraws = [](const bool iDepthSort, const bool iOnChild) -> uint32_t {
		useStack(false);
		const auto sc = makeScene(true);
		auto floor = sc->createEntity("Floor");
		floor.addComponent<scene::component::WalkArea>().depthSort = iDepthSort;
		auto actor = sc->createEntity("Actor");
		actor.addComponent<scene::component::WalkAgent>().area = floor.getUUID();
		auto body = iOnChild ? sc->createEntity("Body") : actor;
		if (iOnChild)
			sc->setParent(body, actor);
		body.addComponent<scene::component::RendererTag>().rendererName = "mesh_world";
		body.addComponent<scene::component::MeshRenderer>().setMeshPath(cubePath());
		sc->onRenderRuntime();
		return app::Application::get().getRenderer().getMesh().getStatistics().flatDrawCount;
	};
	EXPECT_EQ(flatDraws(true, false), cubeParts());
	EXPECT_EQ(flatDraws(true, true), cubeParts());
	EXPECT_EQ(flatDraws(false, false), 0u);
}

TEST_F(MeshRendererTest, consecutiveLayersAtTheRenderScaleShareOneTarget) {
	auto& engineRenderer = app::Application::get().getRenderer();
	// The passes of three mesh layers, the middle one drawn as pixel art or not.
	const auto passesOf = [&engineRenderer](const std::string& iMiddle,
											const float iScale) -> std::vector<std::string> {
		renderer::RendererStackConfig config;
		config.entries.push_back({.typeKey = "Renderer2D", .name = "world", .defaultConfig = {}});
		config.entries.push_back({.typeKey = "RendererMesh", .name = "mesh_world", .defaultConfig = {}});
		config.entries.push_back({.typeKey = "RendererMesh", .name = "mesh_middle", .defaultConfig = iMiddle});
		config.entries.push_back({.typeKey = "RendererMesh", .name = "mesh_front", .defaultConfig = {}});
		engineRenderer.setRenderStack(
				renderer::RenderStack::buildFromConfig(config, renderer::EnabledRenderersConfig{}));
		const auto sc = makeScene(true);
		auto sprite = sc->createEntity("Behind");
		sprite.addComponent<scene::component::RendererTag>().rendererName = "world";
		sprite.addComponent<scene::component::SpriteRenderer>();
		for (const auto* const layer: {"mesh_middle", "mesh_front"}) {
			auto crate = sc->createEntity(layer);
			crate.addComponent<scene::component::RendererTag>().rendererName = layer;
			crate.addComponent<scene::component::MeshRenderer>().setMeshPath(cubePath());
		}
		auto quality = engineRenderer.getQuality();
		const auto before = quality;
		quality.renderScale = iScale;
		engineRenderer.setQuality(quality);
		sc->onStartRuntime();
		sc->onRenderRuntime();
		const auto compiled = engineRenderer.getRenderGraph().getCompiledPasses();
		std::vector<std::string> passes{compiled.begin(), compiled.end()};
		sc->onEndRuntime();
		engineRenderer.setQuality(before);
		return passes;
	};
	const auto shared = passesOf({}, 0.5f);
	EXPECT_EQ(std::ranges::count(shared, "mesh_front"), 1);
	EXPECT_EQ(std::ranges::count(shared, "reduced scene"), 1);
	EXPECT_EQ(std::ranges::count(shared, "reduced blended depth"), 1);
	EXPECT_EQ(std::ranges::count(shared, "reduced composite"), 1);
	EXPECT_LT(std::ranges::find(shared, "mesh_front"), std::ranges::find(shared, "reduced composite"));
	// A pixel-art layer has a size of its own: it ends the run before it.
	const auto split = passesOf("PixelHeight: 90", 0.5f);
	EXPECT_EQ(std::ranges::count(split, "reduced composite"), 2);
	EXPECT_LT(std::ranges::find(split, "reduced composite"), std::ranges::find(split, "mesh_middle"));
	EXPECT_EQ(std::ranges::count(passesOf({}, 1.f), "reduced composite"), 0);
}

TEST_F(MeshRendererTest, aPixelArtLayerIsDrawnSmallThenCompositedInPlay) {
	useStack(false, "PixelHeight: 90\nPixelColorLevels: 6\nPixelOutline: [0, 0, 0, 1]");
	const auto layer = app::Application::get().getRenderer().getRenderStack().findByName("mesh_world");
	ASSERT_NE(layer, nullptr);
	EXPECT_EQ(layer->getPixelArt().height, 90u);
	EXPECT_EQ(layer->getPixelArt().colorLevels, 6u);
	const auto sc = makeScene(true);
	sc->onStartRuntime();
	sc->onRenderRuntime();
	const auto passes = app::Application::get().getRenderer().getRenderGraph().getCompiledPasses();
	const auto meshes = std::ranges::find(passes, "mesh_world");
	const auto composite = std::ranges::find(passes, "pixel art composite");
	ASSERT_NE(meshes, passes.end());
	ASSERT_NE(composite, passes.end());
	EXPECT_LT(meshes, composite);
	// The composite reads the depth of the layer target: the layer is not drawn again for it.
	EXPECT_EQ(std::ranges::find(passes, "pixel art depth"), passes.end());
	sc->onEndRuntime();
	// While editing the layer is drawn at full resolution, so that its entities stay pickable.
	renderer::CameraEditor camera{45.f, 1.778f, 0.1f, 1000.f};
	camera.setViewportSize({320, 180});
	sc->renderEditorView(camera);
	const auto edited = app::Application::get().getRenderer().getRenderGraph().getCompiledPasses();
	EXPECT_EQ(std::ranges::find(edited, "pixel art composite"), edited.end());
}
