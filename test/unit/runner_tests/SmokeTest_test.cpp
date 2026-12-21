/**
 * @file SmokeTest_test.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include "SmokeTest.h"

#include <string>
#include <vector>

using namespace owl::nest::runner;

namespace {

auto parse(std::vector<std::string> iArgs) -> owl::expected<SmokeTest, std::string> {
	iArgs.insert(iArgs.begin(), "OwlRunner");
	std::vector<char*> argv;
	for (auto& arg: iArgs) argv.push_back(arg.data());
	return parseSmokeTestOptions(static_cast<int>(argv.size()), argv.data());
}

}// namespace

TEST(SmokeTestOptions, InactiveWithoutTheFlag) {
	const auto options = parse({"--headless"});
	ASSERT_TRUE(options.has_value());
	EXPECT_EQ(options->frames, 0u);
	EXPECT_DOUBLE_EQ(options->timeStepMs, 0.0);
}

TEST(SmokeTestOptions, FramesDefaultAndExplicit) {
	const auto byDefault = parse({"--smoke-test", "--headless"});
	ASSERT_TRUE(byDefault.has_value());
	EXPECT_EQ(byDefault->frames, 60u);
	EXPECT_DOUBLE_EQ(byDefault->timeStepMs, 0.0);
	const auto explicitFrames = parse({"--headless", "--smoke-test", "600"});
	ASSERT_TRUE(explicitFrames.has_value());
	EXPECT_EQ(explicitFrames->frames, 600u);
	EXPECT_FALSE(parse({"--smoke-test", "12x"}).has_value());
}

TEST(SmokeTestOptions, FixedTimeStep) {
	const auto options = parse({"--smoke-test", "100", "--timestep-ms", "50"});
	ASSERT_TRUE(options.has_value());
	EXPECT_EQ(options->frames, 100u);
	EXPECT_DOUBLE_EQ(options->timeStepMs, 50.0);
	const auto before = parse({"--timestep-ms", "12.5", "--smoke-test"});
	ASSERT_TRUE(before.has_value());
	EXPECT_DOUBLE_EQ(before->timeStepMs, 12.5);
	EXPECT_FALSE(parse({"--smoke-test", "--timestep-ms"}).has_value());
	EXPECT_FALSE(parse({"--smoke-test", "--timestep-ms", "0"}).has_value());
	EXPECT_FALSE(parse({"--smoke-test", "--timestep-ms", "fast"}).has_value());
	EXPECT_FALSE(parse({"--timestep-ms", "50"}).has_value());
}
