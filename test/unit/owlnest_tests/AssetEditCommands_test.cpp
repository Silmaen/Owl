/**
 * @file AssetEditCommands_test.cpp
 * @author Silmaen
 * @date 16/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 *
 * Headless tests of the `font.*`, `tileset.*`, `tilemap.*` and `nodegraph.*` commands on open documents.
 */

#include "commands/AssetEditCommands.h"
#include "commands/CommandRegistry.h"
#include "commands/DocumentCommands.h"
#include "document/FontDocument.h"
#include "document/NodeGraphDocument.h"
#include "document/TilemapDocument.h"
#include "document/TilesetDocument.h"
#include "testHelper.h"

#include <core/Log.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

using namespace owl;
using namespace owl::nest;
using namespace owl::nest::commands;
using gui::widgets::Node;
using gui::widgets::PinKind;

namespace {

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wweak-vtables")
// A node graph whose canvas the test fills.
class TestGraph final : public NodeGraphDocument {
public:
	auto testCanvas() -> gui::widgets::NodeCanvas& { return m_canvas; }
};

// The documents of the test, found by their path.
class TestHost final : public DocumentHost {
public:
	auto openFont(const std::filesystem::path& iPath) -> FontEditor* override {
		return iPath == font.filePath() ? &font : nullptr;
	}

	auto openTileset(const std::filesystem::path& iPath) -> TilesetEditor* override {
		return iPath == tileset.filePath() ? &tileset : nullptr;
	}

	auto openTilemap(const std::filesystem::path& iPath) -> TilemapEditor* override {
		return iPath == tilemap.filePath() ? &tilemap : nullptr;
	}

	auto openNodeGraph(const std::filesystem::path& iPath) -> NodeGraphEditor* override {
		return iPath == graph.filePath() ? &graph : nullptr;
	}

	auto openSoundCue(const std::filesystem::path& /*iPath*/) -> SoundCueEditor* override { return nullptr; }

	auto openLocalisation(const std::filesystem::path& /*iPath*/) -> LocalisationEditor* override { return nullptr; }

	auto openDataTable(const std::filesystem::path& /*iPath*/) -> DataTableEditor* override { return nullptr; }

	auto openDialogue(const std::filesystem::path& /*iPath*/) -> DialogueEditor* override { return nullptr; }

	auto openSequence(const std::filesystem::path& /*iPath*/) -> SequenceEditor* override { return nullptr; }

	auto openBehaviourTree(const std::filesystem::path& /*iPath*/) -> BehaviourTreeEditor* override { return nullptr; }

	auto openVisualScript(const std::filesystem::path& /*iPath*/) -> VisualScriptEditor* override { return nullptr; }

	auto openHudTheme(const std::filesystem::path& /*iPath*/) -> HudThemeEditor* override { return nullptr; }

	auto openMaterial(const std::filesystem::path& /*iPath*/) -> MaterialEditor* override { return nullptr; }

