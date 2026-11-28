/**
 * @file TarGz.h
 * @author Silmaen
 * @date 27/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <filesystem>

namespace owl::nest::packaging {

/**
 * @brief
 *  Write a folder as a gzip-compressed POSIX tar (`ustar`), from any host, without an external archiver.
 *
 *  The folder and its subtree are stored under the folder's own name, so the archive extracts to a single
 *  directory. Regular files and directories keep their relative path and, for a file, its executable bit; the
 *  archive is deterministic (entries sorted by path, fixed modification time). Used by the desktop game export to
 *  write the portable `<game>.tar.gz` beside the exported folder.
 * @param[in] iSourceDir The folder archived; its name becomes the top-level directory of the archive.
 * @param[in] iOutputFile The `.tar.gz` file to write.
 * @return True on success.
 */
[[nodiscard]] auto writeTarGz(const std::filesystem::path& iSourceDir, const std::filesystem::path& iOutputFile)
		-> bool;

/**
 * @brief
 *  Unpack the regular files, folders and symbolic links of a gzip-compressed tar (`ustar`, PAX and GNU long names).
 *
 *  Paths escaping the destination are refused.
 * @param[in] iArchive The `.tar.gz` file to read.
 * @param[in] iDestination The folder the contents are written under.
 * @return True on success.
 */
[[nodiscard]] auto extractTarGz(const std::filesystem::path& iArchive, const std::filesystem::path& iDestination)
		-> bool;

}// namespace owl::nest::packaging
