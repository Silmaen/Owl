/**
 * @file theme_test.cpp
 * @author Silmaen
 * @date 08/01/2025
 * Copyright (c) 2025 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"
#include <core/Log.h>

#include <core/YamlEmitter.h>
#include <gui/Theme.h>

#include <filesystem>
#include <fstream>
#include <ios>

using namespace owl::gui;
using namespace owl::core;

namespace {
void touchFile(const char* iPath) {
	std::ofstream ifs(iPath, std::ios::out);
	ifs.close();
}

void badYmlFile(const char* iPath) {
	owl::core::YamlEmitter out;
	out << owl::core::yaml::BeginMap;
	out << owl::core::yaml::Key << "Theme" << owl::core::yaml::Value << owl::core::yaml::BeginMap;
	out << owl::core::yaml::Key << "File" << owl::core::yaml::Value << iPath;
	out << owl::core::yaml::EndMap;
	out << owl::core::yaml::EndMap;
	std::ofstream ifs(iPath, std::ios::out);
	ifs << out.str();
	ifs.close();
}
}// namespace

TEST(Theme, Serialization) {
	Log::init(Log::Level::Off);
	constexpr Theme theme;
	const std::filesystem::path filePath("theme_blablabla.yml");
	theme.saveToFile(filePath);
	Theme themeCopy;
	themeCopy.frameRounding = 150.f;

	themeCopy.loadFromFile("bobybob");// not existing
	EXPECT_EQ(themeCopy.frameRounding, 150.f);

	std::filesystem::create_directory("onedir");
	themeCopy.loadFromFile("onedir");// a directory
	EXPECT_EQ(themeCopy.frameRounding, 150.f);
	std::filesystem::remove_all("onedir");

	touchFile("onefile");
	themeCopy.loadFromFile("onefile");// not a yml file.
	EXPECT_EQ(themeCopy.frameRounding, 150.f);
	remove(std::filesystem::path("onefile"));

	touchFile("onefile.yml");
	themeCopy.loadFromFile("onefile.yml");// yml file but empty.
	EXPECT_EQ(themeCopy.frameRounding, 150.f);
	remove(std::filesystem::path("onefile.yml"));

	badYmlFile("onefile.yml");
	themeCopy.loadFromFile("onefile.yml");// yml file with bad theme info.
	EXPECT_EQ(themeCopy.frameRounding, 150.f);
	remove(std::filesystem::path("onefile.yml"));

	themeCopy.loadFromFile(filePath);
	EXPECT_EQ(theme.frameRounding, themeCopy.frameRounding);
	remove(filePath);
	Log::invalidate();
}