	FontDocument font;
	TilesetDocument tileset;
	TilemapDocument tilemap;
	TestGraph graph;
};

class AssetEditCommandsTest : public ::testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		m_root = std::filesystem::temp_directory_path() / "owl_asset_edit_commands_test";
		std::filesystem::remove_all(m_root);
		std::filesystem::create_directories(m_root);
		m_fontFile = m_root / "Edit.ttf";
		std::filesystem::copy_file(test::getRootPath() / "engine_assets" / "fonts" / "OpenSans-Regular.ttf",
								   m_fontFile);
		m_host.font.onAttach(nullptr);
		ASSERT_TRUE(m_host.font.loadFromFile(m_fontFile));
		m_host.tileset.onAttach(nullptr);
		m_host.tileset.tileset().tileWidth = 2;
		m_host.tileset.tileset().tileHeight = 2;
		m_host.tileset.tileset().resize(2, 1);
		m_tilesetFile = m_root / "blocks.owltileset";
		ASSERT_TRUE(m_host.tileset.saveAs(m_tilesetFile));
		m_host.tilemap.onAttach(nullptr);
		m_tilemapFile = m_root / "level.owltilemap";
		ASSERT_TRUE(m_host.tilemap.saveAs(m_tilemapFile));
		m_host.graph.onAttach(nullptr);
		m_graphFile = m_root / "flow.owlflow";
		for (auto* node: {&m_from, &m_to}) {
			node->id = core::UUID{};
			node->title = "node";
			node->inputs.push_back(
					{.id = core::UUID{}, .label = "in", .typeTag = {}, .kind = PinKind::Input, .labelColor = {}});
			node->outputs.push_back(
					{.id = core::UUID{}, .label = "out", .typeTag = {}, .kind = PinKind::Output, .labelColor = {}});
			m_host.graph.testCanvas().addNode(*node);
		}
		m_link = m_host.graph.testCanvas().addLink(m_from.outputs[0].id, m_to.inputs[0].id);
		ASSERT_TRUE(m_host.graph.saveAs(m_graphFile));
	}

	void TearDown() override {
		m_host.font.onDetach();
		m_host.tileset.onDetach();
		m_host.tilemap.onDetach();
		m_host.graph.onDetach();
		std::filesystem::remove_all(m_root);
		core::Log::invalidate();
	}

	auto run(const std::string& iName, CommandArgs iArgs, const std::filesystem::path& iPath)
			-> expected<CommandResult, CommandFailure> {
		iArgs.set("path", iPath.generic_string());
		CommandContext context;
		context.documents = &m_host;
		return m_registry.execute(iName, iArgs, context);
	}

	std::filesystem::path m_root;
	std::filesystem::path m_fontFile;
	std::filesystem::path m_tilesetFile;
	std::filesystem::path m_tilemapFile;
	std::filesystem::path m_graphFile;
	Node m_from;
	Node m_to;
	core::UUID m_link{0};
	TestHost m_host;
	CommandRegistry m_registry;
};
OWL_DIAG_POP

}// namespace

TEST_F(AssetEditCommandsTest, CreateWritesATilesetAndATilemap) {
	const auto tileset = m_root / "tiles" / "ground.owltileset";
	ASSERT_TRUE(run("tileset.create", {{"columns", int64_t{8}}, {"rows", int64_t{2}}, {"tile_width", int64_t{16}}},
					tileset));
	TilesetDocument read;
	read.onAttach(nullptr);
	ASSERT_TRUE(read.loadFromFile(tileset));
	EXPECT_EQ(read.tileset().tileWidth, 16u);
	EXPECT_EQ(read.tileset().tileHeight, 32u);
	read.onDetach();
	EXPECT_FALSE(run("tileset.create", {}, tileset));
	EXPECT_FALSE(run("tileset.create", {}, m_root / "ground.png"));
	EXPECT_FALSE(run("tileset.create", {{"rows", int64_t{0}}}, m_root / "flat.owltileset"));

	const auto tilemap = m_root / "maps" / "cave.owltilemap";
	ASSERT_TRUE(run("tilemap.create",
					{{"width", int64_t{24}},
					 {"cell_size", 0.5},
					 {"layer", std::string{"floor"}},
					 {"tileset", std::string{"tiles/ground.owltileset"}}},
					tilemap));
	scene::TilemapAsset map;
	ASSERT_TRUE(map.loadFromFile(tilemap));
	EXPECT_EQ(map.width, 24u);
	EXPECT_EQ(map.height, 16u);
	EXPECT_FLOAT_EQ(map.cellSize, 0.5f);
	ASSERT_EQ(map.layers.size(), 1u);
	EXPECT_EQ(map.tilesetPath, "tiles/ground.owltileset");
	EXPECT_FALSE(run("tilemap.create", {}, tilemap));
	EXPECT_FALSE(run("tilemap.create", {{"cell_size", -1.0}}, m_root / "bad.owltilemap"));
}

