/**
 * @file Screenshot_test.cpp
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <input/ActionMap.h>
#include <input/KeyCodes.h>
#include <scene/Screenshot.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>

using namespace owl;

TEST(Screenshot, NamesFollowTheTimeAndNeverOverwrite) {
	const auto dir = std::filesystem::temp_directory_path() / "owl_screenshot_test";
	std::filesystem::remove_all(dir);
	std::filesystem::create_directories(dir);
	const auto now = std::chrono::system_clock::now();
	const auto first = scene::nextScreenshotPath(dir, now);
	EXPECT_EQ(first.parent_path(), dir);
	EXPECT_EQ(first.extension(), ".png");
	EXPECT_TRUE(first.filename().string().starts_with("screenshot_"));
	std::ofstream{first} << "taken";
	const auto second = scene::nextScreenshotPath(dir, now);
	EXPECT_NE(second, first);
	EXPECT_TRUE(second.stem().string().ends_with("_2"));
	std::filesystem::remove_all(dir);
}

TEST(Screenshot, TheFolderIsInTheGameDirectory) {
	const auto dir = scene::getScreenshotDirectory("SomeGame");
	EXPECT_EQ(dir.filename(), "screenshots");
	EXPECT_EQ(dir.parent_path().filename(), "SomeGame");
}

TEST(Screenshot, TheActionIsBuiltInOnF12) {
	const auto map = input::ActionMap::createDefault();
	const auto* action = map.find(scene::g_screenshotAction);
	ASSERT_NE(action, nullptr);
	EXPECT_EQ(action->kind, input::ActionKind::Button);
	ASSERT_FALSE(action->bindings.empty());
	EXPECT_EQ(action->bindings.front().code, static_cast<uint16_t>(input::key::F12));
}
