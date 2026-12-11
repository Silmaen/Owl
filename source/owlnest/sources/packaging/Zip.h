/**
 * @file Zip.h
 * @author Silmaen
 * @date 11/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <zlib.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace owl::nest::packaging {

/// Raw bytes of a file being written.
using Bytes = std::vector<uint8_t>;

/// Offsets and sizes of a zip without zip64 stay below 4 GiB.
constexpr size_t g_zipLimit = 0xffffffffULL;

/**
 * @brief
 *  Append a little-endian 16-bit value.
 * @param[in,out] ioOut The bytes appended to.
 * @param[in] iValue The value; its low 16 bits are written.
 */
inline void putU16(Bytes& ioOut, const uint32_t iValue) {
	ioOut.push_back(static_cast<uint8_t>(iValue));
	ioOut.push_back(static_cast<uint8_t>(iValue >> 8u));
}

/**
 * @brief
 *  Append a little-endian 32-bit value.
 * @param[in,out] ioOut The bytes appended to.
 * @param[in] iValue The value.
 */
inline void putU32(Bytes& ioOut, const uint32_t iValue) {
	for (uint32_t i = 0; i < 4; ++i) ioOut.push_back(static_cast<uint8_t>(iValue >> (8 * i)));
}

/**
 * @brief
 *  A zip written in memory: deflated entries, or stored ones aligned for `mmap` (the 0xd935 extra field of zipalign).
 *
 *  No zip64: the archive and each entry stay under 4 GiB, `fits` tells whether they still do.
 */
class ZipBuilder {
public:
	/**
	 * @brief
	 *  A builder deflating at the given zlib level.
	 * @param[in] iLevel The zlib compression level of the deflated entries.
	 */
	explicit ZipBuilder(const int iLevel = Z_BEST_COMPRESSION) : m_level{iLevel} {}

	/**
	 * @brief
	 *  Append an entry.
	 * @param[in] iName The path of the entry in the archive, with `/` separators.
	 * @param[in] iData The content.
	 * @param[in] iCompress Deflate the content, else store it aligned.
	 * @param[in] iAlignment The alignment of a stored content.
	 */
	void add(const std::string& iName, const std::span<const uint8_t> iData, const bool iCompress,
			 const size_t iAlignment = 4) {
		const auto crc = static_cast<uint32_t>(crc32(0, iData.data(), static_cast<uInt>(iData.size())));
		Bytes stored;
		std::span<const uint8_t> payload = iData;
		if (iCompress) {
			stored = deflateRaw(iData, m_level);
			payload = stored;
		}
		const auto offset = static_cast<uint32_t>(m_data.size());
		Bytes extra;
		if (!iCompress) {
			const size_t dataStart = m_data.size() + 30 + iName.size() + 6;
			const size_t padding = (iAlignment - dataStart % iAlignment) % iAlignment;
			putU16(extra, 0xd935);
			putU16(extra, static_cast<uint32_t>(2 + padding));
			putU16(extra, static_cast<uint32_t>(iAlignment));
			extra.insert(extra.end(), padding, 0);
		}
		putU32(m_data, 0x04034b50);
		putHeaderFields(m_data, iCompress, crc, payload.size(), iData.size(), iName.size());
		putU16(m_data, static_cast<uint32_t>(extra.size()));
		m_data.insert(m_data.end(), iName.begin(), iName.end());
		m_data.insert(m_data.end(), extra.begin(), extra.end());
		m_data.insert(m_data.end(), payload.begin(), payload.end());
		m_entries.push_back({.name = iName,
							 .compressed = iCompress,
							 .crc = crc,
							 .packedSize = payload.size(),
							 .size = iData.size(),
							 .offset = offset});
	}

	/**
	 * @brief
	 *  Whether the entries written so far still fit the 32-bit offsets and sizes of a zip without zip64.
	 * @return True when the central directory can still be written.
	 */
	[[nodiscard]] auto fits() const -> bool { return m_data.size() < g_zipLimit; }

