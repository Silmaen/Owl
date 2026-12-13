/**
 * @file Chunk.h
 * @author Silmaen
 * @date 03/06/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "data/voxel/Block.h"
#include "math/vectors.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace owl::data::voxel {

/// Edge length of a cubic chunk in blocks (chunks are `g_ChunkSize` cubed).
constexpr uint32_t g_ChunkSize = 16;

/// Number of blocks in one chunk (`g_ChunkSize` cubed).
constexpr uint32_t g_ChunkVolume = g_ChunkSize * g_ChunkSize * g_ChunkSize;

/**
 * @brief
 *  Flatten local block coordinates into a linear chunk storage index.
 *
 * Layout is Y-major then Z then X, so iterating X fastest walks contiguous
 * memory. Coordinates are assumed in range `[0, g_ChunkSize)`.
 * @param[in] iX Local x in `[0, g_ChunkSize)`.
 * @param[in] iY Local y in `[0, g_ChunkSize)`.
 * @param[in] iZ Local z in `[0, g_ChunkSize)`.
 * @return The linear index into the chunk block array.
 */
[[nodiscard]] constexpr auto localIndex(const uint32_t iX, const uint32_t iY, const uint32_t iZ) -> uint32_t {
	return (iY * g_ChunkSize + iZ) * g_ChunkSize + iX;
}

/**
 * @brief
 *  Floored integer division (rounds toward negative infinity).
 *
 * Plain C++ integer division truncates toward zero, which maps negative world
 * coordinates to the wrong chunk; this helper gives the correct tiling for the
 * whole integer range.
 * @param[in] iValue The dividend.
 * @param[in] iDivisor The divisor (assumed strictly positive).
 * @return `floor(iValue / iDivisor)`.
 */
[[nodiscard]] constexpr auto floorDiv(const int32_t iValue, const int32_t iDivisor) -> int32_t {
	const int32_t quotient = iValue / iDivisor;
	const int32_t remainder = iValue % iDivisor;
	return (remainder != 0 && (remainder < 0) != (iDivisor < 0)) ? quotient - 1 : quotient;
}

/**
 * @brief
 *  Convert world block coordinates to the coordinate of the containing chunk.
 * @param[in] iWorld World block position.
 * @return The chunk coordinate (each axis floor-divided by `g_ChunkSize`).
 */
[[nodiscard]] OWL_API auto worldToChunk(const math::vec3i& iWorld) -> math::vec3i;

/**
 * @brief
 *  Convert world block coordinates to local coordinates inside their chunk.
 * @param[in] iWorld World block position.
 * @return The local position, each component in `[0, g_ChunkSize)`.
 */
[[nodiscard]] OWL_API auto worldToLocal(const math::vec3i& iWorld) -> math::vec3i;

/**
 * @brief
 *  A fixed-size cubic block of voxels (`g_ChunkSize` cubed `BlockId` values).
 *
 * A chunk owns block ids, their packed metadata and a dirty flag; what a block is (textures, opacity, collision)
 * lives in the shared `BlockRegistry`. A uniform chunk (all air, all stone) stores one cell and no grid; otherwise the
 * grid holds a byte per cell indexing a palette of the distinct cells, two bytes past 256 of them. The chunk knows its
 * own coordinate purely for debugging and editor display — ownership and
 * neighbour resolution are the `VoxelWorld`'s responsibility.
 */
class OWL_API Chunk final {
public:
	Chunk();

	/**
	 * @brief
	 *  Construct an all-air chunk at a given chunk coordinate.
	 * @param[in] iCoord The chunk coordinate this chunk occupies.
	 */
	explicit Chunk(const math::vec3i& iCoord);

	~Chunk() = default;

	/**
	 * @brief
	 *  Copy constructor: the copy shares the source revision (stamping the source first if needed).
	 * @param[in] iOther The chunk to copy.
	 */
	Chunk(const Chunk& iOther);

	Chunk(Chunk&&) = default;

	/**
	 * @brief
	 *  Copy assignment: the copy shares the source revision (stamping the source first if needed).
	 * @param[in] iOther The chunk to copy.
	 * @return This chunk.
	 */
	auto operator=(const Chunk& iOther) -> Chunk&;

