/**
 * @file AssetEditCommands.h
 * @author Silmaen
 * @date 16/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <core/UUID.h>
#include <data/fonts/FontSettings.h>
#include <gui/widgets/NodeCanvas.h>
#include <scene/TilemapAsset.h>
#include <scene/Tileset.h>
#include <scene/component/Tilemap.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <vector>

namespace owl::nest::commands {

class CommandRegistry;

/**
 * @brief
 *  A font open in an editor tab: the `font.*` commands edit its extra ranges through its own undo history.
 */
class FontEditor {
public:
	FontEditor() = default;

	FontEditor(const FontEditor&) = default;

	FontEditor(FontEditor&&) = default;

	auto operator=(const FontEditor&) -> FontEditor& = default;

	auto operator=(FontEditor&&) -> FontEditor& = default;

	virtual ~FontEditor();

	/**
	 * @brief
	 *  The settings being edited.
	 * @return The charset settings.
	 */
	[[nodiscard]] virtual auto settings() const -> const data::fonts::FontSettings& = 0;

	/**
	 * @brief
	 *  Add an extra range at the end.
	 * @param[in] iRange The range; its bounds may come in any order.
	 */
	virtual void addRange(const data::fonts::CodePointRange& iRange) = 0;

	/**
	 * @brief
	 *  Replace an extra range; typing in the same range merges the undo entries.
	 * @param[in] iIndex Index of the range; ignored when out of bounds.
	 * @param[in] iRange The new range.
	 */
	virtual void setRange(size_t iIndex, const data::fonts::CodePointRange& iRange) = 0;

	/**
	 * @brief
	 *  Remove extra ranges.
	 * @param[in] iIndices Indices of the ranges; those out of bounds are ignored.
	 */
	virtual void removeRanges(const std::set<size_t>& iIndices) = 0;
};

/**
 * @brief
 *  A tileset open in an editor tab: the `tileset.*` commands edit it as one undo entry each.
 */
class TilesetEditor {
public:
	TilesetEditor() = default;

	TilesetEditor(const TilesetEditor&) = default;

	TilesetEditor(TilesetEditor&&) = default;

	auto operator=(const TilesetEditor&) -> TilesetEditor& = default;

	auto operator=(TilesetEditor&&) -> TilesetEditor& = default;

	virtual ~TilesetEditor();

	/**
	 * @brief
	 *  The tileset being edited.
	 * @return The tileset.
	 */
	[[nodiscard]] virtual auto tileset() const -> const scene::Tileset& = 0;

	/**
	 * @brief
	 *  Change the tileset as one undo entry.
	 * @param[in] iDescription Text of the undo entry.
	 * @param[in] iMutate What changes the tileset.
	 * @return True when the tileset differs afterwards.
	 */
	virtual auto edit(const std::string& iDescription, const std::function<void(scene::Tileset&)>& iMutate) -> bool = 0;

	/**
	 * @brief
	 *  Compose images into the atlas from a slot on, as one undo entry; a folder brings its images in name order.
	 * @param[in] iFrom First slot written.
	 * @param[in] iImages Image files or folders.
	 * @return True when the atlas changed.
	 */
	virtual auto insertTileImages(uint32_t iFrom, const std::vector<std::filesystem::path>& iImages) -> bool = 0;

	/**
	 * @brief
	 *  Clear the pixels and the metadata of tiles, as one undo entry.
	 * @param[in] iTiles Indices of the tiles.
	 * @return True when something was cleared.
	 */
	virtual auto clearTiles(const std::vector<uint32_t>& iTiles) -> bool = 0;

	/**
	 * @brief
	 *  Move tiles by an offset in the grid, pixels and metadata, as one undo entry.
	 * @param[in] iTiles Indices of the tiles.
	 * @param[in] iOffset Signed number of slots.
	 * @return True when the tiles moved.
	 */
	virtual auto moveTiles(const std::vector<uint32_t>& iTiles, int32_t iOffset) -> bool = 0;

	/**
	 * @brief
	 *  Resize the grid of the tileset (and of its composed atlas), as one undo entry.
	 * @param[in] iColumns Columns, at least 1.
	 * @param[in] iRows Rows, at least 1.
	 */
	virtual void resizeGrid(uint32_t iColumns, uint32_t iRows) = 0;
};

/**
 * @brief
 *  One cell written by `tilemap.set_cells`.
 */
struct CellWrite {
	/// Layer index.
	uint32_t layer = 0;
	/// Cell column.
	uint32_t x = 0;
	/// Cell row.
	uint32_t y = 0;
	/// The new content of the cell.
	scene::component::TileCell cell;
};