TEST_F(AssetEditCommandsTest, FontRangesAreEditedThroughTheHistory) {
	ASSERT_TRUE(run("font.add_range", {{"first", int64_t{0x400}}, {"last", int64_t{0x4FF}}}, m_fontFile));
	ASSERT_TRUE(run("font.add_range", {{"first", int64_t{0x2190}}, {"last", int64_t{0x21FF}}}, m_fontFile));
	ASSERT_EQ(m_host.font.settings().extraRanges.size(), 2u);
	ASSERT_TRUE(run("font.set_range", {{"index", int64_t{0}}, {"first", int64_t{0x370}}, {"last", int64_t{0x3FF}}},
					m_fontFile));
	EXPECT_EQ(m_host.font.settings().extraRanges[0].first, 0x370u);
	EXPECT_FALSE(
			run("font.set_range", {{"index", int64_t{7}}, {"first", int64_t{1}}, {"last", int64_t{2}}}, m_fontFile));
	EXPECT_FALSE(run("font.remove_ranges", {{"indices", "x"}}, m_fontFile));
	ASSERT_TRUE(run("font.remove_ranges", {{"indices", "0, 1"}}, m_fontFile));
	EXPECT_TRUE(m_host.font.settings().extraRanges.empty());
	m_host.font.performUndo();
	EXPECT_EQ(m_host.font.settings().extraRanges.size(), 2u);
	EXPECT_FALSE(run("font.add_range", {{"first", int64_t{1}}, {"last", int64_t{2}}}, m_root / "other.ttf"));
}

TEST_F(AssetEditCommandsTest, TilesetEditsAreOneUndoEntryEach) {
	ASSERT_TRUE(run("tileset.set_filter", {{"filter", "Nearest"}}, m_tilesetFile));
	EXPECT_EQ(m_host.tileset.tileset().filterMode, renderer::gpu::FilterMode::Nearest);
	EXPECT_FALSE(run("tileset.set_filter", {{"filter", "Nearest"}}, m_tilesetFile));
	ASSERT_TRUE(run("tileset.set_kind", {{"kind", "Isometric"}}, m_tilesetFile));
	EXPECT_EQ(m_host.tileset.tileset().kind, scene::Tileset::Kind::Isometric);
	ASSERT_TRUE(run("tileset.add_slope_set", {{"id", int64_t{1}}}, m_tilesetFile));
	ASSERT_EQ(m_host.tileset.tileset().slopeSets.size(), 1u);
	ASSERT_TRUE(run("tileset.set_slope_set_id", {{"index", int64_t{0}}, {"id", int64_t{3}}}, m_tilesetFile));
	EXPECT_EQ(m_host.tileset.tileset().slopeSets[0].id, 3);
	ASSERT_TRUE(run("tileset.set_slope_tile", {{"index", int64_t{0}}, {"slope", int64_t{2}}, {"tile", int64_t{1}}},
					m_tilesetFile));
	EXPECT_EQ(m_host.tileset.tileset().slopeSets[0].tiles[2], 1);
	ASSERT_TRUE(run("tileset.set_slope_tile",
					{{"index", int64_t{0}}, {"slope", int64_t{2}}, {"tile", int64_t{0}}, {"foundation", true}},
					m_tilesetFile));
	EXPECT_EQ(m_host.tileset.tileset().slopeSets[0].foundations[2], 0);
	EXPECT_FALSE(run("tileset.set_slope_tile", {{"index", int64_t{4}}, {"slope", int64_t{0}}, {"tile", int64_t{0}}},
					 m_tilesetFile));
	ASSERT_TRUE(
			run("tileset.set_tile_connections", {{"tile", int64_t{0}}, {"connections", int64_t{5}}}, m_tilesetFile));
	EXPECT_EQ(m_host.tileset.tileset().tiles[0].connections, std::optional<uint8_t>{5});
	ASSERT_TRUE(
			run("tileset.set_tile_connections", {{"tile", int64_t{0}}, {"connections", int64_t{-1}}}, m_tilesetFile));
	EXPECT_FALSE(m_host.tileset.tileset().tiles[0].connections.has_value());
	EXPECT_FALSE(
			run("tileset.set_tile_connections", {{"tile", int64_t{0}}, {"connections", int64_t{16}}}, m_tilesetFile));
	ASSERT_TRUE(run("tileset.remove_slope_set", {{"index", int64_t{0}}}, m_tilesetFile));
	EXPECT_TRUE(m_host.tileset.tileset().slopeSets.empty());
	m_host.tileset.performUndo();
	EXPECT_EQ(m_host.tileset.tileset().slopeSets.size(), 1u);
}

