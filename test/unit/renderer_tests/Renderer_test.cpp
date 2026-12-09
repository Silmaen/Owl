/**
 * @file Renderer_test.cpp
 * @author Silmaen
 * @date 03/08/2023
 * Copyright (c) 2023 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <renderer/ColorEncoder.h>
#include <renderer/Renderer.h>

using namespace owl::renderer;
using namespace owl::renderer::gpu;

TEST(Renderer, creation) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	// The test checks init() without a render API: a renderer on an unknown API.
	Renderer none{RenderAPI::Type{255}};
	EXPECT_EQ(none.getState(), Renderer::State::Created);
	none.init();
	EXPECT_EQ(none.getState(), Renderer::State::Error);
	owl::renderer::Renderer renderer{RenderAPI::Type::Null};
	renderer.init();
	EXPECT_EQ(renderer.getState(), Renderer::State::Running);
	renderer.onWindowResized(800, 600);
	renderer.shutdown();
	EXPECT_EQ(renderer.getState(), Renderer::State::Stopped);

	owl::core::Log::invalidate();
}

TEST(Renderer, fakeScene) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	owl::renderer::Renderer renderer{RenderAPI::Type::Null};
	renderer.init();
	EXPECT_EQ(renderer.getState(), Renderer::State::Running);
	const CameraOrtho cam(0, 0, 800, 600);
	EXPECT_NO_THROW(renderer.beginScene(cam));
	EXPECT_NO_THROW(renderer.endScene());
	renderer.shutdown();
	owl::core::Log::invalidate();
}

TEST(Renderer, encodesTheSceneColourWithEachToneMapping) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	owl::renderer::Renderer renderer{RenderAPI::Type::Null};
	renderer.init();
	const auto texture = Texture2D::create(renderer.getDevice(),
										   Texture2D::Specification{.size = {1, 1}, .format = ImageFormat::Rgba8});
	for (const auto tone: {ToneMapping::None, ToneMapping::PbrNeutral, ToneMapping::Aces})
		EXPECT_NO_THROW(renderer.getColorEncoder().draw(texture, tone));
	EXPECT_NO_THROW(renderer.getColorEncoder().draw(nullptr, ToneMapping::None));
	EXPECT_EQ(renderer.getRenderGraph().getPooledTargetCount(), 0);
	renderer.shutdown();
	owl::core::Log::invalidate();
}

TEST(Renderer, cameraToneMappingDefaultsToNone) {
	CameraOrtho camera(0, 1, 0, 1);
	EXPECT_EQ(camera.getToneMapping(), ToneMapping::None);
	camera.setToneMapping(ToneMapping::Aces);
	EXPECT_EQ(camera.getToneMapping(), ToneMapping::Aces);
}
