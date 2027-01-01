/**
 * @file SlowUpdate_test.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <script/ScriptInstance.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

using namespace owl;
using namespace owl::script;

namespace {
constexpr float g_frame = 1.f / 60.f;

// Counts its calls, sums their dt and keeps the last one; the rate is the top-level global of the script.
auto slowScript(const std::string& iRateLine) -> std::string {
	return iRateLine + "calls = 0\n"
					   "covered = 0\n"
					   "last = 0\n"
					   "function on_slow_update(dt)\n"
					   "  calls = calls + 1\n"
					   "  covered = covered + dt\n"
					   "  last = dt\n"
					   "end\n";
}

// Loads the source under its own name: without a scene, the name alone gives the phase of the calls.
void load(ScriptInstance& ioScript, const std::string& iName, const std::string& iSource) {
	const std::vector<uint8_t> data(iSource.begin(), iSource.end());
	ASSERT_TRUE(ioScript.createFromBuffer(data, iName, 0));
}

// Offers `iFrames` frames of `iDt` seconds; the result holds the number of calls received on each frame.
auto playFrames(const ScriptInstance& iScript, const int iFrames, const float iDt) -> std::vector<int> {
	std::vector<int> perFrame;
	int64_t previous = iScript.getPropertyInt("calls").value_or(0);
	for (int frame = 0; frame < iFrames; ++frame) {
		iScript.onSlowUpdate(iDt);
		const int64_t calls = iScript.getPropertyInt("calls").value_or(0);
		perFrame.push_back(static_cast<int>(calls - previous));
		previous = calls;
	}
	return perFrame;
}

auto totalCalls(const std::vector<int>& iPerFrame) -> int {
	int total = 0;
	for (const int calls: iPerFrame) total += calls;
	return total;
}
}// namespace

TEST(SlowUpdate, CallsPerSecondFollowTheRate) {
	core::Log::init(core::Log::Level::Off);
	ScriptInstance five;
	load(five, "slow_rate_five", slowScript("slow_update_rate = 5\n"));
	ScriptInstance twenty;
	load(twenty, "slow_rate_twenty", slowScript("slow_update_rate = 20\n"));
	ScriptInstance defaulted;
	load(defaulted, "slow_rate_default", slowScript(""));

	EXPECT_TRUE(five.hasSlowUpdate());
	EXPECT_NEAR(static_cast<double>(totalCalls(playFrames(five, 60, g_frame))), 5., 1.);
	EXPECT_NEAR(static_cast<double>(totalCalls(playFrames(twenty, 60, g_frame))), 20., 1.);
	EXPECT_NEAR(static_cast<double>(totalCalls(playFrames(defaulted, 60, g_frame))), 10., 1.);
	core::Log::invalidate();
}

TEST(SlowUpdate, RateIsClampedToOneToSixtyCallsPerSecond) {
	core::Log::init(core::Log::Level::Off);
	ScriptInstance fast;
	load(fast, "slow_rate_huge", slowScript("slow_update_rate = 1000\n"));
	ScriptInstance slow;
	load(slow, "slow_rate_zero", slowScript("slow_update_rate = 0\n"));

	const int fastCalls = totalCalls(playFrames(fast, 60, g_frame));
	EXPECT_GE(fastCalls, 55);
	EXPECT_LE(fastCalls, 61);
	EXPECT_NEAR(static_cast<double>(totalCalls(playFrames(slow, 60, g_frame))), 1., 1.);
	core::Log::invalidate();
}

TEST(SlowUpdate, DtSumsToTheElapsedTimeOfTheCalls) {
	core::Log::init(core::Log::Level::Off);
	ScriptInstance script;
	load(script, "slow_dt_sum", slowScript("slow_update_rate = 5\n"));

	playFrames(script, 60, g_frame);
	// The frames after the last call are less than one period (0.2 s at 5 Hz) and are not covered.
	const auto covered = script.getPropertyFloat("covered").value_or(0.f);
	EXPECT_GT(covered, 0.8f);
	EXPECT_LE(covered, 1.001f);
	core::Log::invalidate();
}

TEST(SlowUpdate, TwoScriptsOfTheSameRateDoNotCallOnTheSameFrame) {
	core::Log::init(core::Log::Level::Off);
	ScriptInstance first;
	load(first, "slow_a", slowScript("slow_update_rate = 10\n"));
	ScriptInstance second;
	load(second, "slow_c", slowScript("slow_update_rate = 10\n"));

	const auto firstFrames = playFrames(first, 60, g_frame);
	const auto secondFrames = playFrames(second, 60, g_frame);
	EXPECT_EQ(totalCalls(firstFrames), 10);
	EXPECT_EQ(totalCalls(secondFrames), 10);
	for (std::size_t frame = 0; frame < firstFrames.size(); ++frame)
		EXPECT_FALSE(firstFrames[frame] > 0 && secondFrames[frame] > 0) << "both called on frame " << frame;
	core::Log::invalidate();
}

TEST(SlowUpdate, LongFrameGivesOneCallCoveringIt) {
	core::Log::init(core::Log::Level::Off);
	ScriptInstance script;
	load(script, "slow_long_frame", slowScript("slow_update_rate = 10\n"));

	playFrames(script, 12, g_frame);
	const auto longFrame = playFrames(script, 1, 1.f);
	EXPECT_EQ(totalCalls(longFrame), 1);
	EXPECT_GE(script.getPropertyFloat("last").value_or(0.f), 0.99f);

	// The schedule goes on a period after the long frame, with no burst to catch up the missed calls.
	const auto after = playFrames(script, 30, g_frame);
	for (const int calls: after) EXPECT_LE(calls, 1);
	EXPECT_NEAR(static_cast<double>(totalCalls(after)), 5., 1.);
	core::Log::invalidate();
}

TEST(SlowUpdate, SameScriptGivesTheSameSequenceOnEveryRun) {
	core::Log::init(core::Log::Level::Off);
	std::vector<std::vector<int>> runs;
	std::vector<float> lastDts;
	for (int run = 0; run < 2; ++run) {
		ScriptInstance script;
		load(script, "slow_a", slowScript("slow_update_rate = 10\n"));
		std::vector<int> perFrame;
		for (int frame = 0; frame < 120; ++frame) {
			// Uneven frames, so the sequence depends on the dt and not only on the frame count.
			const float dt = frame % 7 == 3 ? 0.05f : g_frame;
			script.onSlowUpdate(dt);
			perFrame.push_back(static_cast<int>(script.getPropertyInt("calls").value_or(0)));
		}
		runs.push_back(perFrame);
		lastDts.push_back(script.getPropertyFloat("covered").value_or(0.f));
	}
	EXPECT_EQ(runs[0], runs[1]);
	EXPECT_FLOAT_EQ(lastDts[0], lastDts[1]);
	core::Log::invalidate();
}

TEST(SlowUpdate, ScriptWithoutTheCallbackHasNoSlowUpdate) {
	core::Log::init(core::Log::Level::Off);
	ScriptInstance script;
	load(script, "slow_none", "ticks = 0\nfunction on_update(dt)\n  ticks = ticks + 1\nend\n");

	EXPECT_FALSE(script.hasSlowUpdate());
	EXPECT_EQ(totalCalls(playFrames(script, 60, g_frame)), 0);
	EXPECT_EQ(script.getPropertyInt("calls").value_or(-1), -1);
	core::Log::invalidate();
}
