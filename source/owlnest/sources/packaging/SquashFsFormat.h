/**
 * @file SquashFsFormat.h
 * @author Silmaen
 * @date 28/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "Bytes.h"

#include <cstddef>
#include <cstdint>
#include <vector>

/**
 * @brief
 *  On-disk constants of the SquashFS 4.0 subset Owl reads and writes: zstd compression, no fragments, no extended
 *  attributes, directories, regular files and symbolic links; files and directories as extended inodes (64-bit data
 *  offsets and sizes, 32-bit listings).
 *
 *  Standard C++ only, so the AppImage runtime builds it without the engine.
 */
namespace owl::nest::packaging::squashfs {

/// Magic number opening the superblock (`hsqs`).
constexpr uint32_t g_magic = 0x73717368;
/// Compression id of zstd.
constexpr uint16_t g_zstd = 6;
/// Size of a data block.
constexpr uint32_t g_blockSize = 131072;
/// Base-2 logarithm of the data block size.
constexpr uint16_t g_blockLog = 17;
/// Uncompressed size of a metadata block.
constexpr size_t g_metaSize = 8192;
/// Size of the superblock.
constexpr size_t g_superblockSize = 96;
/// Superblock flag: no fragment table.
constexpr uint16_t g_flagNoFragments = 0x0010;
/// Superblock flag: no extended attributes.
constexpr uint16_t g_flagNoXattrs = 0x0200;
/// Table start of an absent table.
constexpr uint64_t g_absent = 0xFFFFFFFFFFFFFFFFULL;
/// Fragment index of a file that has none.
constexpr uint32_t g_noFragment = 0xFFFFFFFFU;
/// Bit of a data block size telling the block is stored uncompressed.
constexpr uint32_t g_storedBlock = 1U << 24U;
/// Bit of a metadata block header telling the block is stored uncompressed.
constexpr uint16_t g_storedMeta = 0x8000;
/// Largest directory listing an extended directory inode can describe.
constexpr size_t g_maxLongListing = 0xFFFFFFFCULL;
/// Extended attribute index of an inode that has none.
constexpr uint32_t g_noXattr = 0xFFFFFFFFU;

/**
 * @brief
 *  Inode kinds: the basic variants and the extended file and directory.
 */
enum struct InodeType : uint8_t {
	/// A directory.
	Directory = 1,
	/// A regular file.
	File = 2,
	/// A symbolic link.
	Symlink = 3,
	/// An extended directory: a listing of 32-bit size, the kind Owl writes.
	LongDirectory = 8,
	/// An extended file: 64-bit data start and size, the kind Owl writes.
	LongFile = 9,
};

/**
 * @brief
 *  Append a little-endian integer.
 * @param[in,out] ioBuffer The bytes written so far.
 * @param[in] iValue The value.
 * @param[in] iBytes Its width in bytes.
 */
inline void appendLe(std::vector<uint8_t>& ioBuffer, const uint64_t iValue, const size_t iBytes) {
	for (size_t i = 0; i < iBytes; ++i) ioBuffer.push_back(static_cast<uint8_t>((iValue >> (8U * i)) & 0xFFU));
}

using packaging::readLe;

}// namespace owl::nest::packaging::squashfs
