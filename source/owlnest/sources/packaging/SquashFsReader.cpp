/**
 * @file SquashFsReader.cpp
 * @author Silmaen
 * @date 28/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "SquashFsReader.h"

#include "SquashFsFormat.h"

#include <zstd.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace owl::nest::packaging {

namespace {

using namespace squashfs;

constexpr int g_maxDepth = 64;
// Most entries an image may hold.
constexpr size_t g_maxEntries = 1U << 20U;
// Largest symbolic link target and file name an image may hold.
constexpr size_t g_maxName = 4096;
// Longest directory listing read: every entry of the image in one folder, a header each, names of 256 bytes.
constexpr size_t g_maxListingBytes = g_maxEntries * (12 + 8 + 256);

// The fields of the superblock the reader uses.
struct Superblock {
	uint32_t inodeCount{0};
	uint32_t mkfsTime{0};
	uint32_t blockSize{0};
	uint64_t rootRef{0};
	uint64_t bytesUsed{0};
	uint64_t inodeTable{0};
	uint64_t dirTable{0};
};

// An inode of the three basic kinds.
struct Inode {
	InodeType type{InodeType::File};
	uint16_t mode{0};
	uint32_t dirBlock{0};
	uint32_t dirOffset{0};
	uint32_t dirSize{0};
	uint64_t blocksStart{0};
	uint64_t fileSize{0};
	std::vector<uint32_t> blocks{};// NOLINT(readability-redundant-member-init) lets designated initializers omit it
	std::string target{};// NOLINT(readability-redundant-member-init) lets designated initializers omit it
};

// The file holding the image, with bounds-checked reads and the last error.
class Image {
public:
	auto open(const std::filesystem::path& iFile, const uint64_t iOffset) -> bool {
		m_file.open(iFile, std::ios::binary);
		if (!m_file)
			return fail("cannot open the image");
		m_file.seekg(0, std::ios::end);
		const auto end = static_cast<uint64_t>(m_file.tellg());
		if (end < iOffset + g_superblockSize)
			return fail("the image is truncated");
		m_base = iOffset;
		m_limit = end - iOffset;
		std::vector<uint8_t> raw;
		if (!readAt(0, g_superblockSize, raw))
			return false;
		const auto* data = raw.data();
		if (readLe(data, 4) != g_magic)
			return fail("not a SquashFS image");
		if (readLe(data + 20, 2) != g_zstd)
			return fail("only zstd images are supported");
		if (readLe(data + 28, 2) != 4 || readLe(data + 30, 2) != 0)
			return fail("only SquashFS 4.0 is supported");
		m_superblock.inodeCount = static_cast<uint32_t>(readLe(data + 4, 4));
		m_superblock.mkfsTime = static_cast<uint32_t>(readLe(data + 8, 4));
		m_superblock.blockSize = static_cast<uint32_t>(readLe(data + 12, 4));
		m_superblock.rootRef = readLe(data + 32, 8);
		m_superblock.bytesUsed = readLe(data + 40, 8);
		m_superblock.inodeTable = readLe(data + 64, 8);
		m_superblock.dirTable = readLe(data + 72, 8);
		if (m_superblock.blockSize != (1U << readLe(data + 22, 2)) || m_superblock.blockSize > (1U << 20U))
			return fail("unsupported block size");
		if (m_superblock.bytesUsed > m_limit || m_superblock.inodeTable > m_superblock.bytesUsed ||
			m_superblock.dirTable > m_superblock.bytesUsed)
			return fail("the superblock points outside the image");
		return true;
	}

	auto readAt(const uint64_t iOffset, const size_t iSize, std::vector<uint8_t>& oData) -> bool {
		if (iOffset > m_limit || iSize > m_limit - iOffset)
			return fail("a read goes past the end of the image");
		oData.resize(iSize);
		m_file.clear();
		m_file.seekg(static_cast<std::streamoff>(m_base + iOffset));
		m_file.read(reinterpret_cast<char*>(oData.data()), static_cast<std::streamsize>(iSize));
		if (!m_file)
			return fail("a read failed");
		return true;
	}

	auto decompress(const std::vector<uint8_t>& iData, const size_t iCapacity, std::vector<uint8_t>& oData) -> bool {
		oData.resize(iCapacity);
		const auto size = ZSTD_decompress(oData.data(), iCapacity, iData.data(), iData.size());
		if (ZSTD_isError(size) != 0)
			return fail("a block does not decompress");
		oData.resize(size);
		return true;
	}

	auto fail(const std::string& iMessage) -> bool {
		if (m_error.empty())
			m_error = iMessage;
		return false;
	}

	[[nodiscard]] auto getSuperblock() const -> const Superblock& { return m_superblock; }

	[[nodiscard]] auto getError() const -> const std::string& { return m_error; }

private:
	// The open file.
	std::ifstream m_file;
	// Offset of the image in the file.
	uint64_t m_base{0};
	// Bytes of the file from the image start.
	uint64_t m_limit{0};
	// The superblock fields.
	Superblock m_superblock;
	// The first error met.
	std::string m_error;
};

// Reads a table of metadata blocks as one byte stream, a record may straddle two blocks.
class MetaCursor {
public:
	MetaCursor(Image& ioImage, const uint64_t iTableStart) : m_image{ioImage}, m_start{iTableStart} {}

	auto seek(const uint64_t iBlock, const size_t iOffset) -> bool {
		m_next = iBlock;
		m_data.clear();
		if (!load() || iOffset > m_data.size())
			return m_image.fail("a metadata offset is out of range");
		m_pos = iOffset;
		return true;
	}

	auto read(uint8_t* oData, const size_t iSize) -> bool {
		size_t done = 0;
		while (done < iSize) {
			if (m_pos == m_data.size() && !load())
				return false;
			const auto count = std::min(iSize - done, m_data.size() - m_pos);
			std::copy_n(m_data.begin() + static_cast<std::ptrdiff_t>(m_pos), count, oData + done);
			m_pos += count;
			done += count;
		}
		return true;
	}

private:
	auto load() -> bool {
		std::vector<uint8_t> header;
		if (!m_image.readAt(m_start + m_next, 2, header))
			return false;
		const auto field = static_cast<uint16_t>(readLe(header.data(), 2));
		const auto size = static_cast<size_t>(field & 0x7FFFU);
		std::vector<uint8_t> raw;
		if (size == 0 || size > g_metaSize || !m_image.readAt(m_start + m_next + 2, size, raw))
			return m_image.fail("a metadata block is malformed");
		if ((field & g_storedMeta) != 0)
			m_data = std::move(raw);
		else if (!m_image.decompress(raw, g_metaSize, m_data))
			return false;
		m_next += 2 + size;
		m_pos = 0;
		return !m_data.empty();
	}

	// The image read.
	Image& m_image;
	// Offset of the table in the image.
	uint64_t m_start;
	// Offset in the table of the next block to load.
	uint64_t m_next{0};
	// The block being read, decompressed.
	std::vector<uint8_t> m_data;
	// Read position in the block.
	size_t m_pos{0};
};

// A name an image entry may take: one path component.
auto isSafeName(const std::string& iName) -> bool {
	return !iName.empty() && iName != "." && iName != ".." && iName.find('/') == std::string::npos &&
		   iName.find('\0') == std::string::npos;
}

class Extractor {
public:
	explicit Extractor(Image& ioImage)
		: m_image{ioImage}, m_inodes{ioImage, ioImage.getSuperblock().inodeTable},
		  m_dirs{ioImage, ioImage.getSuperblock().dirTable} {}

	auto run(const std::filesystem::path& iDestination) -> bool {
		m_root = std::filesystem::absolute(iDestination).lexically_normal();
		Inode root;
		if (!readInodeAt(m_image.getSuperblock().rootRef, root))
			return false;
		if (root.type != InodeType::Directory)
			return m_image.fail("the root is not a directory");
		return extractDirectory(root, iDestination, 0);
	}

private:
	auto readInodeAt(const uint64_t iRef, Inode& oInode) -> bool {
		if (!m_inodes.seek(iRef >> 16U, static_cast<size_t>(iRef & 0xFFFFU)))
			return false;
		std::array<uint8_t, 16> header{};
		if (!m_inodes.read(header.data(), header.size()))
			return false;
		oInode = {};
		const auto kind = static_cast<InodeType>(readLe(header.data(), 2));
		oInode.mode = static_cast<uint16_t>(readLe(header.data() + 2, 2));
		switch (kind) {
			case InodeType::LongDirectory:
				{
					std::array<uint8_t, 24> body{};
					if (!m_inodes.read(body.data(), body.size()))
						return false;
					oInode.type = InodeType::Directory;
					oInode.dirSize = static_cast<uint32_t>(readLe(body.data() + 4, 4));
					oInode.dirBlock = static_cast<uint32_t>(readLe(body.data() + 8, 4));
					oInode.dirOffset = static_cast<uint32_t>(readLe(body.data() + 18, 2));
					if (oInode.dirSize > g_maxListingBytes)
						return m_image.fail("a directory listing is too long");
					return true;
				}
			case InodeType::LongFile:
				{
					std::array<uint8_t, 40> body{};
					if (!m_inodes.read(body.data(), body.size()))
						return false;
					if (readLe(body.data() + 28, 4) != g_noFragment)
						return m_image.fail("fragments are not supported");
					oInode.blocksStart = readLe(body.data(), 8);
					oInode.fileSize = readLe(body.data() + 8, 8);
					return readBlockList(oInode);
				}
			case InodeType::Directory:
			case InodeType::File:
				return m_image.fail("a basic file or directory inode, which Owl does not write");
			case InodeType::Symlink:
				{
					std::array<uint8_t, 8> body{};
					if (!m_inodes.read(body.data(), body.size()))
						return false;
					oInode.type = InodeType::Symlink;
					const auto size = static_cast<size_t>(readLe(body.data() + 4, 4));
					if (size > g_maxName)
						return m_image.fail("a symbolic link target is too long");
					oInode.target.resize(size);
					return size == 0 || m_inodes.read(reinterpret_cast<uint8_t*>(oInode.target.data()), size);
				}
		}
		return m_image.fail("an inode of an unsupported kind");
	}

	// The block sizes following a file inode; the file holds a block per started block size.
	auto readBlockList(Inode& ioInode) -> bool {
		ioInode.type = InodeType::File;
		const auto blockSize = m_image.getSuperblock().blockSize;
		const uint64_t count = (ioInode.fileSize + blockSize - 1) / blockSize;
		if (count > m_image.getSuperblock().bytesUsed)
			return m_image.fail("a file is larger than the image");
		std::vector<uint8_t> raw(static_cast<size_t>(count) * 4);
		if (!m_inodes.read(raw.data(), raw.size()))
			return false;
		ioInode.blocks.reserve(static_cast<size_t>(count));
		for (size_t i = 0; i < count; ++i)
			ioInode.blocks.push_back(static_cast<uint32_t>(readLe(raw.data() + i * 4, 4)));
		return true;
	}

	auto extractFile(const Inode& iInode, const std::filesystem::path& iPath) -> bool {
		std::ofstream out(iPath, std::ios::binary);
		if (!out)
			return m_image.fail("cannot write '" + iPath.string() + "'");
		const auto blockSize = m_image.getSuperblock().blockSize;
		uint64_t position = iInode.blocksStart;
		uint64_t remaining = iInode.fileSize;
		std::vector<uint8_t> raw;
		std::vector<uint8_t> block;
		for (const auto entry: iInode.blocks) {
			const uint64_t expected = std::min<uint64_t>(blockSize, remaining);
			const size_t size = entry & (g_storedBlock - 1U);
			if (size == 0) {
				block.assign(static_cast<size_t>(expected), 0);
			} else {
				if (!m_image.readAt(position, size, raw))
					return false;
				if ((entry & g_storedBlock) != 0)
					block = raw;
				else if (!m_image.decompress(raw, blockSize, block))
					return false;
				position += size;
			}
			if (block.size() != expected)
				return m_image.fail("a data block has the wrong size");
			out.write(reinterpret_cast<const char*>(block.data()), static_cast<std::streamsize>(block.size()));
			remaining -= expected;
		}
		out.close();
		if (!out || remaining != 0)
			return m_image.fail("cannot write '" + iPath.string() + "'");
		std::error_code ec;
		std::filesystem::permissions(iPath, static_cast<std::filesystem::perms>(iInode.mode & 0777U),
									 std::filesystem::perm_options::replace, ec);
		return true;
	}

	// NOLINTNEXTLINE(misc-no-recursion) the depth is bounded by g_maxDepth
	auto extractDirectory(const Inode& iDirectory, const std::filesystem::path& iPath, const int iDepth) -> bool {
		std::error_code ec;
		std::filesystem::create_directories(iPath, ec);
		if (ec || iDepth > g_maxDepth || iDirectory.dirSize < 3)
			return m_image.fail("cannot create '" + iPath.string() + "'");
		if (iDirectory.dirSize > 3 && !m_listed.emplace(iDirectory.dirBlock, iDirectory.dirOffset).second)
			return m_image.fail("a directory is listed twice");
		std::vector<uint8_t> listing(iDirectory.dirSize - 3U);
		if (!m_dirs.seek(iDirectory.dirBlock, iDirectory.dirOffset) || !m_dirs.read(listing.data(), listing.size()))
			return false;
		size_t position = 0;
		while (position + 12 <= listing.size()) {
			const auto count = readLe(listing.data() + position, 4) + 1;
			const auto block = readLe(listing.data() + position + 4, 4);
			position += 12;
			for (uint64_t i = 0; i < count; ++i) {
				if (position + 8 > listing.size())
					return m_image.fail("a directory listing is truncated");
				const auto offset = readLe(listing.data() + position, 2);
				const size_t nameSize = readLe(listing.data() + position + 6, 2) + 1;
				if (position + 8 + nameSize > listing.size())
					return m_image.fail("a directory listing is truncated");
				const std::string name(reinterpret_cast<const char*>(listing.data() + position + 8), nameSize);
				position += 8 + nameSize;
				if (++m_entries > g_maxEntries)
					return m_image.fail("the image holds too many entries");
				if (!isSafeName(name))
					return m_image.fail("an entry has an unsafe name");
				Inode child;
				if (!readInodeAt((block << 16U) | offset, child) || !extractChild(child, iPath / name, iDepth))
					return false;
			}
		}
		std::filesystem::permissions(iPath, static_cast<std::filesystem::perms>(iDirectory.mode & 0777U),
									 std::filesystem::perm_options::replace, ec);
		return true;
	}

	// NOLINTNEXTLINE(misc-no-recursion) the depth is bounded by g_maxDepth
	auto extractChild(const Inode& iChild, const std::filesystem::path& iPath, const int iDepth) -> bool {
		switch (iChild.type) {
			case InodeType::Directory:
			case InodeType::LongDirectory:
				return extractDirectory(iChild, iPath, iDepth + 1);
			case InodeType::File:
			case InodeType::LongFile:
				return extractFile(iChild, iPath);
			case InodeType::Symlink:
				{
					if (!isInside(iPath.parent_path() / iChild.target))
						return m_image.fail("a symbolic link points outside the image");
					std::error_code ec;
					std::filesystem::remove(iPath, ec);
					std::filesystem::create_symlink(iChild.target, iPath, ec);
					return !ec || m_image.fail("cannot create the link '" + iPath.string() + "'");
				}
		}
		return false;
	}

	// A path that stays under the destination once its `..` are resolved.
	[[nodiscard]] auto isInside(const std::filesystem::path& iPath) const -> bool {
		const auto relative = std::filesystem::absolute(iPath).lexically_normal().lexically_relative(m_root);
		return !relative.empty() && *relative.begin() != "..";
	}

	// The image read.
	Image& m_image;
	// The destination folder, absolute.
	std::filesystem::path m_root;
	// The non-empty directory listings already extracted (block, offset): an image with a cycle is refused.
	std::set<std::pair<uint32_t, uint32_t>> m_listed;
	// Entries extracted so far.
	size_t m_entries{0};
	// The inode table.
	MetaCursor m_inodes;
	// The directory table.
	MetaCursor m_dirs;
};

}// namespace

auto getSquashFsId(const std::filesystem::path& iImage, const uint64_t iOffset, std::string& oError) -> std::string {
	Image image;
	if (!image.open(iImage, iOffset)) {
		oError = image.getError();
		return {};
	}
	const auto& superblock = image.getSuperblock();
	std::array<char, 40> text{};
	std::snprintf(text.data(), text.size(), "%08x%08x%08x", static_cast<unsigned>(superblock.mkfsTime),
				  static_cast<unsigned>(superblock.bytesUsed), static_cast<unsigned>(superblock.inodeCount));
	return text.data();
}

auto extractSquashFs(const std::filesystem::path& iImage, const uint64_t iOffset,
					 const std::filesystem::path& iDestination, std::string& oError) -> bool {
	Image image;
	if (!image.open(iImage, iOffset)) {
		oError = image.getError();
		return false;
	}
	Extractor extractor(image);
	if (!extractor.run(iDestination)) {
		oError = image.getError();
		return false;
	}
	return true;
}

}// namespace owl::nest::packaging
