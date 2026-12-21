/**
 * @file ProjectGameExecutable_test.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "Project.h"
#include "testHelper.h"

#include <core/Log.h>
#include <data/assets/pack/GameExporter.h>

#include <gtest/gtest.h>

#include <filesystem>

using namespace owl;
using namespace owl::nest;
using owl::data::assets::pack::ExportTarget;

TEST(ProjectGameExecutable, RoundTripsAndResolvesPerTarget) {
	core::Log::init(core::Log::Level::Off);
	const auto dir = std::filesystem::temp_directory_path() / "owl_project_game_executable_test";
	std::filesystem::remove_all(dir);
	std::filesystem::create_directories(dir);

	Project project;
	project.name = "Own";
	project.projectDirectory = dir;
	EXPECT_TRUE(project.getGameExecutable(ExportTarget::LinuxX64).empty());
	project.gameExecutables["linux-x64"] = "../build/own";
	project.gameExecutables["windows-x64"] = "bin/own.exe";
	ASSERT_TRUE(project.saveToFile(dir / "owl_project.yml"));

	Project loaded;
	ASSERT_TRUE(loaded.loadFromFile(dir / "owl_project.yml"));
	EXPECT_EQ(loaded.gameExecutables, project.gameExecutables);
	EXPECT_EQ(loaded.getGameExecutable(ExportTarget::LinuxX64), (dir / "../build/own").lexically_normal());
	EXPECT_EQ(loaded.getGameExecutable(ExportTarget::WindowsX64), (dir / "bin/own.exe").lexically_normal());
	EXPECT_TRUE(loaded.getGameExecutable(ExportTarget::LinuxArm64).empty());
	EXPECT_TRUE(loaded.getGameExecutable(ExportTarget::Web).empty());

	project.gameExecutables.clear();
	ASSERT_TRUE(project.saveToFile(dir / "owl_project.yml"));
	Project cleared;
	ASSERT_TRUE(cleared.loadFromFile(dir / "owl_project.yml"));
	EXPECT_TRUE(cleared.gameExecutables.empty());

	std::filesystem::remove_all(dir);
	core::Log::invalidate();
}
