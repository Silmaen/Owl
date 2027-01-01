/**
 * @file PlanetSurfaceCache_test.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <gtest/gtest.h>

#include <scene/component/Planet.h>

#include <cstdint>
#include <memory>

using namespace owl;

TEST(PlanetSurfaceCache, EqualPlanetsShareOneSurface) {
	scene::component::Planet first;
	first.seed = 910001;
	scene::component::Planet second;
	second.seed = 910001;
	const auto* surface = first.getSurface().get();
	ASSERT_NE(surface, nullptr);
	EXPECT_EQ(second.getSurface().get(), surface);
}

TEST(PlanetSurfaceCache, ASeedASettingOrRiversMakeAnotherSurface) {
	scene::component::Planet planet;
	planet.seed = 910002;
	const auto* surface = planet.getSurface().get();
	ASSERT_NE(surface, nullptr);

	scene::component::Planet otherSeed;
	otherSeed.seed = 910003;
	EXPECT_NE(otherSeed.getSurface().get(), surface);

	scene::component::Planet otherSetting;
	otherSetting.seed = 910002;
	otherSetting.settings.heightScale = 90.f;
	EXPECT_NE(otherSetting.getSurface().get(), surface);

	scene::component::Planet withRiver;
	withRiver.seed = 910002;
	withRiver.m_runtime.rivers.emplace_back().points = {math::vec3d{0.0, 1.0, 0.0}, math::vec3d{0.6, 0.8, 0.0}};
	withRiver.m_runtime.riverRevision = 1;
	EXPECT_NE(withRiver.getSurface().get(), surface);
}

TEST(PlanetSurfaceCache, ASurfaceNoOneUsesIsReleasedWhenOlderThanTheKeptOnes) {
	weak<const renderer::PlanetSurface> first;
	for (uint64_t seed = 910010; seed < 910016; ++seed) {
		const auto surface = scene::component::buildPlanetSurface("", seed, 16, renderer::PlanetSettings{});
		if (seed == 910010)
			first = surface;
	}
	EXPECT_TRUE(first.expired());
}