TEST_F(AssetEditCommandsTest, TilemapLayersAreEditedThroughTheHistory) {
	const auto layers = m_host.tilemap.tilemap().layers.size();
	ASSERT_TRUE(run("tilemap.add_layer", {{"name", "fog"}}, m_tilemapFile));
	ASSERT_TRUE(run("tilemap.add_layer", {}, m_tilemapFile));
	ASSERT_EQ(m_host.tilemap.tilemap().layers.size(), layers + 2);
	EXPECT_EQ(m_host.tilemap.tilemap().layers[layers].name, "fog");
	ASSERT_TRUE(
			run("tilemap.rename_layer", {{"index", static_cast<int64_t>(layers)}, {"name", "mist"}}, m_tilemapFile));
	EXPECT_EQ(m_host.tilemap.tilemap().layers[layers].name, "mist");
	ASSERT_TRUE(run("tilemap.set_layer_visible", {{"index", static_cast<int64_t>(layers)}, {"visible", false}},
					m_tilemapFile));
	EXPECT_FALSE(m_host.tilemap.tilemap().layers[layers].visible);
	ASSERT_TRUE(run("tilemap.set_layer_parallax", {{"index", static_cast<int64_t>(layers)}, {"x", 0.5}, {"y", 9.0}},
					m_tilemapFile));
	EXPECT_FLOAT_EQ(m_host.tilemap.tilemap().layers[layers].parallax.y(), 4.f);
	ASSERT_TRUE(run("tilemap.move_layer", {{"index", static_cast<int64_t>(layers)}, {"down", true}}, m_tilemapFile));
	EXPECT_EQ(m_host.tilemap.tilemap().layers[layers + 1].name, "mist");
	EXPECT_FALSE(
			run("tilemap.move_layer", {{"index", static_cast<int64_t>(layers + 1)}, {"down", true}}, m_tilemapFile));
	ASSERT_TRUE(run("tilemap.remove_layer", {{"index", static_cast<int64_t>(layers)}}, m_tilemapFile));
	EXPECT_EQ(m_host.tilemap.tilemap().layers.size(), layers + 1);
	EXPECT_FALSE(run("tilemap.remove_layer", {{"index", int64_t{99}}}, m_tilemapFile));
	ASSERT_TRUE(run("tilemap.set_tileset", {{"tileset", "tiles/ground.owltileset"}}, m_tilemapFile));
	EXPECT_EQ(m_host.tilemap.tilemap().tilesetPath, std::filesystem::path{"tiles/ground.owltileset"});
	ASSERT_TRUE(run("tilemap.set_tileset", {{"tileset", ""}}, m_tilemapFile));
	EXPECT_TRUE(m_host.tilemap.tilemap().tilesetPath.empty());
	m_host.tilemap.performUndo();
	EXPECT_FALSE(m_host.tilemap.tilemap().tilesetPath.empty());
}

