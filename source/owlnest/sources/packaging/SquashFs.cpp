/**
 * @file SquashFs.cpp
 * @author Silmaen
 * @date 28/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "SquashFs.h"

#include "FileMode.h"
#include "SquashFsFormat.h"

#include <core/Core.h>
#include <core/Log.h>

#include <zstd.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace owl::nest::packaging {

namespace {

using namespace squashfs;

// zstd level of the blocks: about 50 MB/s, a game of a few hundred MB packs in seconds.
constexpr int g_compressionLevel = 10;
constexpr uint64_t g_fnvOffset = 0xcbf29ce484222325ULL;
constexpr uint64_t g_fnvPrime = 0x100000001b3ULL;
constexpr size_t g_maxNameSize = 255;
constexpr size_t g_maxEntriesPerHeader = 256;
constexpr size_t g_imageAlignment = 4096;

// The bytes compressed, or nothing when the block does not shrink.
auto compressBlock(const uint8_t* iData, const size_t iSize) -> std::optional<std::vector<uint8_t>> {
	std::vector<uint8_t> packed(ZSTD_compressBound(iSize));
	const auto size = ZSTD_compress(packed.data(), packed.size(), iData, iSize, g_compressionLevel);
	if (ZSTD_isError(size) != 0 || size >= iSize)
		return std::nullopt;
	packed.resize(size);
	return packed;
}

// Where a record starts in a metadata table: the compressed offset of its block and its offset in that block.
struct TableRef {
	uint64_t block{0};
	uint16_t offset{0};
};

// A metadata table: a byte stream cut in 8 KiB blocks, each compressed.
class MetaTable {
public:
	[[nodiscard]] auto position() const -> TableRef {
		return {.block = m_out.size(), .offset = static_cast<uint16_t>(m_buffer.size())};
	}

	void append(const std::vector<uint8_t>& iBytes) {
		size_t done = 0;
		while (done < iBytes.size()) {
			const auto count = std::min(g_metaSize - m_buffer.size(), iBytes.size() - done);
			const auto first = iBytes.begin() + static_cast<std::ptrdiff_t>(done);
			m_buffer.insert(m_buffer.end(), first, first + static_cast<std::ptrdiff_t>(count));
			done += count;
			if (m_buffer.size() == g_metaSize)
				flush();
		}
	}

	void finish() {
		if (!m_buffer.empty())
			flush();
	}

	[[nodiscard]] auto getBytes() const -> const std::vector<uint8_t>& { return m_out; }

private:
	void flush() {
		if (const auto packed = compressBlock(m_buffer.data(), m_buffer.size()); packed) {
			appendLe(m_out, packed->size(), 2);
			m_out.insert(m_out.end(), packed->begin(), packed->end());
		} else {
			appendLe(m_out, m_buffer.size() | g_storedMeta, 2);
			m_out.insert(m_out.end(), m_buffer.begin(), m_buffer.end());
		}
		m_buffer.clear();
	}

	// The finished blocks.
	std::vector<uint8_t> m_out;
	// The block being filled.
	std::vector<uint8_t> m_buffer;
};

enum struct Kind : uint8_t { Directory, File, Link };

// A node of the tree of the image.
struct Node {
	Kind kind{Kind::Directory};
	std::map<std::string, uniq<Node>>
			children{};// NOLINT(readability-redundant-member-init) lets designated initializers omit it
	std::filesystem::path source{};
	std::string text{};// NOLINT(readability-redundant-member-init) lets designated initializers omit it
	bool fromText{false};
	bool executable{false};
	uint32_t number{0};
	TableRef ref{};
};

auto splitPath(const std::string& iPath) -> std::vector<std::string> {
	std::vector<std::string> parts;
	size_t start = 0;
	while (start <= iPath.size()) {
		const auto end = std::min(iPath.find('/', start), iPath.size());
		if (end > start)
			parts.push_back(iPath.substr(start, end - start));
		start = end + 1;
	}
	return parts;
}

auto makeNode(const Kind iKind) -> uniq<Node> {
	auto node = mkUniq<Node>();
	node->kind = iKind;
	return node;
}

// The directory at a path, created with its parents; a file or link in the way is replaced.
auto directoryAt(Node& ioRoot, const std::vector<std::string>& iParts, const size_t iCount) -> Node& {
	Node* node = &ioRoot;
	for (size_t i = 0; i < iCount; ++i) {
		auto& slot = node->children[iParts[i]];
		if (!slot || slot->kind != Kind::Directory)
			slot = makeNode(Kind::Directory);
		node = slot.get();
	}
	return *node;
}

// A new node at a path, replacing what was there.
auto newNodeAt(Node& ioRoot, const std::string& iPath, const Kind iKind) -> Node* {
	const auto parts = splitPath(iPath);
	if (parts.empty())
		return nullptr;
	auto& parent = directoryAt(ioRoot, parts, parts.size() - 1);
	auto& slot = parent.children[parts.back()];
	slot = makeNode(iKind);
	return slot.get();
}

// NOLINTNEXTLINE(misc-no-recursion) fills a directory node with a folder of the disk, as deep as the folder
auto fillFromDisk(Node& ioDirectory, const std::filesystem::path& iFolder) -> bool {
	std::error_code listing;
	const std::filesystem::directory_iterator entries(iFolder, listing);
	if (listing) {
		OWL_CORE_WARN("SquashFs: Cannot read the folder '{}': {}.", iFolder.string(), listing.message())
		return false;
	}
	for (const auto& entry: entries) {
		const auto name = entry.path().filename().generic_string();
		if (name.size() > g_maxNameSize) {
			OWL_CORE_WARN("SquashFs: The name '{}' is too long.", name)
			return false;
		}
		std::error_code ec;
		const auto status = std::filesystem::symlink_status(entry.path(), ec);
		auto child = makeNode(Kind::File);
		if (std::filesystem::is_symlink(status)) {
			child->kind = Kind::Link;
			child->text = std::filesystem::read_symlink(entry.path(), ec).generic_string();
			child->fromText = true;
		} else if (std::filesystem::is_directory(status)) {
			child->kind = Kind::Directory;
			if (!fillFromDisk(*child, entry.path()))
				return false;
		} else if (std::filesystem::is_regular_file(status)) {
			child->source = entry.path();
			child->executable = isExecutableFile(entry.path());
		} else {
			OWL_CORE_WARN("SquashFs: Skipping '{}', neither a file, a folder nor a link.", name)
			continue;
		}
		ioDirectory.children[name] = std::move(child);
	}
	return true;
}

// NOLINTNEXTLINE(misc-no-recursion) numbers the nodes children first, so a directory follows what it lists
void numberNodes(Node& ioNode, uint32_t& ioCounter) {
	for (auto& [name, child]: ioNode.children) numberNodes(*child, ioCounter);
	ioNode.number = ++ioCounter;
}

auto typeOf(const Node& iNode) -> InodeType {
	switch (iNode.kind) {
		case Kind::Directory:
			return InodeType::Directory;
		case Kind::File:
			return InodeType::File;
		case Kind::Link:
			return InodeType::Symlink;
	}
	return InodeType::File;
}

auto modeOf(const Node& iNode) -> uint16_t {
	switch (iNode.kind) {
		case Kind::Directory:
			return 0755;
		case Kind::File:
			return iNode.executable ? 0755 : 0644;
		case Kind::Link:
			return 0777;
	}
	return 0644;
}

// Writes the image: data blocks first, then the inode, directory and id tables, the superblock last.
class Emitter {
public:
	explicit Emitter(std::ostream& ioOut) : m_out{ioOut} {}

	auto run(Node& ioRoot) -> bool {
		const auto base = m_out.tellp();
		if (base < 0)
			return false;
		uint32_t count = 0;
		numberNodes(ioRoot, count);
		const std::vector<uint8_t> placeholder(g_superblockSize, 0);
		write(placeholder, false);
		if (!emit(ioRoot, count + 1))
			return false;
		m_inodes.finish();
		m_dirs.finish();
		const uint64_t inodeStart = m_position;
		write(m_inodes.getBytes(), true);
		const uint64_t dirStart = m_position;
		write(m_dirs.getBytes(), true);
		const uint64_t fragmentStart = m_position;
		std::vector<uint8_t> ids;
		appendLe(ids, 4U | g_storedMeta, 2);
		appendLe(ids, 0, 4);
		const uint64_t idBlock = m_position;
		write(ids, true);
		std::vector<uint8_t> index;
		appendLe(index, idBlock, 8);
		const uint64_t idStart = m_position;
		write(index, true);
		const uint64_t used = m_position;
		write(std::vector<uint8_t>((g_imageAlignment - m_position % g_imageAlignment) % g_imageAlignment, 0), false);
		const auto end = m_out.tellp();

		std::vector<uint8_t> sb;
		appendLe(sb, g_magic, 4);
		appendLe(sb, count, 4);
		appendLe(sb, (m_hash ^ (m_hash >> 32U)) & 0xFFFFFFFFU, 4);
		appendLe(sb, g_blockSize, 4);
		appendLe(sb, 0, 4);
		appendLe(sb, g_zstd, 2);
		appendLe(sb, g_blockLog, 2);
		appendLe(sb, g_flagNoFragments | g_flagNoXattrs, 2);
		appendLe(sb, 1, 2);
		appendLe(sb, 4, 2);
		appendLe(sb, 0, 2);
		appendLe(sb, (ioRoot.ref.block << 16U) | ioRoot.ref.offset, 8);
		appendLe(sb, used, 8);
		appendLe(sb, idStart, 8);
		appendLe(sb, g_absent, 8);
		appendLe(sb, inodeStart, 8);
		appendLe(sb, dirStart, 8);
		appendLe(sb, fragmentStart, 8);
		appendLe(sb, g_absent, 8);
		m_out.seekp(base);
		m_out.write(reinterpret_cast<const char*>(sb.data()), static_cast<std::streamsize>(sb.size()));
		m_out.seekp(end);
		return m_out.good();
	}

private:
	void write(const std::vector<uint8_t>& iBytes, const bool iHashed) {
		m_out.write(reinterpret_cast<const char*>(iBytes.data()), static_cast<std::streamsize>(iBytes.size()));
		m_position += iBytes.size();
		if (iHashed)
			hash(iBytes.data(), iBytes.size());
	}

	void hash(const uint8_t* iData, const size_t iSize) {
		for (size_t i = 0; i < iSize; ++i) m_hash = (m_hash ^ iData[i]) * g_fnvPrime;
	}

	// Compresses and writes the blocks of a file, then returns the block sizes; false when the file cannot be read.
	auto writeData(const Node& iNode, std::vector<uint32_t>& oBlocks, uint64_t& oSize) -> bool {
		std::ifstream in;
		if (!iNode.fromText) {
			in.open(iNode.source, std::ios::binary);
			if (!in) {
				OWL_CORE_WARN("SquashFs: Cannot read '{}'.", iNode.source.string())
				return false;
			}
		}
		std::vector<uint8_t> block(g_blockSize);
		size_t textOffset = 0;
		oSize = 0;
		while (true) {
			size_t got = 0;
			if (iNode.fromText) {
				got = std::min<size_t>(g_blockSize, iNode.text.size() - textOffset);
				std::copy_n(iNode.text.begin() + static_cast<std::ptrdiff_t>(textOffset), got, block.begin());
				textOffset += got;
			} else {
				in.read(reinterpret_cast<char*>(block.data()), static_cast<std::streamsize>(block.size()));
				got = static_cast<size_t>(in.gcount());
			}
			if (got == 0)
				break;
			oSize += got;
			if (const auto packed = compressBlock(block.data(), got); packed) {
				oBlocks.push_back(static_cast<uint32_t>(packed->size()));
				write(*packed, true);
			} else {
				oBlocks.push_back(static_cast<uint32_t>(got) | g_storedBlock);
				write(std::vector<uint8_t>(block.begin(), block.begin() + static_cast<std::ptrdiff_t>(got)), true);
			}
		}
		return true;
	}

	static auto header(const Node& iNode, const InodeType iType) -> std::vector<uint8_t> {
		std::vector<uint8_t> bytes;
		appendLe(bytes, static_cast<uint16_t>(iType), 2);
		appendLe(bytes, modeOf(iNode), 2);
		appendLe(bytes, 0, 2);
		appendLe(bytes, 0, 2);
		appendLe(bytes, 0, 4);
		appendLe(bytes, iNode.number, 4);
		return bytes;
	}

	// NOLINTNEXTLINE(misc-no-recursion) the depth is the depth of the tree
	auto emit(Node& ioNode, const uint32_t iParent) -> bool {
		for (auto& [name, child]: ioNode.children)
			if (!emit(*child, ioNode.number))
				return false;
		std::vector<uint8_t> bytes;
		switch (ioNode.kind) {
			case Kind::File:
				{
					const uint64_t start = m_position;
					std::vector<uint32_t> blocks;
					uint64_t size = 0;
					if (!writeData(ioNode, blocks, size))
						return false;
					bytes = header(ioNode, InodeType::LongFile);
					appendLe(bytes, start, 8);
					appendLe(bytes, size, 8);
					appendLe(bytes, 0, 8);
					appendLe(bytes, 1, 4);
					appendLe(bytes, g_noFragment, 4);
					appendLe(bytes, 0, 4);
					appendLe(bytes, g_noXattr, 4);
					for (const auto block: blocks) appendLe(bytes, block, 4);
					break;
				}
			case Kind::Link:
				bytes = header(ioNode, InodeType::Symlink);
				appendLe(bytes, 1, 4);
				appendLe(bytes, ioNode.text.size(), 4);
				bytes.insert(bytes.end(), ioNode.text.begin(), ioNode.text.end());
				break;
			case Kind::Directory:
				{
					std::vector<uint8_t> listing;
					if (!makeListing(ioNode, listing))
						return false;
					const auto where = m_dirs.position();
					m_dirs.append(listing);
					const auto subdirectories = std::ranges::count_if(ioNode.children, [](const auto& iChild) -> bool {
						return iChild.second->kind == Kind::Directory;
					});
					const uint64_t links = static_cast<uint64_t>(subdirectories) + 2;
					bytes = header(ioNode, InodeType::LongDirectory);
					appendLe(bytes, links, 4);
					appendLe(bytes, listing.size() + 3, 4);
					appendLe(bytes, where.block, 4);
					appendLe(bytes, iParent, 4);
					appendLe(bytes, 0, 2);
					appendLe(bytes, where.offset, 2);
					appendLe(bytes, g_noXattr, 4);
					break;
				}
		}
		ioNode.ref = m_inodes.position();
		m_inodes.append(bytes);
		return true;
	}

	// The directory listing: headers grouping the entries whose inodes share a metadata block.
	static auto makeListing(const Node& iDirectory, std::vector<uint8_t>& oListing) -> bool {
		struct Item {
			const std::string* name;
			const Node* node;
		};
		std::vector<Item> items;
		items.reserve(iDirectory.children.size());
		for (const auto& [name, child]: iDirectory.children) items.push_back({.name = &name, .node = child.get()});
		size_t first = 0;
		while (first < items.size()) {
			const auto base = items[first].node->number;
			const auto block = items[first].node->ref.block;
			size_t last = first;
			while (last < items.size() && last - first < g_maxEntriesPerHeader &&
				   items[last].node->ref.block == block) {
				const auto delta = static_cast<int64_t>(items[last].node->number) - static_cast<int64_t>(base);
				if (delta < INT16_MIN || delta > INT16_MAX)
					break;
				++last;
			}
			appendLe(oListing, last - first - 1, 4);
			appendLe(oListing, block, 4);
			appendLe(oListing, base, 4);
			for (size_t i = first; i < last; ++i) {
				const auto& node = *items[i].node;
				appendLe(oListing, node.ref.offset, 2);
				appendLe(oListing,
						 static_cast<uint16_t>(static_cast<int16_t>(static_cast<int64_t>(node.number) - base)), 2);
				appendLe(oListing, static_cast<uint16_t>(typeOf(node)), 2);
				appendLe(oListing, items[i].name->size() - 1, 2);
				oListing.insert(oListing.end(), items[i].name->begin(), items[i].name->end());
			}
			first = last;
		}
		if (oListing.size() > g_maxLongListing) {
			OWL_CORE_WARN("SquashFs: A folder holds too many entries for one directory inode.")
			return false;
		}
		return true;
	}

	// The stream receiving the image.
	std::ostream& m_out;
	// Bytes written since the start of the image.
	uint64_t m_position{0};
	// FNV-1a of the content, folded into the creation time of the image so it names the content.
	uint64_t m_hash{g_fnvOffset};
	// The inode table.
	MetaTable m_inodes;
	// The directory table.
	MetaTable m_dirs;
};

}// namespace

void SquashFsBuilder::addFolder(const std::string& iImagePath, const std::filesystem::path& iSource) {
	m_entries.push_back({.kind = EntryKind::Folder, .imagePath = iImagePath, .source = iSource});
}

void SquashFsBuilder::addFile(const std::string& iImagePath, const std::filesystem::path& iSource,
							  const bool iExecutable) {
	m_entries.push_back(
			{.kind = EntryKind::File, .imagePath = iImagePath, .source = iSource, .executable = iExecutable});
}

void SquashFsBuilder::addText(const std::string& iImagePath, std::string iContent, const bool iExecutable) {
	m_entries.push_back(
			{.kind = EntryKind::Text, .imagePath = iImagePath, .text = std::move(iContent), .executable = iExecutable});
}

void SquashFsBuilder::addLink(const std::string& iImagePath, std::string iTarget) {
	m_entries.push_back({.kind = EntryKind::Link, .imagePath = iImagePath, .text = std::move(iTarget)});
}

auto SquashFsBuilder::write(std::ostream& ioOut) const -> bool {
	Node root;
	for (const auto& entry: m_entries) {
		if (entry.kind == EntryKind::Folder) {
			const auto parts = splitPath(entry.imagePath);
			auto& directory = directoryAt(root, parts, parts.size());
			if (!fillFromDisk(directory, entry.source))
				return false;
			continue;
		}
		const auto kind = entry.kind == EntryKind::Link ? Kind::Link : Kind::File;
		auto* node = newNodeAt(root, entry.imagePath, kind);
		if (node == nullptr) {
			OWL_CORE_WARN("SquashFs: '{}' is not a path of the image.", entry.imagePath)
			return false;
		}
		node->source = entry.source;
		node->text = entry.text;
		node->fromText = entry.kind == EntryKind::Text || entry.kind == EntryKind::Link;
		node->executable = entry.executable;
	}
	Emitter emitter(ioOut);
	if (!emitter.run(root)) {
		OWL_CORE_WARN("SquashFs: The image could not be written.")
		return false;
	}
	return true;
}

}// namespace owl::nest::packaging
