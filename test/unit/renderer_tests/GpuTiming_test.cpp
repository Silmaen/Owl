/**
 * @file GpuTiming_test.cpp
 * @author Silmaen
 * @date 05/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <renderer/Renderer.h>

#include <renderer/gpu/RenderDevice.h>

TEST(GpuTiming, NullBackendIsNoOp) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	owl::renderer::Renderer renderer{owl::renderer::gpu::RenderAPI::Type::Null};
	EXPECT_FALSE(renderer.getDevice().hasGpuTimestamps());
	renderer.getDevice().setGpuTimestampsEnabled(true);
	renderer.getDevice().beginFrame();
	EXPECT_EQ(renderer.getDevice().getGpuFrameId(), 0u);
	renderer.getDevice().endFrame();
	EXPECT_TRUE(renderer.getDevice().popGpuFrameTimings().empty());
	renderer.getDevice().setVSync(false);
	EXPECT_EQ(renderer.getDevice().getPresentMode(), "none");
	EXPECT_EQ(renderer.getDevice().getDeviceName(), "none");
	const auto counters = renderer.getDevice().getRenderCounters();
	EXPECT_EQ(counters.submits, 0u);
	EXPECT_EQ(counters.queueWaitIdles, 0u);
	EXPECT_EQ(counters.deviceWaitIdles, 0u);
	EXPECT_EQ(counters.fenceWaits, 0u);
	EXPECT_DOUBLE_EQ(counters.paceWaitMs, 0.0);
	renderer.getDevice().setGpuTimestampsEnabled(false);
	EXPECT_FALSE(renderer.getDevice().hasGpuTimestamps());
	EXPECT_TRUE(renderer.getDevice().popGpuFrameTimings().empty());
	EXPECT_EQ(renderer.getDevice().getPresentMode(), "none");
	owl::core::Log::invalidate();
}