TEST_F(AssetEditCommandsTest, TilesetGridAndTilesAreEditedThroughCommands) {
	ASSERT_TRUE(run("tileset.resize_grid", {{"columns", int64_t{3}}, {"rows", int64_t{2}}}, m_tilesetFile));
	EXPECT_EQ(m_host.tileset.tileset().columns, 3u);
	EXPECT_EQ(m_host.tileset.tileset().rows, 2u);
	EXPECT_FALSE(run("tileset.resize_grid", {{"columns", int64_t{3}}}, m_tilesetFile));
	EXPECT_FALSE(run("tileset.resize_grid", {{"columns", int64_t{0}}}, m_tilesetFile));
	ASSERT_TRUE(run("tileset.set_tile_size", {{"width", int64_t{4}}}, m_tilesetFile));
	EXPECT_EQ(m_host.tileset.tileset().tileWidth, 4u);
	EXPECT_EQ(m_host.tileset.tileset().tileHeight, 2u);
	ASSERT_TRUE(run("tileset.set_tile_meta",
					{{"tile", int64_t{1}}, {"name", "grass"}, {"collidable", true}, {"wall_height", 12.0}},
					m_tilesetFile));
	const auto& meta = m_host.tileset.tileset().tiles[1];
	EXPECT_EQ(meta.name, "grass");
	EXPECT_TRUE(meta.collidable);
	EXPECT_FLOAT_EQ(meta.wallHeight, 8.f);
	EXPECT_FALSE(run("tileset.set_tile_meta", {{"tile", int64_t{1}}, {"name", "grass"}}, m_tilesetFile));
	EXPECT_FALSE(run("tileset.set_tile_meta", {{"tile", int64_t{40}}}, m_tilesetFile));
	EXPECT_FALSE(run("tileset.clear_tiles", {{"tiles", "0 x"}}, m_tilesetFile));
	EXPECT_FALSE(run("tileset.move_tiles", {{"tiles", "99"}, {"offset", int64_t{1}}}, m_tilesetFile));
	EXPECT_FALSE(run("tileset.set_texture", {{"map", "albedo"}}, m_tilesetFile));
	EXPECT_FALSE(run("tileset.insert_tile_images", {{"from", int64_t{0}}, {"images", " ; "}}, m_tilesetFile));
	m_host.tileset.performUndo();
	EXPECT_FALSE(m_host.tileset.tileset().tiles[1].collidable);
}

