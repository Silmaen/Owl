/**
 * @file ProjectYaml_test.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "Project.h"
#include "testHelper.h"

#include <core/Log.h>
#include <platform/FileUtils.h>

#include <gtest/gtest.h>

#include <filesystem>

using namespace owl;
using namespace owl::nest;

// The hot reload of `owl_project.yml` compares the file read again with the settings in use through their text.
TEST(ProjectYaml, TheTextIsTheFileAndTheSameAfterAReload) {
	core::Log::init(core::Log::Level::Off);
	const auto dir = std::filesystem::temp_directory_path() / "owl_project_yaml_test";
	std::filesystem::remove_all(dir);
	std::filesystem::create_directories(dir);

	Project project;
	project.name = "Reload";
	project.firstScene = "scenes/main.owl";
	project.projectDirectory = dir;
	ASSERT_TRUE(project.saveToFile(dir / "owl_project.yml"));
	EXPECT_EQ(platform::fileToString(dir / "owl_project.yml"), project.toYaml());

	Project loaded;
	ASSERT_TRUE(loaded.loadFromFile(dir / "owl_project.yml"));
	EXPECT_EQ(loaded.toYaml(), project.toYaml());

	loaded.imGui = true;
	EXPECT_NE(loaded.toYaml(), project.toYaml());

	std::filesystem::remove_all(dir);
	core::Log::invalidate();
}
