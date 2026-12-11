/**
 * @file RendererTexture_test.cpp
 * @author Silmaen
 * @date 09/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <renderer/Renderer.h>

#include <string>

using namespace owl::renderer;

TEST(RendererTexture, AReferenceIsLoadedOnceAndShared) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	Renderer renderer{gpu::RenderAPI::Type::Null};
	EXPECT_EQ(renderer.getTexture(""), nullptr);
	const auto path =
			"pat:" + (owl::test::getTestAssetsPath("renderer_tests") / "textures" / "mario.png").generic_string();
	const auto first = renderer.getTexture(path);
	ASSERT_NE(first, nullptr);
	EXPECT_EQ(renderer.getTexture(path), first);
	owl::core::Log::invalidate();
}
