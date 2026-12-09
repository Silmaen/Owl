/**
 * @file TextureLibrary_test.cpp
 * @author Silmaen
 * @date 03/07/2024
 * Copyright (c) 2024 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <app/Application.h>
#include <renderer/Renderer.h>
#include <renderer/gpu/RenderDevice.h>

using namespace owl::renderer;
using namespace owl::renderer::gpu;
using namespace owl::core;
using namespace owl::app;

TEST(TextureLibrary, creation) {
	Log::init(Log::Level::Off);
	owl::renderer::Renderer renderer{RenderAPI::Type::Null};
	const AppParams params{.name = "super boby",
						   .assetsPattern = "test/unit/test_helper/assets/renderer_tests",
						   .renderer = RenderAPI::Type::Null,
						   .hasGui = false,
						   .isDummy = true};
	auto app = owl::mkShared<Application>(params);
	auto& lib = app->getRenderer().getTextureLibrary();
	{
		EXPECT_FALSE(lib.exists("bob"));
		lib.load("CheckerBoard");
		lib.load("CheckerBoard");
		EXPECT_TRUE(lib.exists("CheckerBoard"));
		EXPECT_EQ(lib.get("bob"), nullptr);
		EXPECT_NE(lib.get("CheckerBoard"), nullptr);
	}
	{
		auto bob = Texture2D::create(renderer.getDevice(),
									 Texture2D::Specification{.size = {1, 1}, .format = ImageFormat::Rgb8});
		lib.add("checkerboard", bob);
		lib.add("superbob", bob);
		EXPECT_TRUE(lib.exists("superbob"));
	}
	Application::invalidate();
	app.reset();
	Log::invalidate();
}
