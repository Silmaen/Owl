/**
 * @file Chunk.cpp
 * @author Silmaen
 * @date 03/06/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "data/voxel/Chunk.h"

#include "data/voxel/BlockRunLength.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace owl::data::voxel {

namespace {
std::atomic<uint64_t> g_RevisionCounter{0};

constexpr size_t g_narrowPalette = 256;

auto inChunk(const int32_t iX, const int32_t iY, const int32_t iZ) -> bool {
	const auto size = static_cast<int32_t>(g_ChunkSize);
	return iX >= 0 && iY >= 0 && iZ >= 0 && iX < size && iY < size && iZ < size;
}

auto indexOf(const int32_t iX, const int32_t iY, const int32_t iZ) -> uint32_t {
	return localIndex(static_cast<uint32_t>(iX), static_cast<uint32_t>(iY), static_cast<uint32_t>(iZ));
}

}// namespace

auto worldToChunk(const math::vec3i& iWorld) -> math::vec3i {
	const auto size = static_cast<int32_t>(g_ChunkSize);
	return math::vec3i{floorDiv(iWorld.x(), size), floorDiv(iWorld.y(), size), floorDiv(iWorld.z(), size)};
}

auto worldToLocal(const math::vec3i& iWorld) -> math::vec3i {
	const auto size = static_cast<int32_t>(g_ChunkSize);
	const math::vec3i chunk = worldToChunk(iWorld);
	return math::vec3i{iWorld.x() - chunk.x() * size, iWorld.y() - chunk.y() * size, iWorld.z() - chunk.z() * size};
}

Chunk::Chunk() = default;

Chunk::Chunk(const math::vec3i& iCoord) : m_coord{iCoord} {}

Chunk::Chunk(const Chunk& iOther)
	: m_coord{iOther.m_coord}, m_palette{iOther.m_palette}, m_narrow{iOther.m_narrow}, m_wide{iOther.m_wide},
	  m_dirty{iOther.m_dirty}, m_solidCount{iOther.m_solidCount}, m_revision{iOther.getRevision()} {}

auto Chunk::operator=(const Chunk& iOther) -> Chunk& {
	if (this == &iOther)
		return *this;
	m_coord = iOther.m_coord;
	m_palette = iOther.m_palette;
	m_narrow = iOther.m_narrow;
	m_wide = iOther.m_wide;
	m_dirty = iOther.m_dirty;
	m_solidCount = iOther.m_solidCount;
	m_revision = iOther.getRevision();
	return *this;
}

auto Chunk::cellAt(const uint32_t iIndex) const -> Cell {
	if (!m_narrow.empty())
		return m_palette[m_narrow[iIndex]];
	if (!m_wide.empty())
		return m_palette[m_wide[iIndex]];
	return m_palette.front();
}

void Chunk::setCell(const uint32_t iIndex, const Cell& iCell) {
	// Writes come in runs of one cell: the entry of the last write is the likely one.
	size_t entry = m_lastEntry < m_palette.size() && m_palette[m_lastEntry] == iCell
						   ? m_lastEntry
						   : static_cast<size_t>(std::ranges::find(m_palette, iCell) - m_palette.begin());
	if (entry == m_palette.size()) {
		if (m_palette.size() >= (m_wide.empty() ? g_narrowPalette : size_t{g_ChunkVolume}))
			compact();
		if (isUniform())
			m_narrow.assign(g_ChunkVolume, 0);
		if (!m_narrow.empty() && m_palette.size() >= g_narrowPalette) {
			m_wide.assign(m_narrow.begin(), m_narrow.end());
			m_narrow = {};
		}
		entry = m_palette.size();
		m_palette.push_back(iCell);
	}
	m_lastEntry = static_cast<uint16_t>(entry);
	if (!m_narrow.empty())
		m_narrow[iIndex] = static_cast<uint8_t>(entry);
	else
		m_wide[iIndex] = static_cast<uint16_t>(entry);
}

void Chunk::compact() {
	std::vector<uint32_t> uses(m_palette.size(), 0);
	if (!m_narrow.empty())
		for (const auto index: m_narrow) ++uses[index];
	else
		for (const auto index: m_wide) ++uses[index];
	std::vector<uint16_t> remap(m_palette.size(), 0);
	std::vector<Cell> palette;
	for (size_t i = 0; i < m_palette.size(); ++i) {
		if (uses[i] == 0)
			continue;
		remap[i] = static_cast<uint16_t>(palette.size());
		palette.push_back(m_palette[i]);
	}
	m_palette = std::move(palette);
	if (m_palette.size() <= 1) {
		m_narrow = {};
		m_wide = {};
		return;
	}
	if (!m_narrow.empty()) {
		for (auto& index: m_narrow) index = static_cast<uint8_t>(remap[index]);
		return;
	}
	for (auto& index: m_wide) index = remap[index];
	if (m_palette.size() <= g_narrowPalette) {
		m_narrow.assign(m_wide.begin(), m_wide.end());
		m_wide = {};
	}
}

void Chunk::assign(const std::vector<BlockId>& iBlocks, const std::vector<PackedMeta>& iMeta) {
	m_palette = {Cell{}};
	m_narrow = {};
	m_wide = {};
	m_solidCount = 0;
	if (iBlocks.size() != g_ChunkVolume || iMeta.size() != g_ChunkVolume)
		return;
	m_palette.front() = Cell{.block = iBlocks.front(), .meta = iMeta.front()};
	for (uint32_t i = 0; i < g_ChunkVolume; ++i) {
		const Cell cell{.block = iBlocks[i], .meta = iMeta[i]};
		if (cell != cellAt(i))
			setCell(i, cell);
		if (cell.block != g_AirBlock)
			++m_solidCount;
	}
}

auto Chunk::getBlocks() const -> std::vector<BlockId> {
	std::vector<BlockId> blocks(g_ChunkVolume);
	for (uint32_t i = 0; i < g_ChunkVolume; ++i) blocks[i] = cellAt(i).block;
	return blocks;
}

auto Chunk::getMetadata() const -> std::vector<PackedMeta> {
	std::vector<PackedMeta> meta(g_ChunkVolume);
	for (uint32_t i = 0; i < g_ChunkVolume; ++i) meta[i] = cellAt(i).meta;
	return meta;
}

auto Chunk::getStorageSize() const noexcept -> size_t {
	return m_palette.size() * sizeof(Cell) + m_narrow.size() + m_wide.size() * sizeof(uint16_t);
}

auto Chunk::getBlock(const int32_t iX, const int32_t iY, const int32_t iZ) const -> BlockId {
	if (!inChunk(iX, iY, iZ))
		return g_AirBlock;
	return cellAt(indexOf(iX, iY, iZ)).block;
}

auto Chunk::getMeta(const int32_t iX, const int32_t iY, const int32_t iZ) const -> PackedMeta {
	if (!inChunk(iX, iY, iZ))
		return g_DefaultMeta;
	return cellAt(indexOf(iX, iY, iZ)).meta;
}

void Chunk::setBlock(const int32_t iX, const int32_t iY, const int32_t iZ, const BlockId iBlock,
					 const PackedMeta iMeta) {
	if (!inChunk(iX, iY, iZ))
		return;
	const uint32_t idx = indexOf(iX, iY, iZ);
	const Cell previous = cellAt(idx);
	const Cell cell{.block = iBlock, .meta = iMeta};
	if (previous == cell)
		return;
	if (previous.block == g_AirBlock && iBlock != g_AirBlock)
		++m_solidCount;
	else if (previous.block != g_AirBlock && iBlock == g_AirBlock)
		--m_solidCount;
	setCell(idx, cell);
	m_dirty = true;
	m_revision = 0;
}

void Chunk::setMeta(const int32_t iX, const int32_t iY, const int32_t iZ, const PackedMeta iMeta) {
	if (!inChunk(iX, iY, iZ))
		return;
	const uint32_t idx = indexOf(iX, iY, iZ);
	Cell cell = cellAt(idx);
	if (cell.meta == iMeta)
		return;
	cell.meta = iMeta;
	setCell(idx, cell);
	m_dirty = true;
	m_revision = 0;
}

void Chunk::fill(const BlockId iBlock) {
	m_palette = {Cell{.block = iBlock, .meta = g_DefaultMeta}};
	m_narrow = {};
	m_wide = {};
	m_solidCount = iBlock == g_AirBlock ? 0 : g_ChunkVolume;
	m_dirty = true;
	m_revision = 0;
}

auto Chunk::getRevision() const -> uint64_t {
	if (m_revision == 0)
		m_revision = g_RevisionCounter.fetch_add(1, std::memory_order_relaxed) + 1;
	return m_revision;
}

auto Chunk::encode() const -> std::string {
	std::string out;
	const auto appendRun = [this, &out](const size_t iRun, const size_t iEntry) -> void {
		const Cell& cell = m_palette[iEntry];
		if (!out.empty())
			out.push_back(' ');
		out += std::to_string(iRun);
		out.push_back('x');
		out += std::to_string(cell.block);
		if (cell.meta != g_DefaultMeta) {
			out.push_back(':');
			out += std::to_string(cell.meta);
		}
	};
	// The palette holds distinct cells: a run of one index is a run of one cell.
	const auto encodeIndices = [&appendRun](const auto& iIndices) -> void {
		size_t start = 0;
		for (size_t i = 1; i <= iIndices.size(); ++i) {
			if (i < iIndices.size() && iIndices[i] == iIndices[start])
				continue;
			appendRun(i - start, iIndices[start]);
			start = i;
		}
	};
	if (!m_narrow.empty())
		encodeIndices(m_narrow);
	else if (!m_wide.empty())
		encodeIndices(m_wide);
	else
		appendRun(g_ChunkVolume, 0);
	return out;
}

auto Chunk::decode(const std::string_view iEncoded) -> bool {
	std::vector<BlockId> blocks;
	std::vector<PackedMeta> meta;
	const bool ok = decodeBlockRuns(iEncoded, blocks, meta, g_ChunkVolume);
	assign(blocks, meta);
	m_dirty = false;
	m_revision = 0;
	return ok;
}

}// namespace owl::data::voxel
