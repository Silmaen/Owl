/**
 * @file SquashFs.h
 * @author Silmaen
 * @date 28/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <cstdint>
#include <filesystem>
#include <ostream>
#include <string>
#include <vector>

namespace owl::nest::packaging {

/**
 * @brief
 *  Writes a SquashFS 4.0 image (zstd, 128 KiB blocks, no fragments, no extended attributes) from a virtual tree, on
 *  any host and without `mksquashfs`.
 *
 *  Folders, files and links are added under paths of the image; text entries need no file on disk. The image is
 *  reproducible: sorted entries, owner 0, fixed time. Standard tools (`unsquashfs`, 7-Zip) read it, and so does
 *  `extractSquashFs`.
 */
class SquashFsBuilder final {
public:
	/**
	 * @brief
	 *  Default constructor.
	 */
	SquashFsBuilder() = default;

	/**
	 * @brief
	 *  Copy constructor.
	 */
	SquashFsBuilder(const SquashFsBuilder&) = default;

	/**
	 * @brief
	 *  Move constructor.
	 */
	SquashFsBuilder(SquashFsBuilder&&) = default;

	/**
	 * @brief
	 *  Copy assignment.
	 * @return This builder.
	 */
	auto operator=(const SquashFsBuilder&) -> SquashFsBuilder& = default;

	/**
	 * @brief
	 *  Move assignment.
	 * @return This builder.
	 */
	auto operator=(SquashFsBuilder&&) -> SquashFsBuilder& = default;

	/**
	 * @brief
	 *  Destructor.
	 */
	~SquashFsBuilder() = default;

	/**
	 * @brief
	 *  Add a folder with all its content, read when the image is written.
	 * @param[in] iImagePath Path of the folder in the image, empty for the root.
	 * @param[in] iSource The folder on disk.
	 */
	void addFolder(const std::string& iImagePath, const std::filesystem::path& iSource);

	/**
	 * @brief
	 *  Add a file read from the disk when the image is written.
	 * @param[in] iImagePath Path of the file in the image.
	 * @param[in] iSource The file on disk.
	 * @param[in] iExecutable Whether the file is executable.
	 */
	void addFile(const std::string& iImagePath, const std::filesystem::path& iSource, bool iExecutable);

	/**
	 * @brief
	 *  Add a file whose content is given.
	 * @param[in] iImagePath Path of the file in the image.
	 * @param[in] iContent The bytes of the file.
	 * @param[in] iExecutable Whether the file is executable.
	 */
	void addText(const std::string& iImagePath, std::string iContent, bool iExecutable);

	/**
	 * @brief
	 *  Add a symbolic link.
	 * @param[in] iImagePath Path of the link in the image.
	 * @param[in] iTarget What the link points to.
	 */
	void addLink(const std::string& iImagePath, std::string iTarget);

	/**
	 * @brief
	 *  Write the image at the current position of a stream.
	 * @param[in,out] ioOut A binary stream that can seek back (a file): the image follows what it already holds.
	 * @return True on success.
	 */
	[[nodiscard]] auto write(std::ostream& ioOut) const -> bool;

private:
	/**
	 * @brief
	 *  What an entry adds to the image.
	 */
	enum struct EntryKind : uint8_t {
		/// A folder read from the disk.
		Folder,
		/// A file read from the disk.
		File,
		/// A file with a given content.
		Text,
		/// A symbolic link.
		Link,
	};

	/**
	 * @brief
	 *  One addition to the image.
	 */
	struct Entry {
		/// What the entry adds.
		EntryKind kind{EntryKind::File};
		/// Path in the image.
		std::string imagePath{};// NOLINT(readability-redundant-member-init) lets designated initializers omit it
		/// Folder or file on disk.
		std::filesystem::path source{};
		/// Content of a text entry, target of a link.
		std::string text{};// NOLINT(readability-redundant-member-init) lets designated initializers omit it
		/// Whether a file is executable.
		bool executable{false};
	};

	/// The additions, applied in order when the image is written.
	std::vector<Entry> m_entries;
};

}// namespace owl::nest::packaging
