/**
 * @file ScenePreview_test.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <app/Application.h>
#include <app/EngineContext.h>
#include <core/Log.h>
#include <renderer/gpu/Framebuffer.h>
#include <renderer/gpu/RenderAPI.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/ScenePreview.h>
#include <scene/component/components.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <string>

using namespace owl;

namespace {

auto makeApp(const char* iName) -> shared<app::Application> {
	return mkShared<app::Application>(app::AppParams{.args = nullptr,
													 .frameLogFrequency = 0,
													 .name = iName,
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

auto byName(const scene::Scene& iScene, const std::string& iName) -> scene::Entity {
	for (const auto& entity: iScene.getAllEntities())
		if (entity.getName() == iName)
			return entity;
	return {};
}

auto pivotX(const scene::Scene& iScene, const std::string& iName) -> float {
	return byName(iScene, iName).getComponent<scene::component::Transform>().transform.translation().x();
}

auto cubePath() -> std::filesystem::path {
	return test::getTestAssetsPath("render_tests") / "meshes" / "textured_cube.glb";
}

class ScenePreviewTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		mp_app = makeApp("ScenePreview");
		m_scene = mkShared<scene::Scene>();
		m_scene->setEngineContext(&app::Application::get().getEngineContext());
		m_scene->createEntity("Main").addComponent<scene::component::Camera>().primary = true;
	}

	void TearDown() override {
		m_scene.reset();
		app::Application::invalidate();
		mp_app.reset();
		core::Log::invalidate();
	}

	[[nodiscard]] auto settings(const std::string& iName) const -> scene::PreviewSettings {
		return {.source = cubePath(), .targetName = iName, .size = {64, 32}};
	}

	shared<app::Application> mp_app;
	shared<scene::Scene> m_scene;
};

}// namespace

TEST_F(ScenePreviewTest, AMeshIsFramedByACameraThatDrawsIntoItsTarget) {
	ASSERT_TRUE(scene::renderPreview(*m_scene, settings("cube")));
	EXPECT_TRUE(scene::hasPreview(*m_scene, "cube"));
	EXPECT_FALSE(scene::hasPreview(*m_scene, "other"));
	const auto pivot = byName(*m_scene, "Preview:cube");
	const auto camera = byName(*m_scene, "Preview:cube:camera");
	ASSERT_TRUE(pivot);
	ASSERT_TRUE(camera);
	EXPECT_FALSE(camera.getComponent<scene::component::Camera>().primary);
	const auto& target = camera.getComponent<scene::component::RenderTarget>();
	EXPECT_EQ(target.targetName, "cube");
	EXPECT_EQ(target.size, (math::vec2ui{64, 32}));
	// A unit cube has a radius of 0.87: the camera stands about 3 units from the pivot.
	const float distance = camera.getComponent<scene::component::Transform>().transform.translation().z() -
						   pivot.getComponent<scene::component::Transform>().transform.translation().z();
	EXPECT_GT(distance, 2.5f);
	EXPECT_LT(distance, 4.f);
	EXPECT_GT(pivot.getComponent<scene::component::Transform>().transform.translation().y(), 1000.f);
	m_scene->onViewportResize({640, 360});
	m_scene->onStartRuntime();
	m_scene->onRenderRuntime();
	const auto image = m_scene->getRenderTarget("cube");
	ASSERT_NE(image, nullptr);
	EXPECT_EQ(image->getSpecification().size, (math::vec2ui{64, 32}));
	m_scene->onEndRuntime();
}

TEST_F(ScenePreviewTest, TheSameSourceOnlyTurnsTheObjectAndANewSizeBuildsItAgain) {
	auto first = settings("cube");
	ASSERT_TRUE(scene::renderPreview(*m_scene, first));
	const auto count = m_scene->getAllEntities().size();
	const auto pivot = byName(*m_scene, "Preview:cube");
	first.yaw = 1.5f;
	ASSERT_TRUE(scene::renderPreview(*m_scene, first));
	EXPECT_EQ(m_scene->getAllEntities().size(), count);
	EXPECT_FLOAT_EQ(pivot.getComponent<scene::component::Transform>().transform.rotation().y(), 1.5f);
	first.size = {128, 128};
	ASSERT_TRUE(scene::renderPreview(*m_scene, first));
	EXPECT_EQ(m_scene->getAllEntities().size(), count);
	EXPECT_EQ(byName(*m_scene, "Preview:cube:camera").getComponent<scene::component::RenderTarget>().size,
			  (math::vec2ui{128, 128}));
}

TEST_F(ScenePreviewTest, TwoPreviewsDoNotShareARig) {
	ASSERT_TRUE(scene::renderPreview(*m_scene, settings("a")));
	ASSERT_TRUE(scene::renderPreview(*m_scene, settings("b")));
	const auto first = byName(*m_scene, "Preview:a").getComponent<scene::component::Transform>();
	const auto second = byName(*m_scene, "Preview:b").getComponent<scene::component::Transform>();
	EXPECT_GT(std::abs(first.transform.translation().x() - second.transform.translation().x()), 100.f);
}

TEST_F(ScenePreviewTest, ARemovedPreviewLeavesNoEntity) {
	const auto before = m_scene->getAllEntities().size();
	ASSERT_TRUE(scene::renderPreview(*m_scene, settings("cube")));
	EXPECT_GT(m_scene->getAllEntities().size(), before);
	EXPECT_TRUE(scene::removePreview(*m_scene, "cube"));
	EXPECT_FALSE(scene::hasPreview(*m_scene, "cube"));
	EXPECT_EQ(m_scene->getAllEntities().size(), before);
	EXPECT_FALSE(scene::removePreview(*m_scene, "cube"));
}

TEST_F(ScenePreviewTest, ABadRequestChangesNothing) {
	const auto before = m_scene->getAllEntities().size();
	auto noName = settings("");
	EXPECT_FALSE(scene::renderPreview(*m_scene, noName));
	auto noSource = settings("x");
	noSource.source.clear();
	EXPECT_FALSE(scene::renderPreview(*m_scene, noSource));
	auto missing = settings("x");
	missing.source = "meshes/nowhere.owlprefab";
	EXPECT_FALSE(scene::renderPreview(*m_scene, missing));
	EXPECT_EQ(m_scene->getAllEntities().size(), before);
}

TEST_F(ScenePreviewTest, AnImageNamingASourceShowsItWhenTheSceneStarts) {
	auto widget = m_scene->createEntity("Thumb");
	auto& image = widget.addComponent<scene::component::UiImage>();
	image.previewSource = cubePath().generic_string();
	image.previewSize = {48, 48};
	m_scene->onViewportResize({640, 360});
	m_scene->onStartRuntime();
	EXPECT_EQ(image.renderTarget, std::format("preview_{}", static_cast<uint64_t>(widget.getUUID())));
	EXPECT_TRUE(scene::hasPreview(*m_scene, image.renderTarget));
	m_scene->onRenderRuntime();
	ASSERT_NE(m_scene->getRenderTarget(image.renderTarget), nullptr);
	EXPECT_EQ(m_scene->getRenderTarget(image.renderTarget)->getSpecification().size, (math::vec2ui{48, 48}));
	image.previewSource.clear();
	EXPECT_TRUE(scene::updateImagePreview(*m_scene, widget).empty());
	EXPECT_FALSE(scene::hasPreview(*m_scene, std::format("preview_{}", static_cast<uint64_t>(widget.getUUID()))));
	m_scene->onEndRuntime();
}

TEST_F(ScenePreviewTest, ThePreviewFieldsOfAnImageRoundTripThroughYaml) {
	auto widget = m_scene->createEntity("Thumb");
	auto& image = widget.addComponent<scene::component::UiImage>();
	image.previewSource = "meshes/rock.glb";
	image.previewSize = {96, 64};
	image.previewPitch = -0.7f;
	image.previewYaw = 2.f;
	const auto copy = scene::Scene::copy(m_scene);
	const auto found = copy->findEntityByUUID(widget.getUUID());
	ASSERT_TRUE(found);
	const auto& loaded = found.getComponent<scene::component::UiImage>();
	EXPECT_EQ(loaded.previewSource, "meshes/rock.glb");
	EXPECT_EQ(loaded.previewSize, (math::vec2ui{96, 64}));
	EXPECT_FLOAT_EQ(loaded.previewPitch, -0.7f);
	EXPECT_FLOAT_EQ(loaded.previewYaw, 2.f);
}

TEST_F(ScenePreviewTest, ARemovedRigIsTakenBackWithoutSharingAPlace) {
	ASSERT_TRUE(scene::renderPreview(*m_scene, settings("a")));
	ASSERT_TRUE(scene::renderPreview(*m_scene, settings("b")));
	ASSERT_TRUE(scene::renderPreview(*m_scene, settings("c")));
	const float freed = pivotX(*m_scene, "Preview:a");
	ASSERT_TRUE(scene::removePreview(*m_scene, "a"));
	ASSERT_TRUE(scene::renderPreview(*m_scene, settings("d")));
	EXPECT_FLOAT_EQ(pivotX(*m_scene, "Preview:d"), freed);
	EXPECT_GT(std::abs(pivotX(*m_scene, "Preview:d") - pivotX(*m_scene, "Preview:b")), 100.f);
	EXPECT_GT(std::abs(pivotX(*m_scene, "Preview:d") - pivotX(*m_scene, "Preview:c")), 100.f);
	EXPECT_GT(std::abs(pivotX(*m_scene, "Preview:b") - pivotX(*m_scene, "Preview:c")), 100.f);
}

TEST_F(ScenePreviewTest, AStillPreviewAsksForAnImageOnlyWhenItTurns) {
	auto first = settings("cube");
	ASSERT_TRUE(scene::renderPreview(*m_scene, first));
	auto camera = byName(*m_scene, "Preview:cube:camera");
	auto& target = camera.getComponent<scene::component::RenderTarget>();
	EXPECT_EQ(target.update, scene::component::RenderTarget::Update::OnRequest);
	target.m_pendingFrames = 3;
	ASSERT_TRUE(scene::renderPreview(*m_scene, first));
	EXPECT_EQ(target.m_pendingFrames, 3u);
	first.yaw = 1.5f;
	ASSERT_TRUE(scene::renderPreview(*m_scene, first));
	EXPECT_EQ(target.m_pendingFrames, uint32_t{scene::component::RenderTarget::s_requestFrames});
}

TEST_F(ScenePreviewTest, APrefabThatAnimatesItselfIsDrawnEachFrame) {
	const auto prefab = test::getTestAssetsPath("scene_tests") / "previews" / "animated_prefab.owlprefab";
	const scene::PreviewSettings animated{.source = prefab, .targetName = "anim", .size = {64, 32}};
	ASSERT_TRUE(scene::renderPreview(*m_scene, animated));
	EXPECT_EQ(byName(*m_scene, "Preview:anim:camera").getComponent<scene::component::RenderTarget>().update,
			  scene::component::RenderTarget::Update::EveryFrame);
	ASSERT_TRUE(scene::renderPreview(*m_scene, settings("cube")));
	EXPECT_EQ(byName(*m_scene, "Preview:cube:camera").getComponent<scene::component::RenderTarget>().update,
			  scene::component::RenderTarget::Update::OnRequest);
}
