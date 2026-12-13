/**
 * @file Zip.cpp
 * @author Silmaen
 * @date 11/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "Zip.h"

#include <core/Log.h>

#include <zlib.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <ios>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

namespace owl::nest::packaging {

auto isCompressedFormat(const std::filesystem::path& iName) -> bool {
	static constexpr std::array<std::string_view, 14> compressed{".owlpack", ".owlmod", ".png", ".jpg",  ".jpeg",
																 ".webp",    ".ogg",    ".mp3", ".opus", ".flac",
																 ".zip",     ".gz",     ".zst", ".xz"};
	auto extension = iName.extension().string();
	std::ranges::transform(extension, extension.begin(),
						   [](const char iChar) -> char { return static_cast<char>(std::tolower(iChar)); });
	return std::ranges::find(compressed, extension) != compressed.end();
}

namespace {

// Size of the chunks a file entry is read, deflated and written by.
constexpr size_t g_chunkSize = size_t{1} << 20u;
// Size of a local header before its name.
constexpr size_t g_localHeaderSize = 30;
// Above this size, a deflated entry may outgrow 32 bits: its local header carries zip64 sizes.
constexpr uint64_t g_zip64Content = 0xf0000000ULL;
constexpr uint32_t g_max32 = 0xffffffffU;

// The zip64 extra field: sizes, and the offset of the local header in the central directory.
void putZip64Extra(Bytes& ioOut, const uint64_t iSize, const uint64_t iPacked, const std::optional<uint64_t> iOffset) {
	putU16(ioOut, 0x0001);
	putU16(ioOut, iOffset ? 24 : 16);
	putU64(ioOut, iSize);
	putU64(ioOut, iPacked);
	if (iOffset)
		putU64(ioOut, *iOffset);
}

// Version, flags, method, time, date (1980-01-01), CRC, sizes and name length of a local or central header.
void putHeaderFields(Bytes& ioOut, const bool iZip64, const bool iCompress, const uint32_t iCrc, const uint64_t iPacked,
					 const uint64_t iSize, const size_t iNameLength) {
	putU16(ioOut, iZip64 ? 45 : 20);
	putU16(ioOut, 0x0800);
	putU16(ioOut, iCompress ? 8 : 0);
	putU16(ioOut, 0);
	putU16(ioOut, 0x21);
	putU32(ioOut, iCrc);
	putU32(ioOut, iZip64 ? g_max32 : static_cast<uint32_t>(iPacked));
	putU32(ioOut, iZip64 ? g_max32 : static_cast<uint32_t>(iSize));
	putU16(ioOut, static_cast<uint32_t>(iNameLength));
}

auto contentSize(const ZipContent& iContent) -> std::optional<uint64_t> {
	if (const auto* bytes = std::get_if<Bytes>(&iContent))
		return bytes->size();
	std::error_code ec;
	const auto size = std::filesystem::file_size(std::get<std::filesystem::path>(iContent), ec);
	if (ec)
		return std::nullopt;
	return size;
}

// Reads a content chunk by chunk, from memory or from its file.
class ContentReader {
public:
	explicit ContentReader(const ZipContent& iContent) : mp_content{&iContent} {
		if (const auto* path = std::get_if<std::filesystem::path>(&iContent))
			m_file.open(*path, std::ios::binary);
	}

	[[nodiscard]] auto isGood() const -> bool {
		return std::holds_alternative<Bytes>(*mp_content) || static_cast<bool>(m_file);
	}

	// The next chunk, empty at the end.
	auto next() -> std::span<const uint8_t> {
		if (const auto* bytes = std::get_if<Bytes>(mp_content)) {
			const auto size = std::min(g_chunkSize, bytes->size() - m_offset);
			const std::span<const uint8_t> chunk{bytes->data() + m_offset, size};
			m_offset += size;
			return chunk;
		}
		m_buffer.resize(g_chunkSize);
		m_file.read(reinterpret_cast<char*>(m_buffer.data()), static_cast<std::streamsize>(m_buffer.size()));
		return {m_buffer.data(), static_cast<size_t>(m_file.gcount())};
	}

	[[nodiscard]] auto hasFailed() const -> bool { return m_file.bad(); }

private:
	const ZipContent* mp_content;
	std::ifstream m_file;
	Bytes m_buffer;
	size_t m_offset = 0;
};

}// namespace

ZipWriter::ZipWriter(const std::filesystem::path& iOutput, const bool iZip64, const int iLevel)
	: m_file{iOutput}, m_zip64{iZip64}, m_level{iLevel} {
	if (!m_file.isGood())
		m_error = ZipError::Write;
}

ZipWriter::~ZipWriter() = default;

auto ZipWriter::fail(const ZipError iError, const std::string& iMessage) -> unexpected<ZipError> {
	OWL_CORE_WARN("Zip: {}.", iMessage)
	if (!m_error)
		m_error = iError;
	return unexpected{*m_error};
}

auto ZipWriter::add(const ZipEntry& iEntry, const size_t iAlignment) -> expected<void, ZipError> {
	if (m_error)
		return unexpected{*m_error};
	const auto size = contentSize(iEntry.content);
	if (!size)
		return fail(ZipError::Read, std::format("Cannot read '{}'", iEntry.name));
	const bool large = *size >= g_zip64Content;
	if (!m_zip64 && (large || m_file.getSize() >= g_zipLimit || m_entries.size() >= g_zipEntryLimit))
		return fail(ZipError::TooLarge, std::format("'{}' does not fit an archive without zip64", iEntry.name));
	Directory entry{.name = iEntry.name, .compressed = iEntry.compress, .offset = m_file.getSize()};
	Bytes extra;
	if (large)
		putZip64Extra(extra, *size, *size, std::nullopt);
	if (!iEntry.compress) {
		const uint64_t dataStart = entry.offset + g_localHeaderSize + iEntry.name.size() + extra.size() + 6;
		const size_t padding = (iAlignment - dataStart % iAlignment) % iAlignment;
		putU16(extra, 0xd935);
		putU16(extra, static_cast<uint32_t>(2 + padding));
		putU16(extra, static_cast<uint32_t>(iAlignment));
		extra.insert(extra.end(), padding, 0);
	}
	Bytes header;
	putU32(header, 0x04034b50);
	putHeaderFields(header, large, iEntry.compress, 0, 0, 0, iEntry.name.size());
	putU16(header, static_cast<uint32_t>(extra.size()));
	header.insert(header.end(), iEntry.name.begin(), iEntry.name.end());
	header.insert(header.end(), extra.begin(), extra.end());
	if (!m_file.write(header))
		return fail(ZipError::Write, "Cannot write the archive");
	if (const auto written = writeContent(iEntry.content, iEntry.compress, entry); !written)
		return written;
	if (entry.size != *size)
		return fail(ZipError::Read, std::format("'{}' changed while it was archived", iEntry.name));
	Bytes patch;
	putU32(patch, entry.crc);
	if (large) {
		if (!m_file.writeAt(entry.offset + 14, patch))
			return fail(ZipError::Write, "Cannot write the archive");
		patch.clear();
		putU64(patch, entry.size);
		putU64(patch, entry.packedSize);
		if (!m_file.writeAt(entry.offset + g_localHeaderSize + iEntry.name.size() + 4, patch))
			return fail(ZipError::Write, "Cannot write the archive");
	} else {
		putU32(patch, static_cast<uint32_t>(entry.packedSize));
		putU32(patch, static_cast<uint32_t>(entry.size));
		if (!m_file.writeAt(entry.offset + 14, patch))
			return fail(ZipError::Write, "Cannot write the archive");
	}
	m_entries.push_back(std::move(entry));
	return {};
}

auto ZipWriter::writeContent(const ZipContent& iContent, const bool iCompress, Directory& ioEntry)
		-> expected<void, ZipError> {
	ContentReader reader{iContent};
	if (!reader.isGood())
		return fail(ZipError::Read, std::format("Cannot read '{}'", ioEntry.name));
	z_stream stream{};
	if (iCompress && deflateInit2(&stream, m_level, Z_DEFLATED, -15, 9, Z_DEFAULT_STRATEGY) != Z_OK)
		return fail(ZipError::Write, "zlib cannot deflate");
	Bytes out(g_chunkSize);
	uLong crc = crc32(0, nullptr, 0);
	bool ok = true;
	while (ok) {
		const auto chunk = reader.next();
		crc = crc32(crc, chunk.data(), static_cast<uInt>(chunk.size()));
		ioEntry.size += chunk.size();
		if (!iCompress) {
			if (chunk.empty())
				break;
			ok = m_file.write(chunk);
			ioEntry.packedSize += chunk.size();
			continue;
		}
		const int flush = chunk.empty() ? Z_FINISH : Z_NO_FLUSH;
		stream.next_in = const_cast<Bytef*>(chunk.data());// zlib's input is not const.
		stream.avail_in = static_cast<uInt>(chunk.size());
		int status = Z_OK;
		do {
			stream.next_out = out.data();
			stream.avail_out = static_cast<uInt>(out.size());
			status = deflate(&stream, flush);
			const size_t produced = out.size() - stream.avail_out;
			ok = ok && m_file.write({out.data(), produced});
			ioEntry.packedSize += produced;
		} while (ok && stream.avail_out == 0);
		if (status == Z_STREAM_END || status == Z_STREAM_ERROR)
			break;
	}
	if (iCompress)
		deflateEnd(&stream);
	if (reader.hasFailed())
		return fail(ZipError::Read, std::format("Cannot read '{}'", ioEntry.name));
	if (!ok)
		return fail(ZipError::Write, "Cannot write the archive");
	ioEntry.crc = static_cast<uint32_t>(crc);
	return {};
}

auto ZipWriter::finish(const ZipBlockMaker& iBlock) -> expected<void, ZipError> {
	if (m_error)
		return unexpected{*m_error};
	const uint64_t directoryStart = m_file.getSize();
	Bytes directory;
	bool needsZip64 = m_entries.size() >= g_zipEntryLimit || directoryStart >= g_zipLimit;
	for (const auto& entry: m_entries) {
		const bool large = entry.size >= g_zipLimit || entry.packedSize >= g_zipLimit || entry.offset >= g_zipLimit;
		needsZip64 = needsZip64 || large;
		Bytes extra;
		if (large) {
			putZip64Extra(extra, entry.size, entry.packedSize, entry.offset);
		}
		putU32(directory, 0x02014b50);
		putU16(directory, large ? 45 : 20);
		putHeaderFields(directory, large, entry.compressed, entry.crc, entry.packedSize, entry.size, entry.name.size());
		putU16(directory, static_cast<uint32_t>(extra.size()));
		putU16(directory, 0);
		putU16(directory, 0);
		putU16(directory, 0);
		putU32(directory, 0);
		putU32(directory, large ? g_max32 : static_cast<uint32_t>(entry.offset));
		directory.insert(directory.end(), entry.name.begin(), entry.name.end());
		directory.insert(directory.end(), extra.begin(), extra.end());
	}
	needsZip64 = needsZip64 || directory.size() >= g_zipLimit;
	if (needsZip64 && !m_zip64)
		return fail(ZipError::TooLarge, "The archive does not fit without zip64");
	const auto makeEnd = [&](const uint64_t iDirectoryStart) -> Bytes {
		Bytes end;
		const uint64_t count = m_entries.size();
		if (needsZip64) {
			const uint64_t zip64End = iDirectoryStart + directory.size();
			putU32(end, 0x06064b50);
			putU64(end, 44);
			putU16(end, 45);
			putU16(end, 45);
			putU32(end, 0);
			putU32(end, 0);
			putU64(end, count);
			putU64(end, count);
			putU64(end, directory.size());
			putU64(end, iDirectoryStart);
			putU32(end, 0x07064b50);
			putU32(end, 0);
			putU64(end, zip64End);
			putU32(end, 1);
		}
		const auto count16 = static_cast<uint32_t>(std::min<uint64_t>(count, g_zipEntryLimit));
		putU32(end, 0x06054b50);
		putU16(end, 0);
		putU16(end, 0);
		putU16(end, count16);
		putU16(end, count16);
		putU32(end, static_cast<uint32_t>(std::min<uint64_t>(directory.size(), g_zipLimit)));
		putU32(end, static_cast<uint32_t>(std::min<uint64_t>(iDirectoryStart, g_zipLimit)));
		putU16(end, 0);
		return end;
	};
	if (iBlock) {
		if (!m_file.flush())
			return fail(ZipError::Write, "Cannot write the archive");
		const auto end = makeEnd(directoryStart);
		const auto block = iBlock({.file = m_file.getTemporaryPath(),
								   .entriesSize = directoryStart,
								   .directory = directory,
								   .endRecord = end});
		if (!block)
			return fail(ZipError::Block, "The block before the central directory cannot be made");
		if (!m_file.write(*block))
			return fail(ZipError::Write, "Cannot write the archive");
	}
	const auto end = makeEnd(m_file.getSize());
	if (!m_file.write(directory) || !m_file.write(end))
		return fail(ZipError::Write, "Cannot write the archive");
	if (!m_file.commit())
		return fail(ZipError::Write, "Cannot replace the archive");
	return {};
}

auto writeZip(const std::filesystem::path& iSourceDir, const std::filesystem::path& iOutputFile) -> bool {
	std::error_code ec;
	if (!std::filesystem::is_directory(iSourceDir, ec)) {
		OWL_CORE_WARN("Packaging: '{}' is not a folder to archive.", iSourceDir.string())
		return false;
	}
	std::vector<std::filesystem::path> files;
	for (const auto& entry: std::filesystem::recursive_directory_iterator(iSourceDir, ec))
		if (entry.is_regular_file(ec))
			files.push_back(entry.path());
	if (ec) {
		OWL_CORE_WARN("Packaging: Cannot list '{}': {}.", iSourceDir.string(), ec.message())
		return false;
	}
	std::ranges::sort(files);
	const auto base = iSourceDir.parent_path();
	ZipWriter zip{iOutputFile};
	for (const auto& file: files) {
		if (!zip.add({.name = std::filesystem::relative(file, base, ec).generic_string(),
					  .content = file,
					  .compress = !isCompressedFormat(file)})) {
			OWL_CORE_WARN("Packaging: Cannot add '{}' to the zip.", file.string())
			return false;
		}
	}
	return zip.finish().has_value();
}

}// namespace owl::nest::packaging
