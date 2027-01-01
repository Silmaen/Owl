/**
 * @file AssemblyFlex_test.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <math/linAlgebra.h>
#include <math/trigonometry.h>
#include <renderer/MeshMerge.h>
#include <scene/render/AssemblyFlex.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

using namespace owl;
using namespace owl::scene::render;

namespace {

// A root and parts one metre thick, one above the other.
auto makeChain(const uint32_t iCount) -> std::vector<FlexLink> {
	std::vector<FlexLink> links(iCount);
	for (uint32_t index = 0; index < iCount; ++index)
		links[index] = {.id = index + 1,
						.parent = index == 0 ? 0 : index - 1,
						.place = {0.f, static_cast<float>(index), 0.f},
						.size = 1.f,
						.radius = 0.5f};
	return links;
}

// The turn of a part about Z, in degrees.
auto turnOf(const AssemblyFlex& iFlex, const size_t iIndex) -> float {
	const auto& rotation = iFlex.getBends()[iIndex].rotation;
	return math::degrees(2.f * std::atan2(rotation.z(), rotation.w()));
}

void run(AssemblyFlex& ioFlex, const FlexSettings& iSettings, const double iSeconds, const int iSteps) {
	for (int step = 0; step < iSteps; ++step) ioFlex.step(iSettings, iSeconds / iSteps);
}

constexpr FlexSettings g_settings{.flexibility = 2.f, .maxBend = 30.f};

}// namespace

TEST(AssemblyFlex, NoLoadGivesNoBend) {
	AssemblyFlex flex;
	flex.setLinks(makeChain(3));
	EXPECT_FALSE(flex.step(g_settings, 0.1));
	EXPECT_FLOAT_EQ(flex.getReach(), 0.f);
	for (const auto& bend: flex.getBends()) EXPECT_EQ(bend, renderer::PartBend{});
}

TEST(AssemblyFlex, AConstantTorqueBendsTheSameWhateverTheStep) {
	std::vector<float> early;
	for (const int steps: {1, 7, 240}) {
		AssemblyFlex flex;
		flex.setLinks(makeChain(2));
		flex.setLoad(1, {0.f, 0.f, 0.f}, {0.f, 0.f, 1000.f});
		run(flex, g_settings, 0.2, steps);
		early.push_back(turnOf(flex, 1));
		run(flex, g_settings, 10.0, steps);
		// Against the torque that holds the part: two degrees for 1 kN m, at rest.
		EXPECT_NEAR(turnOf(flex, 1), -2.f, 1e-3f);
		EXPECT_FALSE(flex.step(g_settings, 0.1));
		// A frame without time moves nothing, a long one neither.
		EXPECT_FALSE(flex.step(g_settings, 0.0));
		EXPECT_FALSE(flex.step(g_settings, 1e6));
	}
	EXPECT_LT(early[0], 0.f);
	EXPECT_NEAR(early[1], early[0], 1e-3f);
	EXPECT_NEAR(early[2], early[0], 1e-3f);
}

TEST(AssemblyFlex, TheForceTurnsThePartAboutTheHingeHalfway) {
	AssemblyFlex flex;
	flex.setLinks(makeChain(2));
	// The parent pushes the part towards +X half a metre above the hinge: the part lags, leaning to -X.
	flex.setLoad(1, {2000.f, 0.f, 0.f}, {0.f, 0.f, 0.f});
	run(flex, g_settings, 10.0, 10);
	EXPECT_NEAR(turnOf(flex, 1), 2.f, 1e-3f);
	const auto matrix = renderer::toMatrix(flex.getBends()[1]);
	const auto hinge = matrix * math::vec4{0.f, 0.5f, 0.f, 1.f};
	EXPECT_NEAR(hinge.x(), 0.f, 1e-5f);
	EXPECT_NEAR(hinge.y(), 0.5f, 1e-5f);
	EXPECT_LT((matrix * math::vec4{0.f, 1.f, 0.f, 1.f}).x(), -0.01f);
}

TEST(AssemblyFlex, TheTurnsAddUpDownTheChainToTheLimit) {
	AssemblyFlex flex;
	flex.setLinks(makeChain(6));
	for (size_t index = 1; index < 6; ++index) flex.setLoad(index, {0.f, 0.f, 0.f}, {0.f, 0.f, 1000.f});
	run(flex, g_settings, 10.0, 10);
	EXPECT_EQ(flex.getBends()[0], renderer::PartBend{});
	EXPECT_NEAR(turnOf(flex, 2), -4.f, 1e-2f);
	EXPECT_NEAR(turnOf(flex, 5), -10.f, 1e-2f);
	EXPECT_GT(flex.getReach(), 0.1f);
	run(flex, {.flexibility = 2.f, .maxBend = 5.f}, 10.0, 10);
	EXPECT_NEAR(turnOf(flex, 2), -4.f, 1e-2f);
	EXPECT_NEAR(turnOf(flex, 3), -5.f, 1e-2f);
	EXPECT_NEAR(turnOf(flex, 5), -5.f, 1e-2f);
}

TEST(AssemblyFlex, AThickerLinkIsStifferByItsCube) {
	auto links = makeChain(2);
	links[0].size = 4.f;
	links[1].size = 2.f;
	AssemblyFlex flex;
	flex.setLinks(links);
	flex.setLoad(1, {0.f, 0.f, 0.f}, {0.f, 0.f, 8000.f});
	run(flex, g_settings, 10.0, 10);
	EXPECT_NEAR(turnOf(flex, 1), -2.f, 1e-3f);
}

TEST(AssemblyFlex, ADetachedPartStopsCountingAndTheOthersKeepTheirBend) {
	AssemblyFlex flex;
	auto links = makeChain(3);
	// A third part on the root, listed before the chain that stays.
	links.insert(links.begin() + 1,
				 FlexLink{.id = 9, .parent = 0, .place = {1.f, 0.f, 0.f}, .size = 1.f, .radius = 0.5f});
	links[2].parent = 0;
	links[3].parent = 2;
	flex.setLinks(links);
	for (size_t index = 1; index < 4; ++index) flex.setLoad(index, {0.f, 0.f, 0.f}, {0.f, 0.f, 1000.f});
	run(flex, g_settings, 10.0, 10);
	ASSERT_NEAR(turnOf(flex, 3), -4.f, 1e-2f);
	flex.setLinks(makeChain(3));
	EXPECT_FALSE(flex.step(g_settings, 0.0));
	ASSERT_EQ(flex.getBends().size(), 3u);
	EXPECT_NEAR(turnOf(flex, 1), -2.f, 1e-2f);
	EXPECT_NEAR(turnOf(flex, 2), -4.f, 1e-2f);
	flex.clearLoads();
	run(flex, g_settings, 10.0, 10);
	EXPECT_FLOAT_EQ(flex.getReach(), 0.f);
}