TEST_F(AssetEditCommandsTest, TilemapGesturesAreEditedThroughCommands) {
	ASSERT_TRUE(run("tilemap.resize", {{"width", int64_t{6}}, {"height", int64_t{4}}}, m_tilemapFile));
	EXPECT_EQ(m_host.tilemap.tilemap().width, 6u);
	EXPECT_EQ(m_host.tilemap.tilemap().height, 4u);
	EXPECT_FALSE(run("tilemap.resize", {{"width", int64_t{0}}}, m_tilemapFile));
	if (m_host.tilemap.tilemap().layers.empty()) {
		ASSERT_TRUE(run("tilemap.add_layer", {}, m_tilemapFile));
	}
	ASSERT_TRUE(run("tilemap.set_cells", {{"cells", "0 1 2 5; 0 3 1 7 2 1"}, {"description", "Paint tiles"}},
					m_tilemapFile));
	EXPECT_EQ(m_host.tilemap.tilemap().getTile(0, 1, 2), 5);
	const auto cell = m_host.tilemap.tilemap().layers[0].getCell(3, 1);
	EXPECT_EQ(cell.terrain, 7);
	EXPECT_EQ(cell.overlay, 2);
	EXPECT_EQ(cell.flags, 1u);
	EXPECT_FALSE(run("tilemap.set_cells", {{"cells", "0 1 2 5"}}, m_tilemapFile));
	EXPECT_FALSE(run("tilemap.set_cells", {{"cells", "0 60 2 5"}}, m_tilemapFile));
	EXPECT_FALSE(run("tilemap.set_cells", {{"cells", "zero"}}, m_tilemapFile));
	m_host.tilemap.performUndo();
	EXPECT_NE(m_host.tilemap.tilemap().getTile(0, 1, 2), 5);
	ASSERT_TRUE(run("tilemap.set_corner_heights", {{"corners", "2 2 3; 6 4 1"}}, m_tilemapFile));
	EXPECT_EQ(m_host.tilemap.tilemap().getCornerHeight(2, 2), 3u);
	EXPECT_EQ(m_host.tilemap.tilemap().getCornerHeight(6, 4), 1u);
	EXPECT_EQ(m_host.tilemap.tilemap().getCornerHeight(2, 3), 0u);
	EXPECT_FALSE(run("tilemap.set_corner_heights", {{"corners", "7 0 1"}}, m_tilemapFile));
	m_host.tilemap.performUndo();
	EXPECT_EQ(m_host.tilemap.tilemap().getCornerHeight(2, 2), 0u);
	ASSERT_TRUE(run("tilemap.set_cell_size", {{"size", 0.5}}, m_tilemapFile));
	EXPECT_FLOAT_EQ(m_host.tilemap.tilemap().cellSize, 0.5f);
	EXPECT_FALSE(run("tilemap.set_cell_size", {{"size", -1.0}}, m_tilemapFile));
	EXPECT_FALSE(run("tilemap.generate", {}, m_tilemapFile));
	ASSERT_TRUE(run("tilemap.set_generator",
					{{"graph", "maps/caves.owlpcg"}, {"seed", int64_t{4}}, {"size", math::vec2{3.f, 2.f}}},
					m_tilemapFile));
	ASSERT_TRUE(m_host.tilemap.tilemap().generator.has_value());
	EXPECT_EQ(m_host.tilemap.tilemap().generator->seed, 4u);
	EXPECT_EQ(m_host.tilemap.tilemap().generator->size, (math::vec2ui{3, 2}));
	EXPECT_FALSE(run("tilemap.generate", {}, m_tilemapFile));
	ASSERT_TRUE(run("tilemap.set_generator", {{"remove", true}}, m_tilemapFile));
	EXPECT_FALSE(m_host.tilemap.tilemap().generator.has_value());
	EXPECT_FALSE(run("tilemap.set_generator", {{"remove", true}}, m_tilemapFile));
}

TEST_F(AssetEditCommandsTest, LinkWaypointsAndColoursGoThroughTheGraphHistory) {
	const auto id = std::to_string(static_cast<uint64_t>(m_link));
	ASSERT_TRUE(run("nodegraph.set_link_waypoints", {{"link", id}, {"points", "10,20; 30,40"}}, m_graphFile));
	const auto* link = m_host.graph.graph().findLink(m_link);
	ASSERT_NE(link, nullptr);
	ASSERT_EQ(link->waypoints.size(), 2u);
	EXPECT_FLOAT_EQ(link->waypoints[1].y(), 40.f);
	EXPECT_FALSE(run("nodegraph.set_link_waypoints", {{"link", id}, {"points", "10,20; 30,40"}}, m_graphFile));
	EXPECT_FALSE(run("nodegraph.set_link_waypoints", {{"link", id}, {"points", "oops"}}, m_graphFile));
	EXPECT_FALSE(run("nodegraph.set_link_waypoints", {{"link", "1"}, {"points", ""}}, m_graphFile));
	ASSERT_TRUE(run("nodegraph.set_link_color", {{"link", id}, {"color", "red"}}, m_graphFile));
	EXPECT_EQ(m_host.graph.graph().findLink(m_link)->color, "red");
	m_host.graph.nodeGraphUndoManager().undo(m_host.graph.testCanvas());
	EXPECT_TRUE(m_host.graph.graph().findLink(m_link)->color.empty());
	m_host.graph.nodeGraphUndoManager().undo(m_host.graph.testCanvas());
	EXPECT_TRUE(m_host.graph.graph().findLink(m_link)->waypoints.empty());
}