/**
 * @brief
 *  One corner set by `tilemap.set_corner_heights`.
 */
struct CornerWrite {
	/// Corner column, from 0 to the width of the grid.
	uint32_t x = 0;
	/// Corner row, from 0 to the height of the grid.
	uint32_t y = 0;
	/// The new height, in steps.
	uint8_t height = 0;
};

/**
 * @brief
 *  A tilemap open in an editor tab: the `tilemap.*` commands edit its layers as one undo entry each.
 */
class TilemapEditor {
public:
	TilemapEditor() = default;

	TilemapEditor(const TilemapEditor&) = default;

	TilemapEditor(TilemapEditor&&) = default;

	auto operator=(const TilemapEditor&) -> TilemapEditor& = default;

	auto operator=(TilemapEditor&&) -> TilemapEditor& = default;

	virtual ~TilemapEditor();

	/**
	 * @brief
	 *  The tilemap being edited.
	 * @return The tilemap asset.
	 */
	[[nodiscard]] virtual auto tilemap() const -> const scene::TilemapAsset& = 0;

	/**
	 * @brief
	 *  Change the tilemap as one undo entry.
	 * @param[in] iDescription Text of the undo entry.
	 * @param[in] iMutate What changes the tilemap.
	 * @return True when the content differs afterwards.
	 */
	virtual auto edit(const std::string& iDescription, const std::function<void(scene::TilemapAsset&)>& iMutate)
			-> bool = 0;

	/**
	 * @brief
	 *  Write cells as one undo entry that keeps only the chunks they touch.
	 * @param[in] iDescription Text of the undo entry.
	 * @param[in] iCells The cells and their new content.
	 * @return True when a cell changed.
	 */
	virtual auto writeCells(const std::string& iDescription, std::span<const CellWrite> iCells) -> bool = 0;

	/**
	 * @brief
	 *  Set corner heights as they are, without moving the neighbours, as one undo entry.
	 * @param[in] iDescription Text of the undo entry.
	 * @param[in] iCorners The corners and their new height.
	 * @return True when a corner moved.
	 */
	virtual auto setCornerHeights(const std::string& iDescription, std::span<const CornerWrite> iCorners) -> bool = 0;

	/**
	 * @brief
	 *  Set or remove the procedural generator of the tilemap, as one undo entry.
	 * @param[in] iGenerator The generator, or none to remove it.
	 */
	virtual void setGenerator(const std::optional<scene::TilemapGenerator>& iGenerator) = 0;

	/**
	 * @brief
	 *  Fill the region of the generator from its graph, as one undo entry.
	 * @param[in] iSeed Seed stored in the generator before generating, or none to keep its seed.
	 * @return True when tiles were written.
	 */
	virtual auto generate(std::optional<uint64_t> iSeed) -> bool = 0;
};

/**
 * @brief
 *  A `.owlflow` node graph open in an editor tab: the `nodegraph.*` commands edit its links through its own history.
 */
class NodeGraphEditor {
public:
	NodeGraphEditor() = default;

	NodeGraphEditor(const NodeGraphEditor&) = default;

	NodeGraphEditor(NodeGraphEditor&&) = default;

	auto operator=(const NodeGraphEditor&) -> NodeGraphEditor& = default;

	auto operator=(NodeGraphEditor&&) -> NodeGraphEditor& = default;

	virtual ~NodeGraphEditor();

	/**
	 * @brief
	 *  The canvas of the graph.
	 * @return The canvas.
	 */
	[[nodiscard]] virtual auto graph() const -> const gui::widgets::NodeCanvas& = 0;

	/**
	 * @brief
	 *  Replace the waypoints of a link as one undo entry.
	 * @param[in] iLink The link.
	 * @param[in] iWaypoints The new waypoints.
	 * @return False when the link does not exist or the waypoints do not change.
	 */
	virtual auto setLinkWaypoints(core::UUID iLink, const std::vector<math::vec2f>& iWaypoints) -> bool = 0;

	/**
	 * @brief
	 *  Recolour a link as one undo entry.
	 * @param[in] iLink The link.
	 * @param[in] iColor The colour name, empty for the default.
	 * @return False when the link does not exist or the colour does not change.
	 */
	virtual auto setLinkColor(core::UUID iLink, const std::string& iColor) -> bool = 0;
};

/**
 * @brief
 *  Register the `font.*`, `tileset.*`, `tilemap.*` and `nodegraph.*` commands.
 * @param[in,out] ioRegistry The registry.
 */
void addAssetEditCommands(CommandRegistry& ioRegistry);

}// namespace owl::nest::commands
