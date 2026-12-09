/**
 * @file PackFormat.h
 * @author Silmaen
 * @date 09/03/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace owl::data::assets::pack {
/// Magic bytes identifying an Owl pack file.
constexpr std::array<char, 4> g_packMagic = {'O', 'W', 'L', 'P'};

/// Current pack format version (2: every entry carries the checksum of its stored bytes).
constexpr uint8_t g_packVersion = 2;

/// Upper bound on a decompressed table of contents (64 MiB); larger claims are rejected before any allocation.
constexpr uint64_t g_maxTocSize = 64ULL << 20U;

/// Upper bound on a single decompressed entry (1 GiB); larger claims are rejected before any allocation.
constexpr uint64_t g_maxEntrySize = 1ULL << 30U;

/// Pack entry mapping the GUID of each packed asset to its path (`AssetRegistry::serializeIndex`).
constexpr std::string_view g_assetIndexEntry{"asset_index.yml"};

/// Pack file flags.
enum struct PackFlags : uint8_t {
	None = 0,///< No flag.
	Compressed = 1 << 0,///< Blocks compressed with zstd.
	Obfuscated = 1 << 1,///< Table of contents obfuscated.
	Default = Compressed | Obfuscated,///< Compressed and obfuscated.
};

/**
 * @brief
 *  Combine two sets of pack flags.
 * @param[in] iLhs First flags.
 * @param[in] iRhs Second flags.
 * @return The flags set in either.
 */
constexpr auto operator|(const PackFlags iLhs, const PackFlags iRhs) -> PackFlags {
	return static_cast<PackFlags>(static_cast<uint16_t>(iLhs) | static_cast<uint16_t>(iRhs));
}

/**
 * @brief
 *  Intersect two sets of pack flags.
 * @param[in] iLhs First flags.
 * @param[in] iRhs Second flags.
 * @return The flags set in both.
 */
constexpr auto operator&(const PackFlags iLhs, const PackFlags iRhs) -> PackFlags {
	return static_cast<PackFlags>(static_cast<uint16_t>(iLhs) & static_cast<uint16_t>(iRhs));
}

/**
 * @brief
 *  Check if a flag is set.
 * @return True when flag is present.
 * @param[in] iFlags The flags to test.
 * @param[in] iFlag The flag looked for.
 */
constexpr auto hasFlag(const PackFlags iFlags, const PackFlags iFlag) -> bool { return (iFlags & iFlag) == iFlag; }

/// Type of asset stored in the pack.
enum struct AssetType : uint8_t {
	Scene = 0,///< A scene (`.owl`).
	Texture = 1,///< An image.
	Font = 2,///< A font.
	Sound = 3,///< A sound.
	Mesh = 4,///< A 3D model.
	Other = 5,///< Any other file.
	Script = 6,///< A Lua script.
};
/// Pack file header (40 bytes, fixed size).
struct PackHeader {
	/// Magic bytes `OWLP`.
	std::array<char, 4> magic = g_packMagic;
	/// Format version (`g_packVersion`).
	uint16_t version = g_packVersion;
	/// `PackFlags` of the pack.
	uint16_t flags = static_cast<uint16_t>(PackFlags::Default);
	/// Number of entries in the table of contents.
	uint32_t entryCount = 0;
	/// Reserved, zero.
	uint32_t reserved = 0;
	/// Offset of the table of contents in the file.
	uint64_t tocOffset = 0;
	/// Stored (compressed) size of the table of contents.
	uint64_t tocSize = 0;
	/// Size of the table of contents once decompressed.
	uint64_t tocOriginalSize = 0;
};

static_assert(sizeof(PackHeader) == 40, "PackHeader must be 40 bytes");

/// Table of contents entry.
struct TocEntry {
	/// Hash of the entry path.
	uint64_t pathHash = 0;
	/// Path of the asset inside the pack.
	std::string path;
	/// Offset of the entry data in the file.
	uint64_t dataOffset = 0;
	/// Stored (compressed) size of the entry.
	uint64_t dataSize = 0;
	/// Size of the entry once decompressed.
	uint64_t originalSize = 0;
	/// Kind of asset.
	AssetType assetType = AssetType::Other;
	/// XXH3-64 of the stored bytes of the entry, as they lie in the file (`hashEntryData`).
	uint64_t checksum = 0;
};

/**
 * @brief
 *  Check that a TOC entry path stays inside the pack root once extracted.
 *
 * Rejects empty paths, absolute paths (`/x`, `\\x`, `C:x`), any `..` component (with `/` or `\\` as
 * separator), and paths containing a NUL byte or a colon.
 * @param[in] iPath The entry path as stored in the TOC.
 * @return True if the path is relative and cannot escape its root.
 */
OWL_API auto isSafeEntryPath(std::string_view iPath) -> bool;

/**
 * @brief
 *  Compute FNV-1a 64-bit hash of a path string.
 * @param[in] iPath The path to hash.
 * @return The hash value.
 */
OWL_API auto hashPath(const std::string& iPath) -> uint64_t;

/**
 * @brief
 *  Checksum of the stored bytes of an entry (XXH3-64), checked by `PackReader::readEntry` before decoding them.
 * @param[in] iData The bytes as written in the pack (compressed and obfuscated when the pack is).
 * @return The checksum.
 */
OWL_API auto hashEntryData(std::span<const uint8_t> iData) -> uint64_t;

/**
 * @brief
 *  Obfuscate or deobfuscate a buffer in-place (XOR, symmetric).
 * @param[in,out] ioBuffer The buffer to transform.
 * @param[in] iEntryIndex Entry index used as part of the rolling key.
 */
OWL_API void obfuscateBuffer(std::vector<uint8_t>& ioBuffer, uint32_t iEntryIndex);

/**
 * @brief
 *  Compress a buffer using zstd.
 * @param[in] iData The raw data to compress.
 * @return The compressed data, or empty on failure.
 */
OWL_API auto compressBuffer(const std::vector<uint8_t>& iData) -> std::vector<uint8_t>;

/**
 * @brief
 *  Decompress a zstd-compressed buffer.
 * @param[in] iCompressed The compressed data.
 * @param[in] iOriginalSize The expected original size; must match the zstd frame size when the frame records it,
 * and may not exceed `g_maxEntrySize`.
 * @return The decompressed data, or empty on failure (never throws).
 */
OWL_API auto decompressBuffer(const std::vector<uint8_t>& iCompressed, uint64_t iOriginalSize) -> std::vector<uint8_t>;

/**
 * @brief
 *  Serialize TOC entries to binary.
 * @param[in] iEntries The entries to serialize.
 * @return The serialized binary data.
 */
OWL_API auto serializeToc(const std::vector<TocEntry>& iEntries) -> std::vector<uint8_t>;

/**
 * @brief
 *  Deserialize TOC entries from binary.
 * @param[in] iData The binary data.
 * @return The deserialized entries, or empty on failure.
 */
OWL_API auto deserializeToc(const std::vector<uint8_t>& iData) -> std::vector<TocEntry>;

}// namespace owl::data::assets::pack
