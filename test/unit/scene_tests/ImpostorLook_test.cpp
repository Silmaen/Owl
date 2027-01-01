/**
 * @file ImpostorLook_test.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <math/matrixCreation.h>
#include <math/vectors.h>
#include <renderer/MeshMerge.h>
#include <scene/render/ImpostorLook.h>

#include <array>
#include <cstddef>
#include <cstdint>

using namespace owl;
using owl::renderer::packPartLook;
using owl::scene::render::boundingArea;
using owl::scene::render::ImpostorLook;

TEST(ImpostorLook, OnePartGivesItsOwnLook) {
	ImpostorLook card;
	card.setAreas({3.f});
	const std::array looks{packPartLook({0.37f, 0.6f, 0.2f})};
	EXPECT_TRUE(card.update(looks));
	EXPECT_EQ(card.getLook(), looks[0]);
}

TEST(ImpostorLook, PartsWithoutLookGiveNone) {
	ImpostorLook card;
	card.setAreas({1.f, 2.f});
	card.update(std::array{0U, 0U});
	EXPECT_EQ(card.getLook(), 0U);
}

TEST(ImpostorLook, WeighsThePartsByTheirArea) {
	ImpostorLook card;
	card.setAreas({1.f, 3.f});
	card.update(std::array{packPartLook({1.f, 1.f, 0.f}), packPartLook({0.f, 0.f, 1.f})});
	// A quarter of the light of a full glow is that of a glow of one half.
	EXPECT_EQ(card.getLook(), packPartLook({0.5f, 0.25f, 0.75f}));
}

TEST(ImpostorLook, PartsWithoutAreaGiveNone) {
	ImpostorLook card;
	card.setAreas({0.f});
	card.update(std::array{packPartLook({1.f, 1.f, 1.f})});
	EXPECT_EQ(card.getLook(), 0U);
}

TEST(ImpostorLook, ComputesAgainOnlyOnAChange) {
	ImpostorLook card;
	card.setAreas({1.f, 1.f});
	std::array looks{packPartLook({0.f, 0.4f, 0.f}), 0U};
	EXPECT_TRUE(card.update(looks));
	EXPECT_FALSE(card.update(looks));
	looks[1] = looks[0];
	EXPECT_TRUE(card.update(looks));
	EXPECT_EQ(card.getLook(), looks[0]);
	// Other parts under the same looks.
	card.setAreas({2.f, 1.f});
	EXPECT_TRUE(card.update(looks));
	EXPECT_FALSE(card.update(looks));
}

TEST(ImpostorLook, TheAreaFollowsTheScaleOfThePart) {
	auto transform = math::identity<float, 4>();
	EXPECT_FLOAT_EQ(boundingArea({-1.f, 0.f, 0.f}, {1.f, 1.f, 3.f}, transform), 11.f);
	for (size_t axis = 0; axis < 3; ++axis) transform(axis, axis) = 2.f;
	EXPECT_FLOAT_EQ(boundingArea({-1.f, 0.f, 0.f}, {1.f, 1.f, 3.f}, transform), 44.f);
}
