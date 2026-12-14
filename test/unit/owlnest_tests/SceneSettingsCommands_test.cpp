/**
 * @file SceneSettingsCommands_test.cpp
 * @author Silmaen
 * @date 05/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "commands/SceneSettingsCommands.h"
#include "UndoManager.h"
#include "commands/CommandRegistry.h"
#include "nestTestHelper.h"
#include "testHelper.h"

#include <cstdint>
#include <string>

using namespace owl;
using namespace owl::nest;
using namespace owl::nest::commands;
using namespace owl::nest::test;

namespace {

auto renderersYaml(const std::string& iName, const bool iEnabled) -> std::string {
	renderer::EnabledRenderersConfig config;
	config.entries.push_back({.name = iName, .enabled = iEnabled, .overrides = {}});
	return config.toYaml();
}

}// namespace

using SceneSettingsCommandsTest = NestTest;

TEST_F(SceneSettingsCommandsTest, ModifyRenderersUndoRedo) {
	const auto after = renderersYaml("Voxel", false);
	m_undo.execute(mkUniq<ModifyEnabledRenderersCommand>("", after), m_scene);
	EXPECT_EQ(m_undo.undoDescription(), "Edit scene renderers");
	ASSERT_EQ(m_scene.getEnabledRenderers().entries.size(), 1u);
	EXPECT_EQ(m_scene.getEnabledRenderers().entries[0].name, "Voxel");
	EXPECT_FALSE(m_scene.getEnabledRenderers().entries[0].enabled);

	m_undo.undo(m_scene);
	EXPECT_TRUE(m_scene.getEnabledRenderers().isEmpty());

	m_undo.redo(m_scene);
	EXPECT_EQ(m_scene.getEnabledRenderers().entries.size(), 1u);
}

TEST_F(SceneSettingsCommandsTest, ModifyRenderersMergesKeepingFirstBefore) {
	const auto first = renderersYaml("Voxel", true);
	const auto second = renderersYaml("Voxel", false);
	m_undo.execute(mkUniq<ModifyEnabledRenderersCommand>("", first), m_scene);
	m_undo.execute(mkUniq<ModifyEnabledRenderersCommand>(first, second), m_scene);
	EXPECT_FALSE(m_scene.getEnabledRenderers().entries[0].enabled);

	m_undo.undo(m_scene);
	EXPECT_TRUE(m_scene.getEnabledRenderers().isEmpty());
	EXPECT_FALSE(m_undo.canUndo());
}

TEST_F(SceneSettingsCommandsTest, SetRenderersCommandUndoesAndRefusesANoOp) {
	const CommandRegistry registry;
	auto scene = mkShared<scene::Scene>();
	SceneUndoManager undo;
	ASSERT_NE(registry.find("scene.set_renderers"), nullptr);
	const auto yaml = renderersYaml("Voxel", false);
	ASSERT_TRUE(registry.execute("scene.set_renderers", {{"config", yaml}}, scene, undo));
	ASSERT_EQ(scene->getEnabledRenderers().entries.size(), 1u);
	EXPECT_FALSE(scene->getEnabledRenderers().entries[0].enabled);
	const auto again = registry.execute("scene.set_renderers", {{"config", yaml}}, scene, undo);
	ASSERT_FALSE(again);
	EXPECT_EQ(again.error().error, CommandError::NotApplicable);
	undo.undo(*scene);
	EXPECT_TRUE(scene->getEnabledRenderers().isEmpty());
}

TEST_F(SceneSettingsCommandsTest, SetSceneScriptCommandUndoesAndRefusesBadInput) {
	const CommandRegistry registry;
	auto scene = mkShared<scene::Scene>();
	SceneUndoManager undo;
	ASSERT_NE(registry.find("scene.set_script"), nullptr);
	const std::string yaml =
			"scriptPath: scripts/director.lua\nproperties:\n  - name: limit\n    type: int\n    value: 4\n";
	ASSERT_TRUE(registry.execute("scene.set_script", {{"script", yaml}}, scene, undo));
	EXPECT_EQ(scene->getSceneScript().scriptPath, "scripts/director.lua");
	ASSERT_EQ(scene->getSceneScript().properties.size(), 1u);
	const auto same = registry.execute("scene.set_script", {{"script", yaml}}, scene, undo);
	ASSERT_FALSE(same);
	EXPECT_EQ(same.error().error, CommandError::NotApplicable);
	const auto wrong =
			registry.execute("scene.set_script", {{"script", std::string{"scriptPath: a.txt\n"}}}, scene, undo);
	ASSERT_FALSE(wrong);
	EXPECT_EQ(wrong.error().error, CommandError::InvalidArgument);
	ASSERT_TRUE(registry.execute("scene.set_script", {{"script", std::string{}}}, scene, undo));
	EXPECT_TRUE(scene->getSceneScript().scriptPath.empty());
	undo.undo(*scene);
	EXPECT_TRUE(scene->getSceneScript().scriptPath.empty());
}

TEST_F(SceneSettingsCommandsTest, SetFloatingOriginCommandUndoesAndRefusesBadInput) {
	const CommandRegistry registry;
	auto scene = mkShared<scene::Scene>();
	SceneUndoManager undo;
	ASSERT_NE(registry.find("scene.set_floating_origin"), nullptr);
	ASSERT_TRUE(
			registry.execute("scene.set_floating_origin", {{"enabled", true}, {"shift_radius", 500.0}}, scene, undo));
	EXPECT_TRUE(scene->getFloatingOriginSettings().enabled);
	EXPECT_DOUBLE_EQ(scene->getFloatingOriginSettings().shiftRadius, 500.0);
	const auto same = registry.execute("scene.set_floating_origin", {{"enabled", true}}, scene, undo);
	ASSERT_FALSE(same);
	EXPECT_EQ(same.error().error, CommandError::NotApplicable);
	const auto wrong = registry.execute("scene.set_floating_origin", {{"shift_radius", 0.0}}, scene, undo);
	ASSERT_FALSE(wrong);
	EXPECT_EQ(wrong.error().error, CommandError::InvalidArgument);
	undo.undo(*scene);
	EXPECT_FALSE(scene->getFloatingOriginSettings().enabled);
	EXPECT_DOUBLE_EQ(scene->getFloatingOriginSettings().shiftRadius, scene::FloatingOriginSettings{}.shiftRadius);
	undo.redo(*scene);
	EXPECT_TRUE(scene->getFloatingOriginSettings().enabled);
}

TEST_F(SceneSettingsCommandsTest, SetWorldOriginKeepsTheRootsInPlaceAndUndoes) {
	const CommandRegistry registry;
	auto scene = mkShared<scene::Scene>();
	SceneUndoManager undo;
	auto ship = scene->createEntity("Ship");
	ship.getComponent<scene::component::Transform>().transform.translation() = {120.f, -4.f, 0.f};
	auto station = scene->createEntity("Station");
	station.addComponent<scene::component::WorldPosition>().position = {1.0e9, 3.0, 0.0};
	scene->syncWorldPositions();
	ASSERT_TRUE(registry.execute("scene.set_world_origin", {{"x", 1.0e9}, {"y", 0.0}}, scene, undo));
	EXPECT_DOUBLE_EQ(scene->getWorldOrigin().x(), 1.0e9);
	EXPECT_FLOAT_EQ(station.getComponent<scene::component::Transform>().transform.translation().x(), 0.f);
	EXPECT_FLOAT_EQ(station.getComponent<scene::component::Transform>().transform.translation().y(), 3.f);
	const auto same = registry.execute("scene.set_world_origin", {{"x", 1.0e9}}, scene, undo);
	ASSERT_FALSE(same);
	EXPECT_EQ(same.error().error, CommandError::NotApplicable);
	undo.undo(*scene);
	EXPECT_DOUBLE_EQ(scene->getWorldOrigin().x(), 0.0);
	EXPECT_FLOAT_EQ(ship.getComponent<scene::component::Transform>().transform.translation().x(), 120.f);
	EXPECT_DOUBLE_EQ(station.getComponent<scene::component::WorldPosition>().position.x(), 1.0e9);
	undo.redo(*scene);
	EXPECT_DOUBLE_EQ(scene->getWorldOrigin().x(), 1.0e9);
}

TEST_F(SceneSettingsCommandsTest, PatrolWaypointsAreEditedThroughComponentSetAndUndo) {
	const CommandRegistry registry;
	auto scene = mkShared<scene::Scene>();
	SceneUndoManager undo;
	auto entity = scene->createEntity("Villager");
	entity.addComponent<scene::component::Patrol>().waypoints = {{0.f, 0.f, 0.f}, {2.f, 0.f, 0.f}};
	ASSERT_TRUE(registry.execute("component.set",
								 {{"entity", static_cast<int64_t>(static_cast<uint64_t>(entity.getUUID()))},
								  {"component", std::string{"Patrol"}},
								  {"values", std::string{"{waypoints: [[0, 0, 0], [3, 1, 0], [5, 1, 0]]}"}}},
								 scene, undo));
	const auto& waypoints = entity.getComponent<scene::component::Patrol>().waypoints;
	ASSERT_EQ(waypoints.size(), 3u);
	EXPECT_FLOAT_EQ(waypoints[1].x(), 3.f);
	undo.undo(*scene);
	ASSERT_EQ(entity.getComponent<scene::component::Patrol>().waypoints.size(), 2u);
	EXPECT_FLOAT_EQ(entity.getComponent<scene::component::Patrol>().waypoints[1].x(), 2.f);
}

TEST_F(SceneSettingsCommandsTest, SetRandomSeedUndoesAndRejectsBadSeeds) {
	const CommandRegistry registry;
	auto scene = mkShared<scene::Scene>();
	SceneUndoManager undo;
	ASSERT_TRUE(registry.execute("scene.set_random_seed", {{"seed", int64_t{77}}}, scene, undo));
	EXPECT_EQ(scene->getRandomSeed(), 77u);
	EXPECT_EQ(undo.undoDescription(), "Set the random seed to 77");
	const auto same = registry.execute("scene.set_random_seed", {{"seed", int64_t{77}}}, scene, undo);
	ASSERT_FALSE(same);
	EXPECT_EQ(same.error().error, CommandError::NotApplicable);
	const auto negative = registry.execute("scene.set_random_seed", {{"seed", int64_t{-1}}}, scene, undo);
	ASSERT_FALSE(negative);
	EXPECT_EQ(negative.error().error, CommandError::InvalidArgument);
	undo.undo(*scene);
	EXPECT_EQ(scene->getRandomSeed(), 0u);
	undo.redo(*scene);
	EXPECT_EQ(scene->getRandomSeed(), 77u);
}

TEST_F(SceneSettingsCommandsTest, SetPhysicsSettingsPicksTheGravityModel) {
	const CommandRegistry registry;
	auto scene = mkShared<scene::Scene>();
	SceneUndoManager undo;
	ASSERT_TRUE(
			registry.execute("scene.set_physics_settings", {{"gravity_model", std::string{"Patched"}}}, scene, undo));
	EXPECT_EQ(scene->getPhysicsSettings().gravityModel, scene::PhysicsSettings::GravityModel::Patched);
	const auto wrong =
			registry.execute("scene.set_physics_settings", {{"gravity_model", std::string{"Orbits"}}}, scene, undo);
	ASSERT_FALSE(wrong);
	EXPECT_EQ(wrong.error().error, CommandError::InvalidArgument);
	undo.undo(*scene);
	EXPECT_EQ(scene->getPhysicsSettings().gravityModel, scene::PhysicsSettings::GravityModel::Sum);
}

TEST_F(SceneSettingsCommandsTest, SetPhysicsSettingsMergesTheFieldsAndUndoes) {
	const CommandRegistry registry;
	auto scene = mkShared<scene::Scene>();
	SceneUndoManager undo;
	ASSERT_TRUE(registry.execute("scene.set_physics_settings",
								 {{"gravity", math::vec3{0.f, 0.f, 0.f}}, {"rails_time_scale", 20.0}}, scene, undo));
	EXPECT_FLOAT_EQ(scene->getPhysicsSettings().gravity.y(), 0.f);
	EXPECT_FLOAT_EQ(scene->getPhysicsSettings().railsTimeScale, 20.f);
	EXPECT_EQ(scene->getPhysicsSettings().solverSubSteps, scene::PhysicsSettings{}.solverSubSteps);
	ASSERT_TRUE(registry.execute("scene.set_physics_settings", {{"rails_time_scale", 1000.0}}, scene, undo));
	EXPECT_FLOAT_EQ(scene->getPhysicsSettings().railsTimeScale, scene::PhysicsSettings::maxRailsTimeScale);
	const auto same = registry.execute("scene.set_physics_settings", {{"rails_time_scale", 64.0}}, scene, undo);
	ASSERT_FALSE(same);
	EXPECT_EQ(same.error().error, CommandError::NotApplicable);
	// Edits in a row merge into one step, as a dragged field does.
	undo.undo(*scene);
	EXPECT_FLOAT_EQ(scene->getPhysicsSettings().gravity.y(), -9.81f);
	EXPECT_FLOAT_EQ(scene->getPhysicsSettings().railsTimeScale, scene::PhysicsSettings::defaultRailsTimeScale);
}

TEST_F(SceneSettingsCommandsTest, SetPhysicsSettingsTakesTheSolverIterations) {
	const CommandRegistry registry;
	auto scene = mkShared<scene::Scene>();
	SceneUndoManager undo;
	ASSERT_TRUE(registry.execute("scene.set_physics_settings",
								 {{"velocity_steps", int64_t{24}}, {"position_steps", int64_t{0}}}, scene, undo));
	EXPECT_EQ(scene->getPhysicsSettings().velocitySteps, 24u);
	EXPECT_EQ(scene->getPhysicsSettings().positionSteps, 1u);
	undo.undo(*scene);
	EXPECT_EQ(scene->getPhysicsSettings().velocitySteps, scene::PhysicsSettings{}.velocitySteps);
}
