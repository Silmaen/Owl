/**
 * @file SquashFsReader.h
 * @author Silmaen
 * @date 28/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace owl::nest::packaging {

/**
 * @brief
 *  Identify the content of a SquashFS image written by `SquashFsBuilder`, to name an extraction cache.
 *
 *  The identifier comes from the superblock: it changes whenever the content does.
 * @param[in] iImage The file holding the image.
 * @param[in] iOffset Byte offset of the image in the file (an AppImage runtime comes first).
 * @param[out] oError The reason of a failure.
 * @return A hexadecimal identifier, empty on failure.
 */
[[nodiscard]] auto getSquashFsId(const std::filesystem::path& iImage, uint64_t iOffset, std::string& oError)
		-> std::string;

/**
 * @brief
 *  Unpack a SquashFS image written by `SquashFsBuilder` (zstd, no fragments) under a folder.
 *
 *  Standard C++ and zstd only, no logging: the AppImage runtime builds this file alone.
 * @param[in] iImage The file holding the image.
 * @param[in] iOffset Byte offset of the image in the file.
 * @param[in] iDestination The folder receiving the content, created when missing.
 * @param[out] oError The reason of a failure.
 * @return True on success.
 */
[[nodiscard]] auto extractSquashFs(const std::filesystem::path& iImage, uint64_t iOffset,
								   const std::filesystem::path& iDestination, std::string& oError) -> bool;

}// namespace owl::nest::packaging
