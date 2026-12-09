/**
 * @file Tileset.h
 * @author Silmaen
 * @date 02/05/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/FormatVersion.h"
#include "math/vectors.h"
#include "renderer/gpu/Texture.h"
#include "scene/TilemapTerrain.h"
#include "scene/nav/NavProfile.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace owl::renderer {
class Renderer;
}// namespace owl::renderer

namespace owl::scene {
/**
 * @brief
 *  Per-tile metadata stored alongside a `Tileset`.
 *
 * One entry per tile slot in the atlas (row-major from top-left). Holds
 * authoring-time annotations that drive runtime behaviour: collision flag for
 * physics generation, optional designer-friendly name shown in the editor's
 * tile palette.
 */
struct OWL_API TileMeta {
	/// Whether this tile produces a static collider when present in a tilemap.
	bool collidable = false;
	/// Optional human-readable name (shown in the tile palette tooltip).
	std::string name;
	/**
	 * @brief
	 *  Vertical scale of the wall in cell units when rendered by `RendererRaycast`.
	 *
	 * `1.0` is the default Wolfenstein-style ceiling-to-floor wall. Values above 1
	 * extend the wall **upward** (taller pillars, towers); values below 1 keep the
	 * wall on the floor but shorten its height (low half-walls). Walls are always
	 * bottom-anchored at floor level so a tall wall pokes into the sky and a
	 * short wall doesn't lift off the ground. Ignored by the 2D path.
	 */
	float wallHeight = 1.f;
	/**
	 * @brief
	 *  Whether the tile is rendered with alpha blending and lets rays continue past it.
	 *
	 * When true the raycast DDA does not stop at this tile — it records the hit
	 * and keeps stepping up to a per-frame budget so further walls (transparent
	 * or opaque) can be drawn behind. The collected hits are rendered
	 * back-to-front so the alpha-blended texture composites correctly. The
	 * project's transparency strategy is "alpha channel only": author the tile
	 * with a proper RGBA texture (PNG with alpha) — chroma keying is
	 * intentionally not supported.
	 */
	bool transparent = false;
	/**
	 * @brief
	 *  Sides of the cell this tile opens on the navigation graph (`nav::directionBit` mask), absent when the tile is not
	 *  part of a road graph.
	 *
	 * A road tile lists the neighbours it joins: a straight road along x is `east | west`, a dead end a single side, an
	 * isolated road tile an empty mask. Read by `nav::NavMode::Connections`. In the file: `connections: [east, west]`.
	 */
	std::optional<uint8_t> connections = std::nullopt;
};

/**
 * @brief
 *  The tiles drawn for one terrain (or overlay) id on each of the 19 slopes, and the foundations of its buildings.
 */
struct OWL_API SlopeSet {
	/// Terrain or overlay id of the cells the set applies to.
	int32_t id = -1;
	/// Tile index per slope (`-1`: fall back on the flat tile, then on `id`).
	std::array<int32_t, terrain::slopeCount> tiles{};
	/// Foundation tile index per slope, drawn instead of the slope when the cell has the foundation flag (`-1`: none).
	std::array<int32_t, terrain::slopeCount> foundations{};

	/**
	 * @brief
	 *  Build a set with no tile.
	 */
	SlopeSet() {
		tiles.fill(-1);
		foundations.fill(-1);
	}

	/**
	 * @brief
	 *  Comparison operator.
	 * @param[in] iOther The other set.
	 * @return True when both sets hold the same values.
	 */
	auto operator==(const SlopeSet& iOther) const -> bool = default;
};

/**
 * @brief
 *  Reusable tile atlas asset (`.owltileset`).
 *
 * A `Tileset` pairs an atlas texture with a fixed-size grid (`tileWidth × tileHeight`
 * cells, `columns × rows` slots) and one `TileMeta` per slot. Tilemaps reference
 * tiles into a tileset via row-major 0-based indices; index `-1` (any negative)
 * marks an empty cell.
 *
 * The on-disk format is YAML with the extension `.owltileset`:
 * ```yaml
 * Tileset: <name>
 * FormatVersion: 1
 * texture: <texture serialized name>     # optional
 * normalTexture: <texture serialized name>      # optional, tangent-space normals on the same grid (voxel worlds)
 * roughnessTexture: <texture serialized name>   # optional, roughness on the same grid, 50 % grey keeps a block
 * opacityTexture: <texture serialized name>     # optional, opacity on the same grid: red multiplies the atlas alpha
 * tileWidth: 32
 * tileHeight: 32
 * columns: 8
 * rows: 8
 * tiles:                                  # optional, only entries that differ from default
 *   - { index: 5, collidable: true, name: "wall" }
 *   - { index: 12, collidable: true }
 *   - { index: 3, connections: [east, west] }   # road tile: the sides it joins for the pathfinding
 * ```.
 *
 * Default `TileMeta` (every flag false, empty name) is implied for any slot
 * not listed under `tiles:` so authoring stays sparse — only special tiles
 * are written.
 */
