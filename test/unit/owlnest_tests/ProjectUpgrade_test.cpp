/**
 * @file ProjectUpgrade_test.cpp
 * @author Silmaen
 * @date 16/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "ProjectUpgrade.h"
#include "Project.h"
#include "commands/CommandRegistry.h"
#include "testHelper.h"

#include <core/Core.h>
#include <core/Log.h>
#include <scene/SceneSerializer.h>
#include <scene/TilemapAsset.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <regex>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

using namespace owl;
using namespace owl::nest;

namespace {

auto readText(const std::filesystem::path& iPath) -> std::string {
	const std::ifstream in(iPath, std::ios::binary);
	std::stringstream buffer;
	buffer << in.rdbuf();
	return buffer.str();
}

void writeText(const std::filesystem::path& iPath, const std::string& iText) {
	std::filesystem::create_directories(iPath.parent_path());
	std::ofstream out(iPath, std::ios::binary);
	out << iText;
}

auto withVersion(const std::string& iYaml, const std::string& iVersion) -> std::string {
	return std::regex_replace(iYaml, std::regex{"FormatVersion: [0-9]+"}, "FormatVersion: " + iVersion);
}

auto withoutVersion(const std::string& iYaml) -> std::string {
	return std::regex_replace(iYaml, std::regex{"(^|\n)[ \t]*FormatVersion: [0-9]+\n"}, "$1");
}

/// A project folder in the temporary folder of the test, removed with its backups at the end.
class ProjectUpgradeTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		m_root = std::filesystem::temp_directory_path() / "owl_project_upgrade";
		std::filesystem::remove_all(m_root);
		m_dir = m_root / "game";
		writeText(m_dir / "owl_project.yml",
				  "FormatVersion: 1\nOwlProject:\n  name: Old\n  firstScene: scenes/a.owl\n");
	}

	void TearDown() override {
		std::filesystem::remove_all(m_root);
		core::Log::invalidate();
	}

	/// Folder holding the project and its backups.
	std::filesystem::path m_root;
	/// The project folder.
	std::filesystem::path m_dir;
};

}// namespace

TEST(ProjectUpgradeFormat, ReadsTheRootVersionOnly) {
	EXPECT_EQ(project_upgrade::readFileVersion("FormatVersion: 3\nScene: a\n"), 3u);
	EXPECT_EQ(project_upgrade::readFileVersion("Hud: a\nFormatVersion: 2\r\nEntities: []\n"), 2u);
	EXPECT_EQ(project_upgrade::readFileVersion("Scene: a\nEntities:\n  - FormatVersion: 9\n"), 1u);
	EXPECT_EQ(project_upgrade::readFileVersion(""), 1u);
	EXPECT_FALSE(project_upgrade::readFileVersion("FormatVersion: two\n").has_value());
	EXPECT_FALSE(project_upgrade::readFileVersion("FormatVersion: 0\n").has_value());
}

TEST(ProjectUpgradeFormat, FindsTheFormatOfEveryProjectDocument) {
	const auto nameOf = [](const char* iFile) -> std::string_view {
		const auto* format = project_upgrade::findFormat(iFile);
		return format == nullptr ? std::string_view{} : format->name;
	};
	EXPECT_EQ(nameOf("scenes/a.owl"), "Scene");
	EXPECT_EQ(nameOf("huds/a.owlhud"), "Hud");
	EXPECT_EQ(nameOf("prefabs/a.owlprefab"), "Prefab");
	EXPECT_EQ(nameOf("owl_project.yml"), "Project");
	EXPECT_EQ(nameOf("input_actions.yml"), "InputActions");
	EXPECT_EQ(nameOf("game_settings.yml"), "Settings");
	EXPECT_EQ(nameOf("textures/a.png.owlmeta"), "Asset meta");
	EXPECT_EQ(nameOf("scripts/a.owlvs"), "VisualScript");
	EXPECT_EQ(nameOf("materials/a.owlmat"), "Material");
	EXPECT_EQ(nameOf("ai/a.owlbt"), "BehaviourTree");
	EXPECT_EQ(nameOf("pcg/a.owlpcg"), "PcgGraph");
	EXPECT_EQ(nameOf("extensions/demo/extension.yml"), "Extension manifest");
	EXPECT_TRUE(nameOf("scripts/a.lua").empty());
	EXPECT_TRUE(nameOf("textures/a.png").empty());
	EXPECT_EQ(&project_upgrade::projectFormat(), &Project::format());
}

TEST(ProjectUpgradeFormat, RecordsTheEngineVersionInPlace) {
	const std::string project{"FormatVersion: 1\nOwlProject:\n  name: A\n  list: [1, 2]\nOther: x\n"};
	EXPECT_EQ(project_upgrade::withEngineVersion(project, "1.0.0"),
			  "FormatVersion: 1\nOwlProject:\n  engineVersion: 1.0.0\n  name: A\n  list: [1, 2]\nOther: x\n");
	EXPECT_EQ(project_upgrade::withEngineVersion("OwlProject:\n    engineVersion: 0.8.0\n    name: B", "1.0.0"),
			  "OwlProject:\n    engineVersion: 1.0.0\n    name: B");
	EXPECT_EQ(project_upgrade::withEngineVersion("OwlProject:\n", "1.0.0"), "OwlProject:\n  engineVersion: 1.0.0\n");
	EXPECT_FALSE(project_upgrade::withEngineVersion("Scene: a\n", "1.0.0").has_value());
}

TEST(ProjectUpgradeFormat, OnlyAnotherEngineVersionIsScanned) {
	EXPECT_FALSE(project_upgrade::needsScan(getVersionString()));
	EXPECT_TRUE(project_upgrade::needsScan(""));
	EXPECT_TRUE(project_upgrade::needsScan("0.8.0"));
}

TEST(ProjectUpgradeFormat, ShippedProjectsAreInTheCurrentFormats) {
	core::Log::init(core::Log::Level::Off);
	const auto root = test::getRootPath();
	std::vector<std::filesystem::path> projects{root / "engine_demo"};
	for (const auto& folder: {root / "samples", root / "engine_assets" / "project_templates"})
		for (const auto& entry: std::filesystem::directory_iterator{folder})
			if (exists(entry.path() / "owl_project.yml"))
				projects.push_back(entry.path());
	for (const auto& project: projects) {
		const auto plan = project_upgrade::scan(project, "");
		EXPECT_GT(plan.scannedFiles, 0u) << project;
		for (const auto& file: plan.files)
			ADD_FAILURE() << (project / file.path).generic_string() << ": " << file.format << " version "
						  << file.version << ", current " << file.current;
	}
	core::Log::invalidate();
}

TEST_F(ProjectUpgradeTest, MigratesOlderDocumentsAfterABackup) {
	const auto current = scene::SceneSerializer::format().currentVersion();
	writeText(m_dir / "scenes" / "a.owl", "Scene: Old\nEntities: []\n");
	writeText(m_dir / "scenes" / "b.owl", std::format("FormatVersion: {}\nScene: New\nEntities: []\n", current));
	writeText(m_dir / ".hidden" / "c.owl", "FormatVersion: 99\nScene: Ignored\n");

	const auto plan = project_upgrade::scan(m_dir, "");
	EXPECT_EQ(plan.scannedFiles, 3u);
	ASSERT_EQ(plan.files.size(), 1u);
	EXPECT_EQ(plan.files.front().path, std::filesystem::path{"scenes/a.owl"});
	EXPECT_EQ(plan.files.front().version, 1u);
	EXPECT_EQ(plan.files.front().current, current);
	EXPECT_TRUE(plan.hasWork());
	EXPECT_FALSE(plan.isBlocked());

	const auto report = project_upgrade::apply(plan);
	ASSERT_TRUE(report.has_value());
	EXPECT_EQ(report->migrated, 1u);
	EXPECT_EQ(report->failed, 0u);
	ASSERT_FALSE(report->backup.empty());
	EXPECT_EQ(report->backup.parent_path(), m_root);
	EXPECT_EQ(readText(report->backup / "scenes" / "a.owl"), "Scene: Old\nEntities: []\n");

	EXPECT_EQ(project_upgrade::readFileVersion(readText(m_dir / "scenes" / "a.owl")), current);
	Project project;
	ASSERT_TRUE(project.loadFromFile(m_dir / "owl_project.yml"));
	EXPECT_EQ(project.engineVersion, getVersionString());
	EXPECT_EQ(project.name, "Old");
	EXPECT_FALSE(project_upgrade::scan(m_dir, project.engineVersion).hasWork());
}

TEST_F(ProjectUpgradeTest, ATextTilemapIsResavedThroughTheAsset) {
	writeText(m_dir / "tilemaps" / "t.owltilemap", "Tilemap: t\nFormatVersion: 1\nwidth: 2\nheight: 1\ncellSize: "
												   "1\nlayers:\n  - name: ground\n    tiles: \"3,-1\"\n");
	const auto report = project_upgrade::apply(project_upgrade::scan(m_dir, ""), false);
	ASSERT_TRUE(report.has_value());
	EXPECT_EQ(report->migrated, 1u);
	scene::TilemapAsset tilemap;
	ASSERT_TRUE(tilemap.loadFromFile(m_dir / "tilemaps" / "t.owltilemap"));
	EXPECT_EQ(tilemap.width, 2u);
	EXPECT_EQ(project_upgrade::readFileVersion(readText(m_dir / "tilemaps" / "t.owltilemap")),
			  scene::TilemapAsset::format().currentVersion());
}

TEST_F(ProjectUpgradeTest, AFileOfANewerOwlBlocksTheUpgrade) {
	writeText(m_dir / "scenes" / "a.owl", "Scene: Old\nEntities: []\n");
	writeText(m_dir / "prefabs" / "p.owlprefab", "FormatVersion: 99\nPrefab: Future\n");
	writeText(m_dir / "tables" / "t.owltable", "FormatVersion: many\n");

	const auto plan = project_upgrade::scan(m_dir, "9.0.0");
	EXPECT_EQ(plan.recordedEngineVersion, "9.0.0");
	EXPECT_EQ(plan.countOf(UpgradeState::Older), 1u);
	EXPECT_EQ(plan.countOf(UpgradeState::Newer), 1u);
	EXPECT_EQ(plan.countOf(UpgradeState::Invalid), 1u);
	EXPECT_TRUE(plan.isBlocked());

	const auto report = project_upgrade::apply(plan);
	ASSERT_FALSE(report.has_value());
	EXPECT_EQ(report.error(), UpgradeError::Blocked);
	EXPECT_EQ(readText(m_dir / "scenes" / "a.owl"), "Scene: Old\nEntities: []\n");
	EXPECT_EQ(std::distance(std::filesystem::directory_iterator{m_root}, std::filesystem::directory_iterator{}), 1);
	EXPECT_FALSE(project_upgrade::describe(report.error()).empty());
}

TEST_F(ProjectUpgradeTest, WithoutAProjectFileNothingRuns) {
	std::filesystem::remove(m_dir / "owl_project.yml");
	const auto report = project_upgrade::apply(project_upgrade::scan(m_dir, ""));
	ASSERT_FALSE(report.has_value());
	EXPECT_EQ(report.error(), UpgradeError::NoProject);
}

TEST_F(ProjectUpgradeTest, TheCommandCountsThenMigrates) {
	writeText(m_dir / "scenes" / "a.owl", "Scene: Old\nEntities: []\n");
	const commands::CommandRegistry registry;
	bool upgraded = false;
	const commands::CommandContext context{.scene = nullptr,
										   .undo = nullptr,
										   .playing = false,
										   .projectDirectory = m_dir,
										   .onProjectUpgraded = [&upgraded]() -> void { upgraded = true; }};

	const auto checked = registry.execute("project.upgrade", {{"check", true}}, context);
	ASSERT_TRUE(checked.has_value()) << checked.error().message;
	EXPECT_EQ(std::get<int64_t>(checked->data.at("older")), 1);
	EXPECT_FALSE(upgraded);
	EXPECT_EQ(project_upgrade::readFileVersion(readText(m_dir / "scenes" / "a.owl")), 1u);

	const auto done = registry.execute("project.upgrade", {{"backup", false}}, context);
	ASSERT_TRUE(done.has_value()) << done.error().message;
	EXPECT_EQ(std::get<int64_t>(done->data.at("migrated")), 1);
	EXPECT_TRUE(std::get<std::string>(done->data.at("backup")).empty());
	EXPECT_TRUE(upgraded);

	const commands::CommandContext noProject{.scene = nullptr, .undo = nullptr, .playing = false};
	EXPECT_FALSE(registry.execute("project.upgrade", {}, noProject).has_value());
}

TEST_F(ProjectUpgradeTest, ProjectVersioning) {
	Project project;
	project.name = "Versioned";
	project.firstScene = "scenes/start.owl";
	project.window.width = 640;
	project.engineVersion = "1.0.0";
	const auto path = m_dir / "owl_project.yml";
	ASSERT_TRUE(project.saveToFile(path));
	const auto text = readText(path);
	EXPECT_NE(text.find("FormatVersion: 1"), std::string::npos);

	Project restored;
	ASSERT_TRUE(restored.loadFromFile(path));
	EXPECT_EQ(restored.name, "Versioned");
	EXPECT_EQ(restored.engineVersion, "1.0.0");
	EXPECT_EQ(restored.window.width, 640u);
	EXPECT_EQ(restored.projectDirectory, m_dir);

	writeText(path, withoutVersion(text));
	Project legacy;
	ASSERT_TRUE(legacy.loadFromFile(path));
	EXPECT_EQ(legacy.firstScene, "scenes/start.owl");

	writeText(path, withVersion(text, "2"));
	Project future;
	future.name = "Untouched";
	EXPECT_FALSE(future.loadFromFile(path));
	EXPECT_EQ(future.name, "Untouched");
	EXPECT_EQ(Project::format().currentVersion(), 1u);
}

TEST_F(ProjectUpgradeTest, ProjectSimulationTickRoundTrip) {
	Project project;
	project.name = "Ticked";
	const auto path = m_dir / "owl_project.yml";
	ASSERT_TRUE(project.saveToFile(path));
	EXPECT_EQ(readText(path).find("simulation"), std::string::npos);

	project.simulation = {.tickRate = 30.f, .maxTicksPerFrame = 4};
	ASSERT_TRUE(project.saveToFile(path));
	Project restored;
	ASSERT_TRUE(restored.loadFromFile(path));
	EXPECT_EQ(restored.simulation, project.simulation);
	const auto exported = restored.makeExportSettings(m_dir, m_dir);
	EXPECT_FLOAT_EQ(exported.tickRate, 30.f);
	EXPECT_EQ(exported.maxTicksPerFrame, 4u);

	writeText(path, "OwlProject:\n  name: Clamped\n  simulation:\n    tickRate: 5000\n    maxTicksPerFrame: 0\n");
	Project clamped;
	ASSERT_TRUE(clamped.loadFromFile(path));
	EXPECT_FLOAT_EQ(clamped.simulation.tickRate, float{scene::SimulationSettings::maxTickRate});
	EXPECT_EQ(clamped.simulation.maxTicksPerFrame, 1u);
}

TEST_F(ProjectUpgradeTest, ProjectAutosaveRoundTrip) {
	Project project;
	project.name = "Saved";
	const auto path = m_dir / "owl_project.yml";
	ASSERT_TRUE(project.saveToFile(path));
	EXPECT_EQ(readText(path).find("autosave"), std::string::npos);

	project.autosave = {.intervalSeconds = 120.f, .onSceneChange = true, .slot = 7};
	ASSERT_TRUE(project.saveToFile(path));
	Project restored;
	ASSERT_TRUE(restored.loadFromFile(path));
	EXPECT_EQ(restored.autosave, project.autosave);
	const auto exported = restored.makeExportSettings(m_dir, m_dir);
	EXPECT_FLOAT_EQ(exported.autosaveInterval, 120.f);
	EXPECT_TRUE(exported.autosaveOnSceneChange);
	EXPECT_EQ(exported.autosaveSlot, 7u);
}