	auto operator=(Chunk&&) -> Chunk& = default;

	/**
	 * @brief
	 *  Read the block at local coordinates.
	 * @param[in] iX Local x.
	 * @param[in] iY Local y.
	 * @param[in] iZ Local z.
	 * @return The block id, or `g_AirBlock` for out-of-range coordinates.
	 */
	[[nodiscard]] auto getBlock(int32_t iX, int32_t iY, int32_t iZ) const -> BlockId;

	/**
	 * @brief
	 *  Read the packed metadata at local coordinates.
	 * @param[in] iX Local x.
	 * @param[in] iY Local y.
	 * @param[in] iZ Local z.
	 * @return The packed metadata, or `g_DefaultMeta` for out-of-range coordinates.
	 */
	[[nodiscard]] auto getMeta(int32_t iX, int32_t iY, int32_t iZ) const -> PackedMeta;

	/**
	 * @brief
	 *  Write the block (and its metadata) at local coordinates, marking the chunk dirty on change.
	 *
	 * Out-of-range coordinates are silently ignored. The dirty flag is only set
	 * when the stored id or metadata actually changes.
	 * @param[in] iX Local x.
	 * @param[in] iY Local y.
	 * @param[in] iZ Local z.
	 * @param[in] iBlock The block id to store.
	 * @param[in] iMeta The packed metadata to store (defaults to none).
	 */
	void setBlock(int32_t iX, int32_t iY, int32_t iZ, BlockId iBlock, PackedMeta iMeta = g_DefaultMeta);

	/**
	 * @brief
	 *  Write only the packed metadata at local coordinates, marking the chunk dirty on change.
	 * @param[in] iX Local x.
	 * @param[in] iY Local y.
	 * @param[in] iZ Local z.
	 * @param[in] iMeta The packed metadata to store.
	 */
	void setMeta(int32_t iX, int32_t iY, int32_t iZ, PackedMeta iMeta);

	/**
	 * @brief
	 *  Set every block in the chunk to one id and mark it dirty.
	 * @param[in] iBlock The block id to fill with.
	 */
	void fill(BlockId iBlock);

	/**
	 * @brief
	 *  Whether the chunk contains only air (constant time: the non-air count is kept by every write).
	 * @return True if no non-air block is present.
	 */
	[[nodiscard]] auto isEmpty() const noexcept -> bool { return m_solidCount == 0; }

	/**
	 * @brief
	 *  Content revision: a process-unique number that changes whenever the chunk's blocks change.
	 *
	 * Every write (and `markDirty`, which neighbour edits use) invalidates the revision; the next call stamps a new
	 * one from a global counter, so two different contents never share a revision, across chunks and worlds. A copy
	 * keeps the revision of its source (same content). Asynchronous meshing tags its result with the revision it
	 * read and drops the result when the chunk moved on meanwhile. Not thread-safe: call it on the thread that owns
	 * the chunk.
	 * @return The current content revision (never 0).
	 */
	[[nodiscard]] auto getRevision() const -> uint64_t;

	/**
	 * @brief
	 *  The chunk coordinate this chunk occupies.
	 * @return The chunk coordinate.
	 */
	[[nodiscard]] auto getCoord() const noexcept -> const math::vec3i& { return m_coord; }

	/**
	 * @brief
	 *  Set the chunk coordinate (does not touch block data or the dirty flag).
	 * @param[in] iCoord The new chunk coordinate.
	 */
	void setCoord(const math::vec3i& iCoord) noexcept { m_coord = iCoord; }

	/**
	 * @brief
	 *  Whether the chunk has unsaved / un-remeshed changes.
	 * @return True if the chunk was modified since the last `markClean`.
	 */
	[[nodiscard]] auto isDirty() const noexcept -> bool { return m_dirty; }

	/**
	 * @brief
	 *  Clear the dirty flag (call after remeshing or persisting the chunk).
	 */
	void markClean() noexcept { m_dirty = false; }

	/**
	 * @brief
	 *  Force the dirty flag on and invalidate the revision (e.g. after a neighbour edit invalidates the mesh).
	 */
	void markDirty() noexcept {
		m_dirty = true;
		m_revision = 0;
	}

