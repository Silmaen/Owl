/**
 * @file DecalPass_test.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <math/matrixCreation.h>
#include <renderer/DecalPass.h>
#include <renderer/Renderer.h>
#include <renderer/gpu/RenderDevice.h>
#include <renderer/gpu/Texture.h>

using namespace owl;
using namespace owl::renderer;

namespace {
class DecalPassTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		mp_renderer = mkUniq<Renderer>(gpu::RenderAPI::Type::Null);
		mp_renderer->getDevice().init();
		mp_renderer->getDecal().init();
	}

	void TearDown() override {
		mp_renderer->getDecal().shutdown();
		mp_renderer.reset();
		core::Log::invalidate();
	}

	[[nodiscard]] auto depth() const -> shared<gpu::Texture2D> {
		return gpu::Texture2D::create(mp_renderer->getDevice(),
									  gpu::Texture2D::Specification{.size = {4, 4}, .format = gpu::ImageFormat::Rgba8});
	}

	/// The renderer of the test, created in SetUp.
	uniq<Renderer> mp_renderer;
};
}// namespace

TEST_F(DecalPassTest, aDecalNeedsTheSceneDepth) {
	auto& pass = mp_renderer->getDecal();
	EXPECT_FALSE(pass.draw({}));
	EXPECT_EQ(pass.getDrawCount(), 0u);
	EXPECT_TRUE(pass.draw({.sceneDepth = depth(), .image = nullptr, .frameSize = {4, 4}, .entityId = 3}));
	EXPECT_TRUE(pass.draw({.sceneDepth = depth(), .image = depth(), .tint = {1.f, 0.f, 0.f, 0.5f}}));
	EXPECT_EQ(pass.getDrawCount(), 2u);
	pass.resetStats();
	EXPECT_EQ(pass.getDrawCount(), 0u);
}
