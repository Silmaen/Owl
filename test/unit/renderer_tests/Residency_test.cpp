/**
 * @file Residency_test.cpp
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <renderer/QualitySettings.h>
#include <renderer/Residency.h>

#include <cstdint>

using namespace owl;
using namespace owl::renderer;

namespace {

const ResidencyPolicy g_policy{.farPixels = 32.f, .nearFactor = 1.5f, .farSeconds = 2.0, .loadsPerUpdate = 1};
constexpr double g_frame = 1.0 / 60.0;

// Play frames of a resource seen at a size, from a time; returns the time after them.
auto play(ResidencyManager& ioManager, const ResidencyManager::Id iId, const float iPixels, double iNow,
		  const uint32_t iFrames) -> double {
	for (uint32_t frame = 0; frame < iFrames; ++frame) {
		ioManager.report(iId, iPixels, iNow);
		ioManager.update(iNow);
		iNow += g_frame;
	}
	return iNow;
}

}// namespace

TEST(Residency, aDisabledPolicyKeepsEverything) {
	ResidencyManager manager;
	EXPECT_FALSE(ResidencyPolicy{}.isEnabled());
	play(manager, 1, 1.f, 0.0, 600);
	EXPECT_EQ(manager.getResidency(1), Residency::Full);
	EXPECT_EQ(manager.getResidency(99), Residency::Full);
}

TEST(Residency, aSmallBodyIsReleasedAfterItsSeconds) {
	ResidencyManager manager;
	manager.setPolicy(g_policy);
	double now = play(manager, 1, 200.f, 0.0, 10);
	EXPECT_EQ(manager.getResidency(1), Residency::Full);
	now = play(manager, 1, 10.f, now, 60);
	EXPECT_EQ(manager.getResidency(1), Residency::Full);
	play(manager, 1, 10.f, now, 90);
	EXPECT_EQ(manager.getResidency(1), Residency::Far);
	EXPECT_EQ(manager.getStats().releases, 1u);
}

TEST(Residency, aBodyFirstSeenTinyStartsFar) {
	ResidencyManager manager;
	manager.setPolicy(g_policy);
	manager.report(1, 4.f, 0.0);
	EXPECT_EQ(manager.getResidency(1), Residency::Far);
	manager.report(2, 400.f, 0.0);
	EXPECT_EQ(manager.getResidency(2), Residency::Full);
}

TEST(Residency, aBodyComesBackAboveTheNearSizeOnly) {
	ResidencyManager manager;
	manager.setPolicy(g_policy);
	double now = play(manager, 1, 4.f, 0.0, 2);
	ASSERT_EQ(manager.getResidency(1), Residency::Far);
	// Between the far and the near sizes, a far body stays far (no flicker).
	now = play(manager, 1, 40.f, now, 30);
	EXPECT_EQ(manager.getResidency(1), Residency::Far);
	play(manager, 1, 50.f, now, 1);
	EXPECT_EQ(manager.getResidency(1), Residency::Full);
	EXPECT_EQ(manager.getStats().restores, 1u);
}

TEST(Residency, aBodyNoViewDrawsIsReleasedToo) {
	ResidencyManager manager;
	manager.setPolicy(g_policy);
	double now = play(manager, 1, 500.f, 0.0, 2);
	for (uint32_t frame = 0; frame < 150; ++frame, now += g_frame) manager.update(now);
	EXPECT_EQ(manager.getResidency(1), Residency::Far);
}

TEST(Residency, theLargestBodiesComeBackFirstAFewAFrame) {
	ResidencyManager manager;
	manager.setPolicy(g_policy);
	for (ResidencyManager::Id id = 1; id <= 3; ++id) manager.report(id, 1.f, 0.0);
	manager.update(0.0);
	manager.report(1, 100.f, 0.1);
	manager.report(2, 900.f, 0.1);
	manager.report(3, 300.f, 0.1);
	manager.update(0.1);
	EXPECT_EQ(manager.getResidency(2), Residency::Full);
	EXPECT_EQ(manager.getResidency(1), Residency::Far);
	EXPECT_EQ(manager.getResidency(3), Residency::Far);
	for (ResidencyManager::Id id = 1; id <= 3; ++id) manager.report(id, 500.f, 0.2);
	manager.update(0.2);
	EXPECT_EQ(manager.getStats().full, 2u);
}

TEST(Residency, theBudgetReleasesTheLeastRecentlySeenFirst) {
	ResidencyManager manager;
	manager.setPolicy({.farPixels = 32.f, .farSeconds = 100.0, .budgetBytes = 250});
	// Three bodies of 100 bytes whole, 10 far: the one seen above the far size the longest ago goes first.
	for (ResidencyManager::Id id = 1; id <= 3; ++id) {
		manager.report(id, 500.f, 0.0);
		manager.setBytes(id, 100, 10);
	}
	manager.update(0.0);
	manager.report(1, 40.f, 1.0);
	manager.report(3, 40.f, 1.0);
	manager.update(1.0);
	manager.report(3, 40.f, 2.0);
	manager.update(2.0);
	EXPECT_EQ(manager.getResidency(1), Residency::Full);
	EXPECT_EQ(manager.getResidency(2), Residency::Far);
	EXPECT_EQ(manager.getResidency(3), Residency::Full);
	const auto stats = manager.getStats();
	EXPECT_EQ(stats.residentBytes, 210u);
	EXPECT_EQ(stats.releasedBytes, 90u);
}

TEST(Residency, theBudgetNeverReleasesABodyNearTheView) {
	ResidencyManager manager;
	manager.setPolicy({.budgetBytes = 50});
	manager.report(1, 500.f, 0.0);
	manager.setBytes(1, 100, 10);
	manager.update(0.0);
	EXPECT_EQ(manager.getResidency(1), Residency::Full);
	manager.report(1, 2.f, 1.0);
	manager.update(1.0);
	EXPECT_EQ(manager.getResidency(1), Residency::Far);
}

TEST(Residency, switchingThePolicyOffBringsEverythingBack) {
	ResidencyManager manager;
	manager.setPolicy(g_policy);
	manager.report(1, 1.f, 0.0);
	ASSERT_EQ(manager.getResidency(1), Residency::Far);
	manager.setPolicy({});
	EXPECT_EQ(manager.getResidency(1), Residency::Full);
}

TEST(Residency, aResourceNotReportedIsForgotten) {
	ResidencyManager manager;
	manager.setPolicy(g_policy);
	manager.report(1, 1.f, 0.0);
	manager.update(ResidencyManager::g_forgetSeconds + 1.0);
	EXPECT_EQ(manager.getStats().resources, 0u);
}