class OWL_API Tileset final {
public:
	Tileset() = default;

	~Tileset() = default;

	Tileset(const Tileset&) = default;

	Tileset(Tileset&&) = default;

	auto operator=(const Tileset&) -> Tileset& = default;

	auto operator=(Tileset&&) -> Tileset& = default;

	/**
	 * @brief
	 *  File extension used by `.owltileset` assets (with leading dot).
	 * @return The extension literal (`".owltileset"`).
	 */
	static auto fileExtension() noexcept -> const char* { return ".owltileset"; }

	/**
	 * @brief
	 *  Format descriptor of the `.owltileset` files, with its migration chain.
	 * @return The Tileset format.
	 */
	[[nodiscard]] static auto format() -> const core::DocumentFormat&;

	/// Atlas texture (may be null while authoring).
	shared<renderer::gpu::Texture2D> texture;
	/// Tangent-space normal map on the grid of the atlas (OpenGL convention, green up); null for flat tiles.
	shared<renderer::gpu::Texture2D> normalTexture;
	/// Roughness map on the grid of the atlas: 50 % grey keeps the roughness of a voxel block, darker is smoother.
	shared<renderer::gpu::Texture2D> roughnessTexture;
	/// Opacity map on the grid of the atlas: its red channel multiplies the alpha of the atlas (black is cut out).
	shared<renderer::gpu::Texture2D> opacityTexture;
	/// Tile width in atlas pixels (>= 1).
	uint32_t tileWidth = 32;
	/// Tile height in atlas pixels (>= 1).
	uint32_t tileHeight = 32;
	/// Number of columns in the atlas (>= 1).
	uint32_t columns = 1;
	/// Number of rows in the atlas (>= 1).
	uint32_t rows = 1;
	/**
	 * @brief
	 *  Sampler filter applied to the atlas texture after load.
	 *
	 * `Nearest` for pixel-art / raycaster atlases (no filtering, no mipmaps); `PixelArt` for the same atlases seen
	 * from afar (sharp up close, mipmaps built cell by cell); `Linear` (the default) for everything else.
	 */
	renderer::gpu::FilterMode filterMode = renderer::gpu::FilterMode::Linear;
	/**
	 * @brief
	 *  Projection the tiles are drawn for.
	 */
	enum struct Kind : uint8_t {
		/// Square top-down or side tiles, drawn by the 2D tilemap renderer.
		Orthogonal,
		/// 2:1 diamond tiles, drawn by the isometric layer.
		Isometric,
	};
	/// Projection the tiles are drawn for (`kind` key, omitted when orthogonal).
	Kind kind = Kind::Orthogonal;
	/// Slope tables of the isometric terrain, one per terrain or overlay id that has slope variants (`slopes` key).
	std::vector<SlopeSet> slopeSets;
	/// Per-tile metadata, row-major. Resized to `columns * rows` on load and on `resize()`.
	std::vector<TileMeta> tiles;

	/**
	 * @brief
	 *  Total number of tile slots (`columns * rows`).
	 * @return The slot count.
	 */
	[[nodiscard]] auto tileCount() const noexcept -> uint32_t { return columns * rows; }

	/**
	 * @brief
	 *  Slope table of a terrain or overlay id.
	 * @param[in] iId The id stored in the cells.
	 * @return The set, or null when the id has no slope variant.
	 */
	[[nodiscard]] auto findSlopeSet(int32_t iId) const -> const SlopeSet*;

	/**
	 * @brief
	 *  Tile to draw for an id on a slope.
	 * @param[in] iId The terrain or overlay id stored in the cell.
	 * @param[in] iSlope The slope of the cell, `[0, terrain::slopeCount)`.
	 * @param[in] iFoundation Whether the cell asks for its foundation.
	 * @return The slope tile, else the flat tile, else `iId` itself (an id without a set is a tile index).
	 */
	[[nodiscard]] auto resolveTile(int32_t iId, uint8_t iSlope, bool iFoundation = false) const -> int32_t;

