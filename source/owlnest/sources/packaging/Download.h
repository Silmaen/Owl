/**
 * @file Download.h
 * @author Silmaen
 * @date 05/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <core/expected.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

namespace owl::nest::packaging {

/**
 * @brief
 *  Why a download failed.
 */
enum struct DownloadError : uint8_t {
	/// The address is neither `http://`, `https://` nor `file://`.
	BadUrl,
	/// The server could not be reached (offline, refused, timed out), or the local file is missing.
	Unreachable,
	/// The server answered something else than 200.
	Status,
	/// The progress callback asked to stop.
	Cancelled,
	/// The file could not be written, or the answer is larger than allowed.
	Write,
};

/**
 * @brief
 *  Called with the bytes received and the total (0 when unknown); false cancels the download.
 */
using DownloadProgress = std::function<bool(uint64_t, uint64_t)>;

/**
 * @brief
 *  Text of a download error.
 * @param[in] iError The error.
 * @return A short sentence.
 */
[[nodiscard]] auto getErrorMessage(DownloadError iError) -> std::string_view;

/**
 * @brief
 *  The user agent of every request of Owl Nest to the delivery site: exactly `OwlNest/<engine version>`.
 * @return The user agent.
 */
[[nodiscard]] auto getUserAgent() -> std::string;

/**
 * @brief
 *  SHA-256 of a file.
 * @param[in] iFile The file.
 * @return The checksum, lower-case hexadecimal; empty when the file cannot be read.
 */
[[nodiscard]] auto sha256OfFile(const std::filesystem::path& iFile) -> std::string;

/**
 * @brief
 *  Resolve an address against the one of the document that names it.
 *
 *  An absolute address (`scheme://...`) stays as it is; a path starting with `/` keeps the scheme and host of the
 *  base; any other path replaces the last segment of the base.
 * @param[in] iBase The address of the document (`https://host/samples/0.8.0/catalog.json`).
 * @param[in] iReference The address it names, absolute or relative.
 * @return The absolute address.
 */
[[nodiscard]] auto resolveUrl(std::string_view iBase, std::string_view iReference) -> std::string;

/**
 * @brief
 *  Download an address into a file, through `<file>.part` renamed at the end: an interrupted download leaves
 *  nothing behind.
 *
 *  `http://` and `https://` addresses are fetched with the user agent of Owl Nest; a `file://` address is copied,
 *  which serves local mirrors and the tests.
 * @param[in] iUrl The address.
 * @param[in] iFile The file written.
 * @param[in] iProgress Progress callback, may be empty.
 * @return Nothing on success, the error otherwise.
 */
auto downloadToFile(std::string_view iUrl, const std::filesystem::path& iFile, const DownloadProgress& iProgress)
		-> expected<void, DownloadError>;

/**
 * @brief
 *  Download a small document into memory.
 * @param[in] iUrl The address (`http://`, `https://` or `file://`).
 * @param[in] iMaxSize The largest answer accepted, in bytes.
 * @param[in] iProgress Progress callback, may be empty.
 * @return The content, the error otherwise.
 */
auto downloadToString(std::string_view iUrl, uint64_t iMaxSize, const DownloadProgress& iProgress)
		-> expected<std::string, DownloadError>;

}// namespace owl::nest::packaging