	/**
	 * @brief
	 *  Write the central directory and hand the archive over.
	 * @return The bytes of the archive.
	 */
	[[nodiscard]] auto finish() -> Bytes {
		const auto directory = static_cast<uint32_t>(m_data.size());
		for (const auto& entry: m_entries) {
			putU32(m_data, 0x02014b50);
			putU16(m_data, 20);
			putHeaderFields(m_data, entry.compressed, entry.crc, entry.packedSize, entry.size, entry.name.size());
			putU16(m_data, 0);
			putU16(m_data, 0);
			putU16(m_data, 0);
			putU16(m_data, 0);
			putU32(m_data, 0);
			putU32(m_data, entry.offset);
			m_data.insert(m_data.end(), entry.name.begin(), entry.name.end());
		}
		const auto directorySize = static_cast<uint32_t>(m_data.size() - directory);
		putU32(m_data, 0x06054b50);
		putU16(m_data, 0);
		putU16(m_data, 0);
		putU16(m_data, static_cast<uint32_t>(m_entries.size()));
		putU16(m_data, static_cast<uint32_t>(m_entries.size()));
		putU32(m_data, directorySize);
		putU32(m_data, directory);
		putU16(m_data, 0);
		return std::move(m_data);
	}

private:
	struct Entry {
		std::string name;
		bool compressed = false;
		uint32_t crc = 0;
		size_t packedSize = 0;
		size_t size = 0;
		uint32_t offset = 0;
	};

	// Version, flags, method, time, date (1980-01-01), CRC, sizes and name length of a local or central header.
	static void putHeaderFields(Bytes& ioOut, const bool iCompress, const uint32_t iCrc, const size_t iPacked,
								const size_t iSize, const size_t iNameLength) {
		putU16(ioOut, 20);
		putU16(ioOut, 0x0800);
		putU16(ioOut, iCompress ? 8 : 0);
		putU16(ioOut, 0);
		putU16(ioOut, 0x21);
		putU32(ioOut, iCrc);
		putU32(ioOut, static_cast<uint32_t>(iPacked));
		putU32(ioOut, static_cast<uint32_t>(iSize));
		putU16(ioOut, static_cast<uint32_t>(iNameLength));
	}

	static auto deflateRaw(const std::span<const uint8_t> iData, const int iLevel) -> Bytes {
		z_stream stream{};
		deflateInit2(&stream, iLevel, Z_DEFLATED, -15, 9, Z_DEFAULT_STRATEGY);
		Bytes out(deflateBound(&stream, static_cast<uLong>(iData.size())));
		stream.next_in = const_cast<Bytef*>(iData.data());// zlib's input is not const.
		stream.avail_in = static_cast<uInt>(iData.size());
		stream.next_out = out.data();
		stream.avail_out = static_cast<uInt>(out.size());
		deflate(&stream, Z_FINISH);
		out.resize(stream.total_out);
		deflateEnd(&stream);
		return out;
	}

	/// The archive written so far.
	Bytes m_data;
	/// The entries of the central directory.
	std::vector<Entry> m_entries;
	/// The zlib level of the deflated entries.
	int m_level;
};

/**
 * @brief
 *  Write a folder as a zip, from any host, without an external archiver.
 *
 *  The folder and its subtree are stored under the folder's own name, so the archive extracts to a single directory;
 *  entries are sorted by path with a fixed date, the archive is deterministic. Used by the Windows game export to write
 *  the `<game>.zip` beside the exported folder.
 * @param[in] iSourceDir The folder archived; its name becomes the top-level directory of the archive.
 * @param[in] iOutputFile The `.zip` file to write.
 * @return True on success; false on a read or write error or past 4 GiB.
 */
[[nodiscard]] auto writeZip(const std::filesystem::path& iSourceDir, const std::filesystem::path& iOutputFile) -> bool;

}// namespace owl::nest::packaging
