/**
 * @file DynamicResolution_test.cpp
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <renderer/DynamicResolution.h>

#include <cstdint>
#include <limits>

using namespace owl::renderer;
using Dyn = DynamicResolution;

namespace {
constexpr float g_target = 16.f;

// Feed the same GPU time a number of frames, count the steps.
auto feed(Dyn& ioController, const double iGpuMs, const uint32_t iFrames) -> uint32_t {
	uint32_t steps = 0;
	for (uint32_t frame = 0; frame < iFrames; ++frame) {
		if (ioController.update(iGpuMs, g_target))
			++steps;
	}
	return steps;
}
}// namespace

TEST(DynamicResolution, holdsTheScaleInsideTheBand) {
	Dyn controller;
	EXPECT_FLOAT_EQ(controller.getScale(), 1.f);
	// Between the up share and the target: no step either way, however long.
	EXPECT_EQ(feed(controller, 14.0, 500), 0u);
	EXPECT_FLOAT_EQ(controller.getScale(), 1.f);
	// Under the target at full scale: nothing above 1.
	EXPECT_EQ(feed(controller, 4.0, 500), 0u);
	EXPECT_FLOAT_EQ(controller.getScale(), 1.f);
}

TEST(DynamicResolution, stepsDownAfterFramesOverTheTarget) {
	Dyn controller;
	EXPECT_EQ(feed(controller, 20.0, Dyn::g_downFrames - 1), 0u);
	// One frame back in budget starts the count over.
	EXPECT_EQ(feed(controller, 15.0, 1), 0u);
	EXPECT_EQ(feed(controller, 20.0, Dyn::g_downFrames - 1), 0u);
	EXPECT_EQ(feed(controller, 20.0, 1), 1u);
	EXPECT_FLOAT_EQ(controller.getScale(), 1.f - Dyn::g_step);
	// The frames after a step settle before they count.
	EXPECT_EQ(feed(controller, 20.0, Dyn::g_settleFrames + Dyn::g_downFrames - 1), 0u);
	EXPECT_EQ(feed(controller, 20.0, 1), 1u);
	EXPECT_FLOAT_EQ(controller.getScale(), 1.f - 2.f * Dyn::g_step);
}

TEST(DynamicResolution, stopsAtTheFloor) {
	Dyn controller;
	feed(controller, 100.0, 1000);
	EXPECT_FLOAT_EQ(controller.getScale(), Dyn::g_floor);
	EXPECT_EQ(feed(controller, 100.0, 100), 0u);
}

TEST(DynamicResolution, stepsBackUpWhenWellUnderTheTarget) {
	Dyn controller;
	controller.reset(0.6f);
	EXPECT_FLOAT_EQ(controller.getScale(), 0.6f);
	EXPECT_EQ(feed(controller, 10.0, Dyn::g_upFrames - 1), 0u);
	EXPECT_EQ(feed(controller, 10.0, 1), 1u);
	EXPECT_FLOAT_EQ(controller.getScale(), 0.65f);
	feed(controller, 10.0, 1000);
	EXPECT_FLOAT_EQ(controller.getScale(), 1.f);
}

TEST(DynamicResolution, ignoresMissingTimesAndTargets) {
	Dyn controller;
	EXPECT_FALSE(controller.update(50.0, 0.f));
	EXPECT_FALSE(controller.update(0.0, g_target));
	EXPECT_FALSE(controller.update(std::numeric_limits<double>::quiet_NaN(), g_target));
	EXPECT_EQ(feed(controller, 20.0, Dyn::g_downFrames - 1), 0u);
	EXPECT_FALSE(controller.update(std::numeric_limits<double>::infinity(), g_target));
	controller.reset(0.33f);
	EXPECT_FLOAT_EQ(controller.getScale(), 0.5f);
	controller.reset(3.f);
	EXPECT_FLOAT_EQ(controller.getScale(), 1.f);
}
