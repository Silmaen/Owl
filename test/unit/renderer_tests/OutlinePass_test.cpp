/**
 * @file OutlinePass_test.cpp
 * @author Silmaen
 * @date 10/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <renderer/OutlinePass.h>
#include <renderer/Renderer.h>

using namespace owl::renderer;

TEST(OutlinePass, AnOutlineWithoutAMaskDrawsNothing) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	Renderer renderer{gpu::RenderAPI::Type::Null};
	OutlinePass pass{renderer};
	EXPECT_NO_THROW(pass.draw({}));
	pass.init();
	const OutlineInputs inputs;
	EXPECT_EQ(inputs.mask, nullptr);
	EXPECT_NO_THROW(pass.draw(inputs));
	pass.shutdown();
	EXPECT_NO_THROW(pass.draw(inputs));
	owl::core::Log::invalidate();
}
