/**
 * @file PackWriter.cpp
 * @author Silmaen
 * @date 09/03/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "data/assets/pack/PackWriter.h"
#include "core/Log.h"
#include "core/task/Scheduler.h"

#include <algorithm>
#include <fstream>
#include <optional>
#include <utility>

namespace owl::data::assets::pack {

namespace {

// Bytes compressed at once on the workers, bounding the memory the blocks take.
constexpr size_t g_batchBytes = size_t{64} * 1024 * 1024;
// Bytes of a pack under which its entries are compressed one by one.
constexpr size_t g_parallelBytes = size_t{1024} * 1024;

}// namespace

auto PackWriter::addFile(const std::filesystem::path& iSourceFile, const std::string& iPackPath, const AssetType iType)
		-> bool {
	std::ifstream file(iSourceFile, std::ios::binary | std::ios::ate);
	if (!file.is_open()) {
		OWL_CORE_WARN("Pack: Cannot open '{}'.", iSourceFile.string())
		return false;
	}
	const auto size = static_cast<size_t>(file.tellg());
	file.seekg(0);
	std::vector<uint8_t> data(size);
	file.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(size));
	if (!file.good() && !file.eof()) {
		OWL_CORE_WARN("Pack: Cannot read '{}'.", iSourceFile.string())
		return false;
	}
	m_entries.push_back({iPackPath, std::move(data), iType});
	return true;
}

void PackWriter::addData(const std::vector<uint8_t>& iData, const std::string& iPackPath, const AssetType iType) {
	m_entries.push_back({iPackPath, iData, iType});
}

namespace {

auto canPack(const std::string& iPackPath, const size_t iSize) -> bool {
	if (!isSafeEntryPath(iPackPath)) {
		OWL_CORE_ERROR("Pack: Entry path '{}' is absolute or escapes the pack root.", iPackPath)
		return false;
	}
	if (iSize > g_maxEntrySize) {
		OWL_CORE_ERROR("Pack: Entry '{}' is {} bytes (limit {}).", iPackPath, iSize, g_maxEntrySize)
		return false;
	}
	return true;
}

}// namespace

auto PackWriter::write(const std::filesystem::path& iOutputFile, const PackFlags iFlags,
					   const ProgressCallback& iProgress, const CancelCheck& iCancelCheck) const -> bool {
	if (!std::ranges::all_of(
				m_entries, [](const auto& iEntry) -> bool { return canPack(iEntry.packPath, iEntry.rawData.size()); }))
		return false;
	std::ofstream file(iOutputFile, std::ios::binary);
	if (!file.is_open()) {
		OWL_CORE_ERROR("Pack: Cannot open '{}' for writing.", iOutputFile.string())
		return false;
	}

	const bool compress = hasFlag(iFlags, PackFlags::Compressed);
	const bool obfuscate = hasFlag(iFlags, PackFlags::Obfuscated);

	// Write placeholder header (will be updated at the end).
	PackHeader header;
	header.flags = static_cast<uint16_t>(iFlags);
	header.entryCount = static_cast<uint32_t>(m_entries.size());
	file.write(reinterpret_cast<const char*>(&header), sizeof(PackHeader));

	// Write data blocks and build TOC entries.
	std::vector<TocEntry> tocEntries;
	tocEntries.reserve(m_entries.size());

	const auto totalEntries = static_cast<uint32_t>(m_entries.size());
	size_t rawBytes = 0;
	for (const auto& entry: m_entries) rawBytes += entry.rawData.size();
	std::optional<core::task::Scheduler> workers;
	if (compress && totalEntries > 1 && rawBytes >= g_parallelBytes)
		workers.emplace();
	// The blocks from `batchBegin` to `batchEnd`, compressed ahead of their writing.
	std::vector<std::vector<uint8_t>> blocks;
	size_t batchBegin = 0;
	size_t batchEnd = 0;
	const auto compressBatch = [&](const size_t iBegin) -> void {
		batchBegin = iBegin;
		size_t bytes = 0;
		for (batchEnd = iBegin; batchEnd < m_entries.size() && (batchEnd == iBegin || bytes < g_batchBytes); ++batchEnd)
			bytes += m_entries[batchEnd].rawData.size();
		blocks.assign(batchEnd - batchBegin, {});
		workers->parallelFor(blocks.size(), 1, [&](const size_t iFirst, const size_t iLast) -> void {
			for (size_t index = iFirst; index < iLast; ++index)
				blocks[index] = compressBuffer(m_entries[batchBegin + index].rawData);
		});
	};
	for (uint32_t idx = 0; idx < totalEntries; ++idx) {
		if (iCancelCheck && iCancelCheck())
			return false;
		if (iProgress)
			iProgress(idx, totalEntries);

		const auto& entry = m_entries[idx];

		TocEntry tocEntry;
		tocEntry.pathHash = hashPath(entry.packPath);
		tocEntry.path = entry.packPath;
		tocEntry.originalSize = entry.rawData.size();
		tocEntry.assetType = entry.assetType;
		tocEntry.dataOffset = static_cast<uint64_t>(file.tellp());

		if (workers && idx >= batchEnd)
			compressBatch(idx);
		std::vector<uint8_t> block;
		if (workers)
			block = std::move(blocks[idx - batchBegin]);
		else
			block = compress ? compressBuffer(entry.rawData) : entry.rawData;
		if (compress && block.empty() && !entry.rawData.empty()) {
			OWL_CORE_ERROR("Pack: Compression failed on entry '{}' ({} bytes).", entry.packPath, entry.rawData.size())
			return false;
		}

		if (obfuscate)
			obfuscateBuffer(block, idx);

		tocEntry.dataSize = block.size();
		tocEntry.checksum = hashEntryData(block);
		file.write(reinterpret_cast<const char*>(block.data()), static_cast<std::streamsize>(block.size()));

		tocEntries.push_back(std::move(tocEntry));
	}

	// Write TOC.
	header.tocOffset = static_cast<uint64_t>(file.tellp());
	auto tocData = serializeToc(tocEntries);
	header.tocOriginalSize = tocData.size();
	if (compress) {
		auto compressedToc = compressBuffer(tocData);
		if (compressedToc.empty() && !tocData.empty()) {
			OWL_CORE_ERROR("Pack: TOC compression failed ({} bytes).", tocData.size())
			return false;
		}
		tocData = std::move(compressedToc);
	}
	if (obfuscate)
		obfuscateBuffer(tocData, header.entryCount);

	header.tocSize = tocData.size();
	file.write(reinterpret_cast<const char*>(tocData.data()), static_cast<std::streamsize>(tocData.size()));

	// Rewrite header with final values.
	file.seekp(0);
	file.write(reinterpret_cast<const char*>(&header), sizeof(PackHeader));
	file.close();
	if (file.fail()) {
		OWL_CORE_ERROR("Pack: Cannot finish writing '{}'.", iOutputFile.string())
		return false;
	}
	return true;
}

}// namespace owl::data::assets::pack
