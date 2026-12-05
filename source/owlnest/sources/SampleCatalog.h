/**
 * @file SampleCatalog.h
 * @author Silmaen
 * @date 05/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "packaging/Download.h"

#include <core/expected.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace owl::nest {

/**
 * @brief
 *  Why the sample catalog, or a file it lists, could not be fetched.
 */
enum struct SampleCatalogError : uint8_t {
	/// The server could not be reached: offline, refused, timed out, or not an address.
	Offline,
	/// The server answered, but not with the file (no catalog for this version, file removed).
	Unavailable,
	/// The download was cancelled.
	Cancelled,
	/// The catalog is not a JSON document of the expected shape.
	Parse,
	/// The catalog is written in a newer schema than this Owl Nest reads.
	NewerSchema,
	/// The size or the SHA-256 of the file differs from the catalog.
	Mismatch,
	/// The archive could not be unpacked, or holds no project.
	Extract,
	/// The destination exists and is not empty, or cannot be written.
	Destination,
	/// The catalog lists no such file (no sources, no build for that platform).
	Missing,
};

/**
 * @brief
 *  A file of the sample catalog: the sources of a sample, or its game built for one platform.
 */
struct SampleFile {
	/// File name on the server.
	std::string file;
	/// Absolute address, resolved against the address of the catalog.
	std::string url;
	/// Size in bytes.
	uint64_t size = 0;
	/// SHA-256, lower-case hexadecimal.
	std::string sha256;
};

/**
 * @brief
 *  A sample game of the catalog.
 */
struct SampleEntry {
	/// Identifier, the folder of the sample in `samples/` (`breakout`).
	std::string id;
	/// Name shown (`Breakout`).
	std::string name;
	/// A paragraph saying what the game is.
	std::string description;
	/// Level of the sample (`Beginner`, `Intermediate`, `Advanced`), may be empty.
	std::string level;
	/// Engine version the sample was made and built with.
	std::string engineVersion;
	/// Address of the thumbnail, empty when there is none.
	std::string thumbnail;
	/// Addresses of the screenshots.
	std::vector<std::string> screenshots;
	/// The source archive (a project folder), none when the catalog does not list it.
	std::optional<SampleFile> source;
	/// The built game, by target name (`linux-x64`, `linux-arm64`, `windows-x64`, `android-arm64`, `web`).
	std::map<std::string, SampleFile, std::less<>> platforms;
};

/**
 * @brief
 *  The catalog of the sample games of one engine version, `catalog.json` on the delivery site.
 */
struct SampleCatalog {
	/// Schema of the document.
	uint32_t schema = 0;
	/// Engine version the catalog was built for.
	std::string engineVersion;
	/// Abbreviated commit the catalog was built from.
	std::string hash;
	/// ISO date of the build.
	std::string date;
	/// The sample games, in the order of the catalog.
	std::vector<SampleEntry> samples;
};

/// The newest catalog schema this Owl Nest reads; a catalog of a newer one is refused.
constexpr uint32_t g_sampleCatalogSchema = 1;

/// The largest catalog accepted, in bytes.
constexpr uint64_t g_sampleCatalogMaxSize = uint64_t{4} << 20u;

/**
 * @brief
 *  Text of an error.
 * @param[in] iError The error.
 * @return A short sentence.
 */
[[nodiscard]] auto getErrorMessage(SampleCatalogError iError) -> std::string_view;

/**
 * @brief
 *  Address of the catalog of an engine version.
 * @param[in] iServer The delivery site, `https://host[:port]` (or a `file://` mirror).
 * @param[in] iVersion The engine version (`0.8.0`).
 * @return `<server>/samples/<version>/catalog.json`.
 */
[[nodiscard]] auto getSampleCatalogUrl(std::string_view iServer, std::string_view iVersion) -> std::string;

/**
 * @brief
 *  Read a catalog document.
 *
 *  Unknown keys are ignored (a newer catalog of the same schema stays readable); relative addresses are resolved
 *  against the address of the catalog. A sample without an `id` or a file without its `sha256` is left out.
 * @param[in] iJson The document.
 * @param[in] iCatalogUrl The address the document came from.
 * @return The catalog, the error otherwise.
 */
[[nodiscard]] auto parseSampleCatalog(std::string_view iJson, std::string_view iCatalogUrl)
		-> expected<SampleCatalog, SampleCatalogError>;

/**
 * @brief
 *  Fetch and read the catalog of this Owl Nest's engine version.
 * @param[in] iServer The delivery site.
 * @param[in] iProgress Progress callback, may be empty.
 * @return The catalog, the error otherwise.
 */
[[nodiscard]] auto fetchSampleCatalog(std::string_view iServer, const packaging::DownloadProgress& iProgress)
		-> expected<SampleCatalog, SampleCatalogError>;

/**
 * @brief
 *  Check whether the sources of a sample open in an Owl Nest.
 *
 *  The sample must not be newer than Owl Nest; before 1.0 both share their major and minor versions, from 1.0 their
 *  major version. A version that does not read as `X.Y.Z` is refused.
 * @param[in] iSampleVersion Engine version of the sample.
 * @param[in] iNestVersion Version of Owl Nest.
 * @return True when Owl Nest can open the sources.
 */
[[nodiscard]] auto isSourceCompatible(std::string_view iSampleVersion, std::string_view iNestVersion) -> bool;

/**
 * @brief
 *  Name of a target of the catalog for people.
 * @param[in] iTarget The target name (`linux-x64`).
 * @return `Linux x64`, `Linux arm64`, `Windows x64`, `Android`, `Web`, or the name itself when unknown.
 */
[[nodiscard]] auto getSampleTargetLabel(std::string_view iTarget) -> std::string;

/**
 * @brief
 *  Download a file of the catalog and check its size and SHA-256; a file that differs is removed.
 * @param[in] iFile The file of the catalog.
 * @param[in] iDestination The file written.
 * @param[in] iProgress Progress callback, may be empty.
 * @return Nothing on success, the error otherwise.
 */
auto downloadSampleFile(const SampleFile& iFile, const std::filesystem::path& iDestination,
						const packaging::DownloadProgress& iProgress) -> expected<void, SampleCatalogError>;

/**
 * @brief
 *  Download the sources of a sample, check them and unpack them as a project folder.
 *
 *  Nothing is left behind on failure: the archive and the unpacked files go through a hidden folder beside the
 *  destination, moved into place at the end.
 * @param[in] iSample The sample.
 * @param[in] iProjectDirectory The project folder to create; it must not exist, or be empty.
 * @param[in] iProgress Progress callback, may be empty.
 * @return The project folder (holding `owl_project.yml`), the error otherwise.
 */
auto installSampleSource(const SampleEntry& iSample, const std::filesystem::path& iProjectDirectory,
						 const packaging::DownloadProgress& iProgress)
		-> expected<std::filesystem::path, SampleCatalogError>;

}// namespace owl::nest
