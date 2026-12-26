/**
 * @file EditorGestureCommands_test.cpp
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "UndoManager.h"
#include "commands/CommandRegistry.h"
#include "testHelper.h"

#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/component/Hierarchy.h>
#include <scene/component/RendererTag.h>
#include <scene/component/VoxelWorld.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <string>
#include <variant>

using namespace owl;
using namespace owl::nest;
using namespace owl::nest::commands;

namespace {

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wweak-vtables")
class EditorGestureCommandsTest : public ::testing::Test {
protected:
	void SetUp() override { core::Log::init(core::Log::Level::Off); }

	void TearDown() override { core::Log::invalidate(); }

	auto run(const std::string& iName, const CommandArgs& iArgs) -> expected<CommandResult, CommandFailure> {
		return m_registry.execute(iName, iArgs, m_scene, m_undo);
	}

	static auto argOf(const scene::Entity& iEntity) -> int64_t {
		return static_cast<int64_t>(static_cast<uint64_t>(iEntity.getUUID()));
	}

	CommandRegistry m_registry;
	shared<scene::Scene> m_scene = mkShared<scene::Scene>();
	SceneUndoManager m_undo;
};
OWL_DIAG_POP

}// namespace

TEST_F(EditorGestureCommandsTest, SetLayerRoutesAndLeavesTheParentInOneStep) {
	const auto parent = m_scene->createEntity("Parent");
	const auto child = m_scene->createEntity("Child");
	m_scene->setParent(child, parent);
	ASSERT_TRUE(run("entity.set_layer", {{"entity", argOf(child)}, {"layer", std::string{"Back"}}}).has_value());
	EXPECT_EQ(child.getComponent<scene::component::Hierarchy>().parentId, core::UUID{0});
	EXPECT_EQ(child.getComponent<scene::component::RendererTag>().rendererName, "Back");

	m_undo.undo(*m_scene);
	EXPECT_EQ(child.getComponent<scene::component::Hierarchy>().parentId, parent.getUUID());
	EXPECT_FALSE(child.hasComponent<scene::component::RendererTag>());
	EXPECT_FALSE(m_undo.canUndo());
}

TEST_F(EditorGestureCommandsTest, SetBlocksWritesAndUndoes) {
	auto world = m_scene->createEntity("World");
	auto& voxel = world.addComponent<scene::component::VoxelWorld>();
	data::voxel::BlockType stone;
	stone.name = "stone";
	stone.solid = true;
	const auto id = voxel.registry.registerBlock(stone);
	const auto text = std::format("1 2 3 {}; 1 2 4 {}", id, id);
	const auto done = run("voxel.set_blocks", {{"entity", argOf(world)}, {"blocks", text}});
	ASSERT_TRUE(done.has_value());
	EXPECT_EQ(voxel.world.getBlock(math::vec3i{1, 2, 3}), id);
	EXPECT_EQ(voxel.world.getBlock(math::vec3i{1, 2, 4}), id);

	m_undo.undo(*m_scene);
	EXPECT_EQ(voxel.world.getBlock(math::vec3i{1, 2, 3}), data::voxel::g_AirBlock);
	EXPECT_FALSE(run("voxel.set_blocks", {{"entity", argOf(world)}, {"blocks", std::string{"nonsense"}}}).has_value());
	EXPECT_FALSE(run("voxel.set_blocks", {{"entity", argOf(world)}, {"blocks", std::string{"1 2 3 0"}}}).has_value());
}

TEST_F(EditorGestureCommandsTest, FillWritesABoxAndUndoesIt) {
	auto world = m_scene->createEntity("World");
	auto& voxel = world.addComponent<scene::component::VoxelWorld>();
	const auto added = run("voxel.set_block_type",
						   {{"entity", argOf(world)}, {"name", std::string{"brick"}}, {"faces", std::string{"4"}}});
	ASSERT_TRUE(added.has_value()) << added.error().message;
	const auto brick = static_cast<data::voxel::BlockId>(std::get<int64_t>(added->data.at("id")));
	EXPECT_EQ(voxel.registry.get(brick).faceTextures[3], 4u);
	EXPECT_TRUE(voxel.registry.get(brick).solid);
	EXPECT_TRUE(voxel.registry.get(brick).breakable);

	const CommandArgs box{{"entity", argOf(world)},
						  {"from", math::vec3{0.f, 0.f, 0.f}},
						  {"to", math::vec3{2.f, 2.f, 2.f}},
						  {"block", std::string{"brick"}},
						  {"hollow", true}};
	const auto filled = run("voxel.fill", box);
	ASSERT_TRUE(filled.has_value()) << filled.error().message;
	EXPECT_EQ(std::get<int64_t>(filled->data.at("count")), 26);
	EXPECT_EQ(voxel.world.getBlock(math::vec3i{0, 0, 0}), brick);
	EXPECT_EQ(voxel.world.getBlock(math::vec3i{1, 1, 1}), data::voxel::g_AirBlock);
	EXPECT_FALSE(run("voxel.fill", box).has_value());

	m_undo.undo(*m_scene);
	EXPECT_EQ(voxel.world.getBlock(math::vec3i{2, 2, 2}), data::voxel::g_AirBlock);
	CommandArgs unknown = box;
	unknown.set("block", std::string{"marble"});
	EXPECT_FALSE(run("voxel.fill", unknown).has_value());
	CommandArgs huge = box;
	huge.set("to", math::vec3{1000.f, 1000.f, 1000.f});
	EXPECT_FALSE(run("voxel.fill", huge).has_value());

	ASSERT_TRUE(run("voxel.set_block_type", {{"entity", argOf(world)},
											 {"name", std::string{"brick"}},
											 {"render", std::string{"transparent"}},
											 {"solid", false},
											 {"breakable", false}})
						.has_value());
	const auto& edited = world.getComponent<scene::component::VoxelWorld>().registry.get(brick);
	EXPECT_EQ(edited.renderKind, data::voxel::BlockRenderKind::Transparent);
	EXPECT_FALSE(edited.solid);
	EXPECT_FALSE(edited.breakable);
	EXPECT_EQ(edited.faceTextures[0], 4u);
	EXPECT_FALSE(run("voxel.set_block_type", {{"entity", argOf(world)}, {"name", std::string{"brick"}}}).has_value());
	EXPECT_FALSE(run("voxel.set_block_type",
					 {{"entity", argOf(world)}, {"name", std::string{"stone"}}, {"faces", std::string{"1 2"}}})
						 .has_value());
}

TEST_F(EditorGestureCommandsTest, CopyInImportsUndoesAndAsksBeforeReplacing) {
	const auto root = std::filesystem::temp_directory_path() / "owl_copy_in_test";
	std::filesystem::remove_all(root);
	std::filesystem::create_directories(root / "src");
	std::filesystem::create_directories(root / "dest");
	const auto source = root / "src" / "a.txt";
	{ std::ofstream{source} << "new"; }
	const CommandArgs args{{"sources", source.string()}, {"folder", (root / "dest").string()}};
	ASSERT_TRUE(run("asset.copy_in", args).has_value());
	EXPECT_TRUE(std::filesystem::exists(root / "dest" / "a.txt"));

	// The same name again is refused until `overwrite` is set.
	EXPECT_FALSE(run("asset.copy_in", args).has_value());
	{ std::ofstream{source} << "newer"; }
	ASSERT_TRUE(run("asset.copy_in",
					{{"sources", source.string()}, {"folder", (root / "dest").string()}, {"overwrite", true}})
						.has_value());
	m_undo.undo(*m_scene);
	std::string content;
	{ std::ifstream{root / "dest" / "a.txt"} >> content; }
	EXPECT_EQ(content, "new");
	m_undo.undo(*m_scene);
	EXPECT_FALSE(std::filesystem::exists(root / "dest" / "a.txt"));
	m_undo.redo(*m_scene);
	EXPECT_TRUE(std::filesystem::exists(root / "dest" / "a.txt"));
	// A missing folder is created, and goes with the undo.
	const auto fresh = root / "models" / "pickups";
	ASSERT_TRUE(run("asset.copy_in", {{"sources", source.string()}, {"folder", fresh.string()}}).has_value());
	EXPECT_TRUE(std::filesystem::exists(fresh / "a.txt"));
	m_undo.undo(*m_scene);
	EXPECT_FALSE(std::filesystem::exists(root / "models"));
	EXPECT_TRUE(std::filesystem::exists(root / "dest" / "a.txt"));
	std::filesystem::remove_all(root);
}
