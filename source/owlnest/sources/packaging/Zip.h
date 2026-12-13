/**
 * @file Zip.h
 * @author Silmaen
 * @date 11/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "Bytes.h"
#include "OutputFile.h"

#include <core/expected.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace owl::nest::packaging {

/// Largest offset or size a zip field holds without zip64.
constexpr uint64_t g_zipLimit = 0xffffffffULL;

/// Most entries a zip holds without zip64.
constexpr size_t g_zipEntryLimit = 0xffff;

/// Deflate level of the packages: much faster than 9 on a game, for an archive barely bigger.
constexpr int g_zipLevel = 6;

/**
 * @brief
 *  Whether a file is compressed already (a pack, an image, a sound, an archive): a package stores it as is.
 * @param[in] iName The file name, its extension tells.
 * @return True for a compressed format.
 */
[[nodiscard]] auto isCompressedFormat(const std::filesystem::path& iName) -> bool;

/**
 * @brief
 *  Why a zip could not be written.
 */
enum struct ZipError : uint8_t {
	/// The content of an entry could not be read, or changed while it was read.
	Read,
	/// The archive could not be written.
	Write,
	/// The archive needs zip64 and may not use it.
	TooLarge,
	/// The block before the central directory could not be made.
	Block,
};

/**
 * @brief
 *  The content of a zip entry: bytes in memory, or a file streamed from the disk.
 */
using ZipContent = std::variant<Bytes, std::filesystem::path>;

/**
 * @brief
 *  An entry to write: its path in the archive, its content, and whether it is deflated.
 */
struct ZipEntry {
	/// The path of the entry in the archive, with `/` separators.
	std::string name;
	/// The content.
	ZipContent content;
	/// Deflate the content, else store it aligned.
	bool compress = true;
};

/**
 * @brief
 *  The sections of a finished zip before its central directory is written, the input of an APK signature.
 */
struct ZipSections {
	/// The file holding the entries, flushed: its first `entriesSize` bytes.
	std::filesystem::path file;
	/// Size of the entries, the offset of the central directory.
	uint64_t entriesSize = 0;
	/// The central directory.
	std::span<const uint8_t> directory;
	/// The end of central directory record (with its zip64 records when there are).
	std::span<const uint8_t> endRecord;
};

/**
 * @brief
 *  The block a signer inserts between the entries and the central directory, empty on failure.
 */
using ZipBlockMaker = std::function<std::optional<Bytes>(const ZipSections&)>;

/**
 * @brief
 *  A zip streamed to a file: deflated entries, or stored ones aligned for `mmap` (the 0xd935 extra field of zipalign).
 *
 *  A file entry is read and deflated in chunks, its local header patched once its CRC and size are known, so the
 *  archive never lives in memory. Zip64 records are written when an offset, a size or the entry count requires them;
 *  without zip64 (an APK), such an archive fails with an error. The file replaces the target at `finish` only.
 */
class ZipWriter final {
public:
	ZipWriter(const ZipWriter&) = delete;

	ZipWriter(ZipWriter&&) = delete;

	auto operator=(const ZipWriter&) -> ZipWriter& = delete;

	auto operator=(ZipWriter&&) -> ZipWriter& = delete;

	/**
	 * @brief
	 *  Open a zip to write.
	 * @param[in] iOutput The archive to write.
	 * @param[in] iZip64 Whether the archive may use zip64.
	 * @param[in] iLevel The zlib compression level of the deflated entries.
	 */
	explicit ZipWriter(const std::filesystem::path& iOutput, bool iZip64 = true, int iLevel = g_zipLevel);

	~ZipWriter();

	/**
	 * @brief
	 *  Whether the temporary file is open and nothing failed so far.
	 * @return True while the archive can be written.
	 */
	[[nodiscard]] auto isGood() const -> bool { return !m_error; }

	/**
	 * @brief
	 *  Append an entry.
	 * @param[in] iEntry The entry.
	 * @param[in] iAlignment The alignment of a stored content.
	 * @return Nothing, the error otherwise (and every later call fails).
	 */
	auto add(const ZipEntry& iEntry, size_t iAlignment = 4) -> expected<void, ZipError>;

	/**
	 * @brief
	 *  Write the central directory and replace the target with the archive.
	 * @param[in] iBlock Makes a block inserted before the central directory (an APK signing block), when given.
	 * @return Nothing, the error otherwise.
	 */
	auto finish(const ZipBlockMaker& iBlock = {}) -> expected<void, ZipError>;

	/**
	 * @brief
	 *  Get the size of the archive written so far.
	 * @return The size in bytes.
	 */
	[[nodiscard]] auto getSize() const -> uint64_t { return m_file.getSize(); }

private:
	/// An entry of the central directory.
	struct Directory {
		/// Path in the archive.
		std::string name;
		/// Whether the content is deflated.
		bool compressed = false;
		/// CRC-32 of the content.
		uint32_t crc = 0;
		/// Size in the archive.
		uint64_t packedSize = 0;
		/// Size of the content.
		uint64_t size = 0;
		/// Offset of the local header.
		uint64_t offset = 0;
	};

	/**
	 * @brief
	 *  Write the content of an entry after its local header, deflated or not.
	 * @param[in] iContent The content.
	 * @param[in] iCompress Whether to deflate it.
	 * @param[in,out] ioEntry The entry receiving its CRC and sizes.
	 * @return Nothing, the error otherwise.
	 */
	auto writeContent(const ZipContent& iContent, bool iCompress, Directory& ioEntry) -> expected<void, ZipError>;

	/**
	 * @brief
	 *  Fail the archive with a message.
	 * @param[in] iError The error.
	 * @param[in] iMessage The cause.
	 * @return The error.
	 */
	auto fail(ZipError iError, const std::string& iMessage) -> unexpected<ZipError>;

	/// The temporary file of the archive.
	OutputFile m_file;
	/// The entries of the central directory.
	std::vector<Directory> m_entries;
	/// Whether zip64 records may be written.
	bool m_zip64;
	/// The zlib level of the deflated entries.
	int m_level;
	/// The first error, once something failed.
	std::optional<ZipError> m_error;
};

/**
 * @brief
 *  Write a folder as a zip, the folder itself at its root, files sorted, mode and dates fixed: the same folder gives
 *  the same bytes.
 * @param[in] iSourceDir The folder to archive.
 * @param[in] iOutputFile The zip to write.
 * @return False when the folder cannot be read or the zip written.
 */
[[nodiscard]] auto writeZip(const std::filesystem::path& iSourceDir, const std::filesystem::path& iOutputFile) -> bool;

}// namespace owl::nest::packaging