	/**
	 * @brief
	 *  Get every block id, laid out per `localIndex`.
	 * @return A copy of the block grid.
	 */
	[[nodiscard]] auto getBlocks() const -> std::vector<BlockId>;

	/**
	 * @brief
	 *  Get every packed metadata word, laid out per `localIndex`.
	 * @return A copy of the metadata grid.
	 */
	[[nodiscard]] auto getMetadata() const -> std::vector<PackedMeta>;

	/**
	 * @brief
	 *  Whether every cell holds the same block and metadata (an empty, a full or an underground chunk).
	 * @return True for a uniform chunk, which stores no grid.
	 */
	[[nodiscard]] auto isUniform() const noexcept -> bool { return m_narrow.empty() && m_wide.empty(); }

	/**
	 * @brief
	 *  Get the bytes the cells take in memory: none for a uniform chunk, a byte or two per cell and a palette otherwise.
	 * @return The size of the storage in bytes.
	 */
	[[nodiscard]] auto getStorageSize() const noexcept -> size_t;

	/**
	 * @brief
	 *  Run-length encode the block data to a compact string.
	 * @return The encoded block data (space-separated `<count>x<id>` runs).
	 */
	[[nodiscard]] auto encode() const -> std::string;

	/**
	 * @brief
	 *  Replace the block data from a run-length encoded string.
	 *
	 * On malformed input the chunk is left filled with air up to the point of
	 * failure. Always clears the dirty flag on return.
	 * @param[in] iEncoded The encoded block data produced by `encode`.
	 * @return True if the decoded run count matched the chunk volume exactly.
	 */
	auto decode(std::string_view iEncoded) -> bool;

private:
	/// Chunk coordinate (for debug / editor display only; not authoritative for ownership).
	math::vec3i m_coord{0, 0, 0};
	/**
	 * @brief
	 *  A block and its metadata, one palette entry.
	 */
	struct Cell {
		/// The block id.
		BlockId block = g_AirBlock;
		/// The packed metadata.
		PackedMeta meta = g_DefaultMeta;

		/**
		 * @brief
		 *  Compare two cells.
		 * @param[in] iOther The other cell.
		 * @return True when both fields match.
		 */
		auto operator==(const Cell& iOther) const -> bool = default;
	};

	/**
	 * @brief
	 *  Get the cell at a linear index.
	 * @param[in] iIndex The index, per `localIndex`.
	 * @return The cell.
	 */
	[[nodiscard]] auto cellAt(uint32_t iIndex) const -> Cell;

	/**
	 * @brief
	 *  Write a cell, leaving the uniform form or growing the palette as needed.
	 * @param[in] iIndex The index, per `localIndex`.
	 * @param[in] iCell The cell.
	 */
	void setCell(uint32_t iIndex, const Cell& iCell);

	/**
	 * @brief
	 *  Rebuild the storage from full grids: uniform when every cell matches, else the smallest palette.
	 * @param[in] iBlocks The block ids.
	 * @param[in] iMeta The metadata words.
	 */
	void assign(const std::vector<BlockId>& iBlocks, const std::vector<PackedMeta>& iMeta);

	/**
	 * @brief
	 *  Drop the palette entries no cell uses, and come back to the uniform form when one is left.
	 */
	void compact();

	/// The distinct cells, indexed by the grid; the one cell of a uniform chunk.
	std::vector<Cell> m_palette{Cell{}};
	/// Palette index of each cell while the palette holds at most 256 entries, else empty.
	std::vector<uint8_t> m_narrow;
	/// Palette index of each cell once the palette outgrows 256 entries, else empty.
	std::vector<uint16_t> m_wide;
	/// Palette entry of the last `setCell`, tried before the palette search.
	uint16_t m_lastEntry = 0;
	/// True when the chunk changed since the last `markClean`.
	bool m_dirty = false;
	/// Number of non-air blocks (keeps `isEmpty` constant time).
	uint32_t m_solidCount = 0;
	/// Content revision, 0 while not stamped since the last change (see `getRevision`).
	mutable uint64_t m_revision = 0;
};

}// namespace owl::data::voxel
