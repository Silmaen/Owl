/**
 * @file Renderer2D_test.cpp
 * @author Silmaen
 * @date 03/08/2023
 * Copyright (c) 2023 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <app/Application.h>
#include <data/fonts/TextLayout.h>
#include <renderer/Renderer.h>
#include <renderer/Renderer2D.h>
#include <renderer/Renderer3D.h>
#include <scene/component/SpriteRenderer.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

using namespace owl::renderer;
using namespace owl::renderer::gpu;
using namespace owl::renderer;
using namespace owl::core;
using namespace owl::app;
using namespace owl::math;

TEST(Renderer2D, fakeEmptyScene) {
	Log::init(owl::core::Log::Level::Off);
	owl::renderer::Renderer renderer{RenderAPI::Type::Null};
	renderer.init();
	const CameraOrtho cam(0, 0, 800, 600);
	renderer.get2D().beginScene(cam);
	renderer.get2D().endScene();
	const auto st = renderer.get2D().getStats();
	EXPECT_EQ(st.drawCalls, 0);
	EXPECT_EQ(st.quadCount, 0);
	EXPECT_EQ(st.getTotalIndexCount(), 0);
	EXPECT_EQ(st.getTotalVertexCount(), 0);

	renderer.shutdown();
	Log::invalidate();
}

TEST(Renderer2D, fakeLineScene) {
	Log::init(owl::core::Log::Level::Off);
	owl::renderer::Renderer renderer{RenderAPI::Type::Null};
	renderer.init();
	const CameraEditor cam;
	renderer.get2D().resetStats();
	renderer.get2D().beginScene(cam);
	renderer.get2D().drawLine({.point1 = {0, 0, 0}, .point2 = {1.f, 1.f, 0.f}});
	PolyLineData data{.transform = owl::math::Transform{owl::math::identity<float, 4>()},
					  .points = std::vector<owl::math::vec3>{}};
	renderer.get2D().drawPolyLine(data);
	data.points.emplace_back(1.f, 1.f, 1.f);
	data.points.emplace_back(1.f, 0.f, 1.f);
	data.points.emplace_back(0.f, 1.f, 1.f);
	data.closed = true;
	renderer.get2D().drawPolyLine(data);
	renderer.get2D().endScene();
	const auto st = renderer.get2D().getStats();
	EXPECT_EQ(st.drawCalls, 1u);
	EXPECT_EQ(st.quadCount, 0u);
	EXPECT_EQ(st.lineCount, 4u);
	EXPECT_EQ(st.getTotalIndexCount(), 8u);
	EXPECT_EQ(st.getTotalVertexCount(), 8u);

	renderer.get2D().shutdown();
	renderer.get2D().shutdown();
	renderer.shutdown();
	Log::invalidate();
}

TEST(Renderer2D, fakeCircleRectScene) {
	Log::init(owl::core::Log::Level::Off);
	owl::renderer::Renderer renderer{RenderAPI::Type::Null};
	renderer.init();
	const CameraEditor cam;
	renderer.get2D().resetStats();
	renderer.get2D().beginScene(cam);
	renderer.get2D().drawRect({.transform = Transform{owl::math::identity<float, 4>()}});
	renderer.get2D().nextBatch();
	renderer.get2D().drawCircle({.transform = Transform{owl::math::identity<float, 4>()}});
	renderer.get2D().endScene();
	const auto st = renderer.get2D().getStats();
	EXPECT_EQ(st.drawCalls, 2u);
	EXPECT_EQ(st.quadCount, 1u);
	EXPECT_EQ(st.lineCount, 4u);
	EXPECT_EQ(st.getTotalIndexCount(), 14u);
	EXPECT_EQ(st.getTotalVertexCount(), 12u);

	renderer.shutdown();
	Log::invalidate();
}


TEST(Renderer2D, fakeQuadSpriteScene) {
	Log::init(owl::core::Log::Level::Off);
	owl::renderer::Renderer renderer{RenderAPI::Type::Null};
	renderer.init();
	const CameraEditor cam;
	renderer.get2D().resetStats();
	renderer.get2D().beginScene(cam);
	const Transform tr{{0.f, 1.f, 5.f}, {0, 0, 12.f}, {1.f, 2.f, 0}};
	owl::scene::component::SpriteRenderer spr;
	spr.texture = Texture2D::create(renderer.getDevice(), Texture2D::Specification{.size = {2, 2}});
	renderer.get2D().drawQuad({.transform = tr,
							   .color = spr.color,
							   .texture = spr.texture,
							   .tilingFactor = spr.tilingFactor,
							   .entityId = 1});
	renderer.get2D().drawQuad({.transform = tr,
							   .color = spr.color,
							   .texture = spr.texture,
							   .tilingFactor = spr.tilingFactor,
							   .entityId = 2});
	renderer.get2D().drawQuad({.transform = tr});
	renderer.get2D().endScene();
	const auto st = renderer.get2D().getStats();
	EXPECT_EQ(st.drawCalls, 1);
	EXPECT_EQ(st.quadCount, 3);
	EXPECT_EQ(st.getTotalIndexCount(), 18);
	EXPECT_EQ(st.getTotalVertexCount(), 12);

	renderer.shutdown();
	Log::invalidate();
}

TEST(Renderer2D, equalDepthsDrawOneRangePerType) {
	Log::init(owl::core::Log::Level::Off);
	owl::renderer::Renderer renderer{RenderAPI::Type::Null};
	renderer.init();
	const CameraEditor cam;
	const Transform tr{owl::math::identity<float, 4>()};
	renderer.get2D().resetStats();
	renderer.get2D().beginScene(cam);
	// Interleaved types at one depth: one draw per type (quads, circles, lines).
	renderer.get2D().drawQuad({.transform = tr});
	renderer.get2D().drawCircle({.transform = tr});
	renderer.get2D().drawLine({.point1 = {0, 0, 0}, .point2 = {1.f, 1.f, 0.f}});
	renderer.get2D().drawQuad({.transform = tr});
	renderer.get2D().drawCircle({.transform = tr});
	renderer.get2D().endScene();
	const auto st = renderer.get2D().getStats();
	EXPECT_EQ(st.drawCalls, 3u);
	EXPECT_EQ(st.quadCount, 4u);
	EXPECT_EQ(st.lineCount, 1u);

	renderer.shutdown();
	Log::invalidate();
}

TEST(Renderer2D, depthSplitsAndMergesDraws) {
	Log::init(owl::core::Log::Level::Off);
	owl::renderer::Renderer renderer{RenderAPI::Type::Null};
	renderer.init();
	const CameraEditor cam;
	const Transform tr{owl::math::identity<float, 4>()};
	renderer.get2D().resetStats();
	renderer.get2D().beginScene(cam);
	// Quad, circle (depth 1), quad: the quads touch in their buffer, one draw, then the circle.
	renderer.get2D().drawQuad({.transform = tr});
	renderer.get2D().drawCircle({.transform = tr, .depth = 1.f});
	renderer.get2D().drawQuad({.transform = tr});
	renderer.get2D().endScene();
	EXPECT_EQ(renderer.get2D().getStats().drawCalls, 2u);

	renderer.get2D().resetStats();
	renderer.get2D().beginScene(cam);
	// Quads on both sides of a deeper quad cannot merge: three draws.
	renderer.get2D().drawQuad({.transform = tr});
	renderer.get2D().drawQuad({.transform = tr, .depth = 1.f});
	renderer.get2D().drawQuad({.transform = tr});
	renderer.get2D().endScene();
	EXPECT_EQ(renderer.get2D().getStats().drawCalls, 3u);

	renderer.get2D().resetStats();
	renderer.get2D().beginScene(cam);
	// A rect carries the depth too: its lines (depth 1) draw after the quad (depth 0) submitted later.
	renderer.get2D().drawRect({.transform = tr, .depth = 1.f});
	renderer.get2D().drawQuad({.transform = tr});
	renderer.get2D().endScene();
	EXPECT_EQ(renderer.get2D().getStats().drawCalls, 2u);

	renderer.shutdown();
	Log::invalidate();
}

TEST(Renderer2D, sceneWorldsUploadedAndGrownAtFlush) {
	Log::init(owl::core::Log::Level::Off);
	owl::renderer::Renderer renderer{RenderAPI::Type::Null};
	renderer.init();
	const CameraEditor cam;
	for (const size_t count: {size_t{64}, size_t{1000}, size_t{0}}) {
		std::vector<mat4> worlds(count, identity<float, 4>());
		renderer.get2D().setSceneWorlds(worlds);
		renderer.get2D().resetStats();
		renderer.get2D().beginScene(cam);
		renderer.get2D().drawQuad(
				{.transform = Transform{}, .worldIndex = count == 0 ? -1 : static_cast<int32_t>(count - 1)});
		renderer.get2D().endScene();
		EXPECT_EQ(renderer.get2D().getStats().quadCount, 1u);
	}

	renderer.shutdown();
	Log::invalidate();
}

TEST(Renderer2D, instancedQuadBatchRollover) {
	Log::init(owl::core::Log::Level::Off);
	owl::renderer::Renderer renderer{RenderAPI::Type::Null};
	renderer.init();
	const CameraEditor cam;
	renderer.get2D().resetStats();
	renderer.get2D().beginScene(cam);
	const Transform tr{{0.f, 0.f, 0.f}, {0, 0, 0}, {1.f, 1.f, 1.f}};
	constexpr uint32_t kQuadCount = 20'001u;
	for (uint32_t i = 0; i < kQuadCount; ++i)
		renderer.get2D().drawQuad({.transform = tr, .entityId = static_cast<int>(i)});
	renderer.get2D().endScene();
	const auto st = renderer.get2D().getStats();
	EXPECT_EQ(st.quadCount, kQuadCount);
	EXPECT_GE(st.drawCalls, 2u);

	renderer.shutdown();
	Log::invalidate();
}

TEST(Renderer2D, instancedLineBatch) {
	Log::init(owl::core::Log::Level::Off);
	owl::renderer::Renderer renderer{RenderAPI::Type::Null};
	renderer.init();
	const CameraEditor cam;
	renderer.get2D().resetStats();
	renderer.get2D().beginScene(cam);
	for (int i = 0; i < 100; ++i)
		renderer.get2D().drawLine({.point1 = {0, 0, 0}, .point2 = {1.f, 1.f, 0.f}, .entityId = i});
	renderer.get2D().endScene();
	const auto st = renderer.get2D().getStats();
	EXPECT_EQ(st.lineCount, 100u);
	EXPECT_EQ(st.quadCount, 0u);
	EXPECT_EQ(st.drawCalls, 1u);

	renderer.shutdown();
	Log::invalidate();
}

TEST(Renderer2D, fakeTextScene) {
	Log::init(owl::core::Log::Level::Off);
	auto app = owl::mkShared<Application>(
			AppParams{.renderer = RenderAPI::Type::Null, .hasGui = false, .useDebugging = false, .isDummy = true});
	const auto font = app->getFontLibrary().getDefaultFont();

	owl::renderer::Renderer renderer{RenderAPI::Type::Null};
	renderer.init();
	const CameraEditor cam;
	renderer.get2D().resetStats();
	renderer.get2D().beginScene(cam);
	renderer.get2D().drawString({.transform = Transform{owl::math::identity<float, 4>()}, .text = "", .font = nullptr});
	renderer.get2D().nextBatch();
	renderer.get2D().drawString(
			{.transform = Transform{owl::math::identity<float, 4>()}, .text = "bob\r\n", .font = font});
	renderer.get2D().endScene();
	const auto st = renderer.get2D().getStats();
	EXPECT_EQ(st.drawCalls, 1);
	EXPECT_EQ(st.quadCount, 3);
	EXPECT_EQ(st.getTotalIndexCount(), 18);
	EXPECT_EQ(st.getTotalVertexCount(), 12);

	renderer.shutdown();
	Application::invalidate();
	app.reset();
	Log::invalidate();
}

TEST(Renderer2D, utf8TextBeyondLatin1StaysOneDrawCall) {
	Log::init(owl::core::Log::Level::Off);
	auto app = owl::mkShared<Application>(
			AppParams{.renderer = RenderAPI::Type::Null, .hasGui = false, .useDebugging = false, .isDummy = true});
	const auto font = app->getFontLibrary().getDefaultFont();
	ASSERT_NE(font, nullptr);

	owl::renderer::Renderer renderer{RenderAPI::Type::Null};
	renderer.init();
	const CameraEditor cam;
	// 10 code points, half of them beyond U+00FF (œ Œ € ’ …), 1000 times; the space draws no quad.
	const std::string line = "\u0153uvre \u0152\u20AC\u2019\u2026";
	std::string text;
	for (int i = 0; i < 1000; ++i) text += line;
	renderer.get2D().resetStats();
	renderer.get2D().beginScene(cam);
	renderer.get2D().drawString({.transform = Transform{owl::math::identity<float, 4>()}, .text = text, .font = font});
	renderer.get2D().endScene();
	const auto st = renderer.get2D().getStats();
	EXPECT_EQ(st.quadCount, 9000u);
	EXPECT_EQ(st.drawCalls, 1u);

	renderer.shutdown();
	Application::invalidate();
	app.reset();
	Log::invalidate();
}

TEST(Renderer2D, laidOutTextStaysOneDrawCall) {
	Log::init(owl::core::Log::Level::Off);
	auto app = owl::mkShared<Application>(
			AppParams{.renderer = RenderAPI::Type::Null, .hasGui = false, .useDebugging = false, .isDummy = true});
	const auto font = app->getFontLibrary().getDefaultFont();
	ASSERT_NE(font, nullptr);

	owl::renderer::Renderer renderer{RenderAPI::Type::Null};
	renderer.init();
	const CameraEditor cam;
	std::string text;
	for (int i = 0; i < 1000; ++i) text += "abcd efghi ";
	const owl::data::fonts::TextLayout layout{.fontSize = 2.f,
											  .boxSize = {40.f, 20.f},
											  .horizontal = owl::data::fonts::HorizontalAlignment::Right,
											  .vertical = owl::data::fonts::VerticalAlignment::Top,
											  .wrap = true,
											  .fit = owl::data::fonts::TextFit::Shrink};
	renderer.get2D().resetStats();
	renderer.get2D().beginScene(cam);
	renderer.get2D().drawString(
			{.transform = Transform{owl::math::identity<float, 4>()}, .text = text, .font = font, .layout = layout});
	renderer.get2D().endScene();
	const auto st = renderer.get2D().getStats();
	EXPECT_EQ(st.quadCount, 9000u);
	EXPECT_EQ(st.drawCalls, 1u);

	renderer.shutdown();
	Application::invalidate();
	app.reset();
	Log::invalidate();
}

TEST(Renderer2D, cachedTextFollowsItsTextAndLayout) {
	Log::init(owl::core::Log::Level::Off);
	auto app = owl::mkShared<Application>(
			AppParams{.renderer = RenderAPI::Type::Null, .hasGui = false, .useDebugging = false, .isDummy = true});
	const auto font = app->getFontLibrary().getDefaultFont();
	ASSERT_NE(font, nullptr);

	owl::renderer::Renderer renderer{RenderAPI::Type::Null};
	renderer.init();
	const CameraEditor cam;
	const auto quadsOf = [&](const std::string& iText, const owl::data::fonts::TextLayout& iLayout) -> uint32_t {
		renderer.get2D().resetStats();
		renderer.get2D().beginScene(cam);
		renderer.get2D().drawString({.transform = Transform{owl::math::identity<float, 4>()},
									 .text = iText,
									 .font = font,
									 .layout = iLayout});
		renderer.get2D().endScene();
		return renderer.get2D().getStats().quadCount;
	};
	const owl::data::fonts::TextLayout free{};
	const owl::data::fonts::TextLayout clipped{.boxSize = {0.3f, 1.f},
											   .horizontal = owl::data::fonts::HorizontalAlignment::Left,
											   .fit = owl::data::fonts::TextFit::Clip};
	EXPECT_EQ(quadsOf("abc", free), 3u);
	EXPECT_EQ(quadsOf("abc", free), 3u);
	EXPECT_EQ(quadsOf("abcd", free), 4u);
	EXPECT_LT(quadsOf("abcd", clipped), 4u);
	EXPECT_EQ(quadsOf("abcd", free), 4u);
	EXPECT_EQ(quadsOf("", free), 0u);

	renderer.shutdown();
	Application::invalidate();
	app.reset();
	Log::invalidate();
}

TEST(Renderer2D, transientQuadsFlushEveryShapeTransientBatch) {
	Log::init(owl::core::Log::Level::Off);
	owl::renderer::Renderer renderer{RenderAPI::Type::Null};
	renderer.init();
	const CameraEditor cam;
	const Transform tr{{1.f, 2.f, 0.f}, {0, 0, 0}, {1.f, 1.f, 1.f}};
	for (const auto& [count, expectedCalls]: {std::pair{4096u, 1u}, std::pair{4097u, 2u}, std::pair{20'000u, 5u}}) {
		renderer.get2D().resetStats();
		renderer.get2D().beginScene(cam);
		for (uint32_t i = 0; i < count; ++i) renderer.get2D().drawQuad({.transform = tr});
		renderer.get2D().endScene();
		EXPECT_EQ(renderer.get2D().getStats().quadCount, count);
		EXPECT_EQ(renderer.get2D().getStats().drawCalls, expectedCalls);
	}

	renderer.shutdown();
	Log::invalidate();
}

TEST(Renderer2D, texturesKeepTheirSlotAcrossBatches) {
	Log::init(owl::core::Log::Level::Off);
	owl::renderer::Renderer renderer{RenderAPI::Type::Null};
	renderer.init();
	const CameraEditor cam;
	const owl::shared<Texture> texture =
			Texture2D::create(renderer.getDevice(), Texture2D::Specification{.size = {2, 2}});
	const owl::shared<Texture> other =
			Texture2D::create(renderer.getDevice(), Texture2D::Specification{.size = {2, 2}});
	renderer.get2D().resetStats();
	renderer.get2D().beginScene(cam);
	for (uint32_t i = 0; i < 100; ++i) {
		renderer.get2D().drawQuad({.transform = Transform{}, .texture = (i % 2) == 0 ? texture : other});
		if (i == 50)
			renderer.get2D().nextBatch();
	}
	renderer.get2D().drawRect({.transform = Transform{}});
	renderer.get2D().endScene();
	const auto st = renderer.get2D().getStats();
	EXPECT_EQ(st.quadCount, 100u);
	EXPECT_EQ(st.lineCount, 4u);
	EXPECT_EQ(st.drawCalls, 3u);

	renderer.shutdown();
	Log::invalidate();
}

TEST(Renderer2D, aScissorSplitsTheBatchAndIsLiftedByTheScene) {
	Log::init(owl::core::Log::Level::Off);
	owl::renderer::Renderer renderer{RenderAPI::Type::Null};
	renderer.init();
	const CameraOrtho cam(0, 800, 0, 600);
	renderer.get2D().resetStats();
	renderer.get2D().beginScene(cam);
	renderer.get2D().drawQuad({.transform = Transform{}});
	renderer.get2D().setScissor({.position = {10, 20}, .size = {100, 50}, .targetHeight = 600});
	renderer.get2D().drawQuad({.transform = Transform{}});
	renderer.get2D().clearScissor();
	renderer.get2D().drawQuad({.transform = Transform{}});
	renderer.get2D().endScene();
	const auto st = renderer.get2D().getStats();
	EXPECT_EQ(st.quadCount, 3u);
	// One batch before the rectangle, one inside it, one after.
	EXPECT_EQ(st.drawCalls, 3u);

	// A rectangle left set when the scene ends does not leak into the next one.
	renderer.get2D().resetStats();
	renderer.get2D().beginScene(cam);
	renderer.get2D().setScissor({.position = {0, 0}, .size = {1, 1}, .targetHeight = 600});
	renderer.get2D().drawQuad({.transform = Transform{}});
	renderer.get2D().endScene();
	renderer.get2D().beginScene(cam);
	renderer.get2D().drawQuad({.transform = Transform{}});
	renderer.get2D().endScene();
	EXPECT_EQ(renderer.get2D().getStats().quadCount, 2u);

	renderer.shutdown();
	Log::invalidate();
}

TEST(Renderer2D, depthTestDrawsWhatWasQueuedFirstAndEndsWithTheScene) {
	Log::init(owl::core::Log::Level::Off);
	owl::renderer::Renderer renderer{RenderAPI::Type::Null};
	renderer.init();
	const CameraEditor cam;
	const Transform tr{owl::math::identity<float, 4>()};
	renderer.get2D().resetStats();
	renderer.get2D().beginScene(cam);
	EXPECT_FALSE(renderer.get2D().isDepthTestEnabled());
	renderer.get2D().drawQuad({.transform = tr});
	renderer.get2D().setDepthTest(true);
	EXPECT_TRUE(renderer.get2D().isDepthTestEnabled());
	// The quad queued before the switch is drawn with the previous state, in a batch of its own.
	EXPECT_EQ(renderer.get2D().getStats().drawCalls, 1u);
	renderer.get2D().drawQuad({.transform = tr});
	renderer.get2D().setDepthTest(true);
	EXPECT_EQ(renderer.get2D().getStats().drawCalls, 1u);
	renderer.get2D().endScene();
	EXPECT_EQ(renderer.get2D().getStats().drawCalls, 2u);
	renderer.get2D().beginScene(cam);
	EXPECT_FALSE(renderer.get2D().isDepthTestEnabled());
	renderer.get2D().endScene();

	renderer.shutdown();
	Log::invalidate();
}

TEST(Renderer3D, surfaceLightSumsTheSkyTheSunsAndTheExposure) {
	Log::init(owl::core::Log::Level::Off);
	owl::renderer::Renderer renderer{RenderAPI::Type::Null};
	renderer.init();
	renderer.get3D().setLayerSun(false);
	renderer.get3D().setExposure(1.f);
	EnvironmentLighting sky;
	sky.intensity = 2.f;
	sky.ambient = owl::math::vec3{0.5f, 0.5f, 0.5f};
	renderer.get3D().setEnvironment(sky);
	const std::array<GpuLight, 2> lights{
			GpuLight{.directionType = {0.f, -1.f, 0.f, 0.f}, .color = {std::numbers::pi_v<float>, 0.f, 0.f, 0.f}},
			GpuLight{.directionType = {0.f, -1.f, 0.f, 1.f}, .color = {100.f, 100.f, 100.f, 0.f}}};
	renderer.get3D().setSceneLights(lights);
	// The ambient (0.5 x 2), and the directional light from straight above (pi / pi); the point light is left out.
	const auto up = renderer.get3D().getSurfaceLight({0.f, 1.f, 0.f});
	EXPECT_NEAR(up.x(), 2.f, 1e-4f);
	EXPECT_NEAR(up.y(), 1.f, 1e-4f);
	const auto down = renderer.get3D().getSurfaceLight({0.f, -1.f, 0.f});
	EXPECT_NEAR(down.x(), 1.f, 1e-4f);
	renderer.get3D().setExposure(0.5f);
	EXPECT_NEAR(renderer.get3D().getSurfaceLight({0.f, 1.f, 0.f}).x(), 1.f, 1e-4f);
	renderer.get3D().setSceneLights({});
	renderer.get3D().setEnvironment({});
	renderer.get3D().setLayerSun(true);
	renderer.shutdown();
	Log::invalidate();
}
