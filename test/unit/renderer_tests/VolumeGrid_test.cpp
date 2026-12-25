/**
 * @file VolumeGrid_test.cpp
 * @author Silmaen
 * @date 23/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <math/vectors.h>
#include <renderer/VolumePass.h>

#include <cstddef>
#include <cstdint>

using namespace owl;
using namespace owl::renderer;

TEST(VolumeGrid, StartsEmptyAndClampsItsResolution) {
	const VolumeGrid grid{1000};
	EXPECT_TRUE(grid.isEmpty());
	EXPECT_EQ(grid.getResolution(), g_maxVolumeGridResolution);
	EXPECT_EQ(grid.getCells().size(),
			  size_t{g_maxVolumeGridResolution} * g_maxVolumeGridResolution * g_maxVolumeGridResolution);
	EXPECT_FLOAT_EQ(grid.getTotal(), 0.f);
	EXPECT_EQ(VolumeGrid{0}.getResolution(), 2u);
}

TEST(VolumeGrid, APuffAddsDensityAroundItsCentreAndBumpsTheGeneration) {
	VolumeGrid grid{16};
	const auto before = grid.getGeneration();
	grid.inject({0.5f, 0.5f, 0.5f}, 0.25f, 2.f);
	EXPECT_FALSE(grid.isEmpty());
	EXPECT_GT(grid.getGeneration(), before);
	EXPECT_GT(grid.sample({0.5f, 0.5f, 0.5f}), grid.sample({0.65f, 0.5f, 0.5f}));
	EXPECT_GT(grid.sample({0.65f, 0.5f, 0.5f}), 0.f);
	EXPECT_FLOAT_EQ(grid.sample({0.95f, 0.95f, 0.95f}), 0.f);
	EXPECT_FLOAT_EQ(grid.sample({2.f, 2.f, 2.f}), 0.f);
	EXPECT_GT(grid.getTotal(), 0.f);
	const auto generation = grid.getGeneration();
	grid.inject({0.5f, 0.5f, 0.5f}, 0.f, 2.f);
	grid.inject({0.5f, 0.5f, 0.5f}, 0.25f, -1.f);
	EXPECT_EQ(grid.getGeneration(), generation);
}

TEST(VolumeGrid, TheVelocityCarriesTheDensity) {
	VolumeGrid grid{32};
	grid.inject({0.25f, 0.5f, 0.5f}, 0.1f, 3.f);
	const float before = grid.sample({0.25f, 0.5f, 0.5f});
	for (int step = 0; step < 10; ++step) grid.step({0.5f, 0.f, 0.f}, 0.f, 0.1f);
	EXPECT_LT(grid.sample({0.25f, 0.5f, 0.5f}), before * 0.2f);
	EXPECT_GT(grid.sample({0.75f, 0.5f, 0.5f}), before * 0.5f);
}

TEST(VolumeGrid, TheDensityFadesByHalfPerHalfLifeAndEndsEmpty) {
	VolumeGrid grid{16};
	grid.inject({0.5f, 0.5f, 0.5f}, 0.3f, 4.f);
	const float total = grid.getTotal();
	grid.step({0.f, 0.f, 0.f}, 10.f, 10.f);
	EXPECT_NEAR(grid.getTotal(), total * 0.5f, total * 0.01f);
	for (int step = 0; step < 60 && !grid.isEmpty(); ++step) grid.step({0.f, 0.f, 0.f}, 1.f, 1.f);
	EXPECT_TRUE(grid.isEmpty());
	EXPECT_FLOAT_EQ(grid.getTotal(), 0.f);
}

TEST(VolumeGrid, WhatLeavesTheGridIsLostAndClearEmptiesIt) {
	VolumeGrid grid{16};
	grid.inject({0.9f, 0.5f, 0.5f}, 0.1f, 2.f);
	for (int step = 0; step < 20; ++step) grid.step({1.f, 0.f, 0.f}, 0.f, 0.2f);
	EXPECT_TRUE(grid.isEmpty());
	grid.inject({0.5f, 0.5f, 0.5f}, 0.2f, 2.f);
	grid.clear();
	EXPECT_TRUE(grid.isEmpty());
	EXPECT_FLOAT_EQ(grid.getTotal(), 0.f);
}