	/**
	 * @brief
	 *  Resize the atlas grid and reset per-tile metadata to defaults.
	 *
	 * Any previously stored metadata is discarded — caller is expected to
	 * re-author after a resize. For non-destructive growth use the
	 * `addRow` / `addColumn` helpers instead.
	 * @param[in] iColumns New column count (>= 1).
	 * @param[in] iRows New row count (>= 1).
	 */
	void resize(uint32_t iColumns, uint32_t iRows);

	/**
	 * @brief
	 *  Append a new row of empty tile slots at the bottom of the atlas, preserving existing metadata.
	 */
	void addRow();

	/**
	 * @brief
	 *  Remove the last row of tile slots (no-op when only one row remains).
	 */
	void removeRow();

	/**
	 * @brief
	 *  Append a new column of empty tile slots at the right of the atlas, preserving existing metadata.
	 */
	void addColumn();

	/**
	 * @brief
	 *  Remove the last column of tile slots (no-op when only one column remains).
	 */
	void removeColumn();

	/**
	 * @brief
	 *  Swap two tile slots' metadata in the grid (visual reordering of tile metadata).
	 *
	 * Out-of-range indices are silently ignored. The texture pixels are not modified — only
	 * the per-tile metadata (collidable / name / chroma key) is exchanged.
	 * @param[in] iLhs Index of the first slot.
	 * @param[in] iRhs Index of the second slot.
	 */
	void swapTiles(uint32_t iLhs, uint32_t iRhs);

	/**
	 * @brief
	 *  Compute the four UV corners for a given tile index.
	 *
	 * UVs map the tile to the atlas using `tileWidth × tileHeight` slots. The
	 * returned order matches `Quad2DData::textureCoords`: bottom-left, bottom-right,
	 * top-right, top-left (all in [0, 1]).
	 * @param[in] iIndex 0-based tile index. Out-of-range indices return the full atlas (0..1).
	 * @return Four UV corners, ready to feed into `Quad2DData::textureCoords`.
	 */
	[[nodiscard]] auto getTileUv(uint32_t iIndex) const -> std::array<math::vec2, 4>;

	/**
	 * @brief
	 *  Look up the metadata for a tile, returning a default for out-of-range indices.
	 * @param[in] iIndex 0-based tile index.
	 * @return The tile metadata.
	 */
	[[nodiscard]] auto getTileMeta(uint32_t iIndex) const -> const TileMeta&;

	/**
	 * @brief
	 *  Whether the tile at the given index is flagged collidable.
	 * @param[in] iIndex 0-based tile index.
	 * @return True if the slot exists and is collidable.
	 */
	[[nodiscard]] auto isCollidable(uint32_t iIndex) const -> bool;

	/**
	 * @brief
	 *  Apply `filterMode` to the atlas, normal, roughness and opacity textures; `PixelArt` builds their mipmaps cell by cell
	 *  on the `tileWidth x tileHeight` grid. Call it after changing the mode or the tile size.
	 */
	void applyFilterMode() const;

	/**
	 * @brief
	 *  Serialize the tileset to a YAML string.
	 * @param[in] iName Optional display name written under the `Tileset:` key.
	 * @return The YAML document as a string.
	 */
	[[nodiscard]] auto serializeToString(std::string_view iName = "") const -> std::string;

	/**
	 * @brief
	 *  Populate the tileset from a YAML string (tileset is reset on success).
	 * @param[in,out] ioRenderer The engine renderer loading the textures.
	 * @param[in] iYaml The YAML document.
	 * @return True on success, false on malformed input (tileset left unchanged).
	 */
	[[nodiscard]] auto deserializeFromString(renderer::Renderer& ioRenderer, std::string_view iYaml) -> bool;

	/**
	 * @brief
	 *  Save the tileset to disk. Atomic: a failed write keeps the previous file.
	 * @param[in] iPath Destination file (`.owltileset` is conventional).
	 * @param[in] iName Optional display name; defaults to the file stem.
	 * @return True on success.
	 */
	[[nodiscard]] auto saveToFile(const std::filesystem::path& iPath, std::string_view iName = "") const -> bool;

	/**
	 * @brief
	 *  Load the tileset from disk.
	 * @param[in,out] ioRenderer The engine renderer loading the textures.
	 * @param[in] iPath Source file.
	 * @return True on success.
	 */
	[[nodiscard]] auto loadFromFile(renderer::Renderer& ioRenderer, const std::filesystem::path& iPath) -> bool;
};

}// namespace owl::scene
