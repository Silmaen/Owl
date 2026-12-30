/**
 * @file PresentMode_test.cpp
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <renderer/gpu/PresentMode.h>

using namespace owl::renderer::gpu;

TEST(PresentMode, AutoFollowsTheVerticalSynchronisation) {
	constexpr PresentModeOffer all{.mailbox = true, .immediate = true};
	EXPECT_EQ(choosePresentMode(PresentMode::Auto, true, false, all), PresentMode::Fifo);
	EXPECT_EQ(choosePresentMode(PresentMode::Auto, true, true, all), PresentMode::Mailbox);
	EXPECT_EQ(choosePresentMode(PresentMode::Auto, false, false, all), PresentMode::Immediate);
	EXPECT_EQ(choosePresentMode(PresentMode::Auto, false, false, {.mailbox = true, .immediate = false}),
			  PresentMode::Mailbox);
}

TEST(PresentMode, AModeTheSurfaceLacksFallsBackTowardsFifo) {
	constexpr PresentModeOffer all{.mailbox = true, .immediate = true};
	EXPECT_EQ(choosePresentMode(PresentMode::Fifo, false, true, all), PresentMode::Fifo);
	EXPECT_EQ(choosePresentMode(PresentMode::Mailbox, true, false, all), PresentMode::Mailbox);
	EXPECT_EQ(choosePresentMode(PresentMode::Immediate, true, false, all), PresentMode::Immediate);
	EXPECT_EQ(choosePresentMode(PresentMode::Immediate, true, false, {.mailbox = true, .immediate = false}),
			  PresentMode::Mailbox);
	EXPECT_EQ(choosePresentMode(PresentMode::Immediate, true, false, {}), PresentMode::Fifo);
	EXPECT_EQ(choosePresentMode(PresentMode::Mailbox, false, false, {.mailbox = false, .immediate = true}),
			  PresentMode::Fifo);
}

TEST(PresentMode, NamesAreReadInAnyCase) {
	EXPECT_EQ(parsePresentMode("Mailbox"), PresentMode::Mailbox);
	EXPECT_EQ(parsePresentMode("fifo"), PresentMode::Fifo);
	EXPECT_EQ(parsePresentMode("IMMEDIATE"), PresentMode::Immediate);
	EXPECT_EQ(parsePresentMode("auto"), PresentMode::Auto);
	EXPECT_FALSE(parsePresentMode("triple").has_value());
	for (const auto mode: {PresentMode::Auto, PresentMode::Fifo, PresentMode::Mailbox, PresentMode::Immediate})
		EXPECT_EQ(parsePresentMode(presentModeName(mode)), mode);
}
