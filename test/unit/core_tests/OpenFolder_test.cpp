/**
 * @file OpenFolder_test.cpp
 * @author Silmaen
 * @date 17/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <platform/openExternalUrl.h>

#include <filesystem>
#include <fstream>

TEST(OpenFolder, RefusesWhatIsNotAFolder) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	const auto file = std::filesystem::temp_directory_path() / "owl_open_folder.txt";
	std::ofstream{file} << "a file";
	EXPECT_FALSE(owl::platform::openFolder(file));
	EXPECT_FALSE(owl::platform::openFolder(std::filesystem::temp_directory_path() / "owl_no_such_folder"));
	std::filesystem::remove(file);
	owl::core::Log::invalidate();
}
