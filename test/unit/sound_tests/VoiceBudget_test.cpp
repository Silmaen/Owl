/**
 * @file VoiceBudget_test.cpp
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <sound/VoiceBudget.h>

#include <vector>

using namespace owl;
using namespace owl::sound;

TEST(VoiceBudget, AudibilityFollowsTheInverseDistanceOfOpenAl) {
	const math::vec3f listener{0.f, 0.f, 0.f};
	EXPECT_FLOAT_EQ(voiceAudibility({.gain = 0.5f}, listener), 0.5f);
	const VoiceState far{.gain = 1.f,
						 .spatial = true,
						 .position = {10.f, 0.f, 0.f},
						 .maxDistance = 50.f,
						 .rolloff = 1.f};
	EXPECT_FLOAT_EQ(voiceAudibility(far, listener), 0.1f);
	VoiceState beyond = far;
	beyond.position = {500.f, 0.f, 0.f};
	EXPECT_FLOAT_EQ(voiceAudibility(beyond, listener), 1.f / 50.f);
	VoiceState paused = far;
	paused.paused = true;
	EXPECT_FLOAT_EQ(voiceAudibility(paused, listener), 0.f);
}

TEST(VoiceBudget, StreamsThenPriorityThenAudibilityKeepTheSources) {
	const std::vector<VoiceState> voices{{.priority = 0, .gain = 0.9f},
										 {.priority = 0, .gain = 0.3f},
										 {.priority = 2, .gain = 0.1f},
										 {.priority = 0, .gain = 0.5f, .streamed = true},
										 {.priority = 5, .gain = 0.f}};
	const auto real = chooseRealVoices(voices, {0.f, 0.f, 0.f}, 3);
	EXPECT_TRUE(real[3]);
	EXPECT_TRUE(real[2]);
	EXPECT_TRUE(real[0]);
	EXPECT_FALSE(real[1]);
	// A silent sound gets no source, whatever its priority.
	EXPECT_FALSE(real[4]);
	// A stream keeps its source over the budget.
	const auto tight = chooseRealVoices(voices, {0.f, 0.f, 0.f}, 0);
	EXPECT_TRUE(tight[3]);
	EXPECT_FALSE(tight[0]);
}
