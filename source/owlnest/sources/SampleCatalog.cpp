/**
 * @file SampleCatalog.cpp
 * @author Silmaen
 * @date 05/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "SampleCatalog.h"

#include "packaging/TarGz.h"

#include <core/Core.h>
#include <core/Log.h>

#include <nlohmann/json.hpp>

#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace owl::nest {

namespace {

constexpr std::string_view g_projectFile = "owl_project.yml";

auto fromDownload(const packaging::DownloadError iError) -> SampleCatalogError {
	switch (iError) {
		case packaging::DownloadError::Cancelled:
			return SampleCatalogError::Cancelled;
		case packaging::DownloadError::Status:
			return SampleCatalogError::Unavailable;
		case packaging::DownloadError::Write:
			return SampleCatalogError::Destination;
		case packaging::DownloadError::BadUrl:
		case packaging::DownloadError::Unreachable:
			return SampleCatalogError::Offline;
	}
	return SampleCatalogError::Offline;
}

auto readText(const nlohmann::json& iNode, const char* iKey) -> std::string {
	if (const auto found = iNode.find(iKey); found != iNode.end() && found->is_string())
		return found->get<std::string>();
	return {};
}

auto readFile(const nlohmann::json& iNode, const std::string_view iCatalogUrl) -> std::optional<SampleFile> {
	if (!iNode.is_object())
		return std::nullopt;
	SampleFile file{.file = readText(iNode, "file"),
					.url = readText(iNode, "url"),
					.size = 0,
					.sha256 = readText(iNode, "sha256")};
	if (const auto size = iNode.find("size"); size != iNode.end() && size->is_number_unsigned())
		file.size = size->get<uint64_t>();
	if (file.url.empty())
		file.url = file.file;
	if (file.url.empty() || file.sha256.size() != 64 || file.size == 0) {
		OWL_CORE_WARN("SampleCatalog: File '{}' left out: no address, size or SHA-256.", file.file)
		return std::nullopt;
	}
	if (file.file.empty())
		file.file = file.url.substr(file.url.rfind('/') + 1);
	file.url = packaging::resolveUrl(iCatalogUrl, file.url);
	return file;
}

auto readSample(const nlohmann::json& iNode, const std::string_view iCatalogUrl, const std::string& iEngineVersion)
		-> std::optional<SampleEntry> {
	SampleEntry sample{.id = readText(iNode, "id"),
					   .name = readText(iNode, "name"),
					   .description = readText(iNode, "description"),
					   .level = readText(iNode, "level"),
					   .engineVersion = readText(iNode, "engineVersion"),
					   .thumbnail = readText(iNode, "thumbnail"),
					   .screenshots = {},
					   .source = std::nullopt,
					   .platforms = {}};
	if (sample.id.empty() || sample.id.find_first_of("/\\.") != std::string::npos) {
		OWL_CORE_WARN("SampleCatalog: A sample without a valid id is left out.")
		return std::nullopt;
	}
	if (sample.name.empty())
		sample.name = sample.id;
	if (sample.engineVersion.empty())
		sample.engineVersion = iEngineVersion;
	if (!sample.thumbnail.empty())
		sample.thumbnail = packaging::resolveUrl(iCatalogUrl, sample.thumbnail);
	if (const auto shots = iNode.find("screenshots"); shots != iNode.end() && shots->is_array()) {
		for (const auto& shot: *shots)
			if (shot.is_string())
				sample.screenshots.push_back(packaging::resolveUrl(iCatalogUrl, shot.get<std::string>()));
	}
	if (const auto source = iNode.find("source"); source != iNode.end())
		sample.source = readFile(*source, iCatalogUrl);
	if (const auto platforms = iNode.find("platforms"); platforms != iNode.end() && platforms->is_object()) {
		for (const auto& [target, entry]: platforms->items())
			if (auto file = readFile(entry, iCatalogUrl); file)
				sample.platforms.emplace(target, std::move(*file));
	}
	return sample;
}

auto parseVersion(const std::string_view iVersion) -> std::optional<std::array<uint32_t, 3>> {
	std::array<uint32_t, 3> parts{};
	const auto* cursor = iVersion.data();
	const auto* end = iVersion.data() + iVersion.size();
	for (size_t i = 0; i < parts.size(); ++i) {
		const auto [next, ec] = std::from_chars(cursor, end, parts[i]);
		if (ec != std::errc{} || next == cursor)
			return std::nullopt;
		cursor = next;
		if (i + 1 < parts.size()) {
			if (cursor == end || *cursor != '.')
				return std::nullopt;
			++cursor;
		}
	}
	return parts;
}

// The single folder holding `owl_project.yml` at the top of an unpacked archive, or the folder itself.
auto findProjectRoot(const std::filesystem::path& iUnpacked) -> std::optional<std::filesystem::path> {
	std::error_code ec;
	if (exists(iUnpacked / g_projectFile, ec))
		return iUnpacked;
	std::optional<std::filesystem::path> found;
	for (const auto& entry: std::filesystem::directory_iterator(iUnpacked, ec)) {
		if (!entry.is_directory(ec) || !exists(entry.path() / g_projectFile, ec))
			continue;
		if (found)
			return std::nullopt;
		found = entry.path();
	}
	return found;
}

auto isEmptyOrMissing(const std::filesystem::path& iDirectory) -> bool {
	std::error_code ec;
	if (!exists(iDirectory, ec))
		return true;
	return is_directory(iDirectory, ec) && std::filesystem::is_empty(iDirectory, ec);
}

}// namespace

auto getErrorMessage(const SampleCatalogError iError) -> std::string_view {
	switch (iError) {
		case SampleCatalogError::Offline:
			return "The sample server could not be reached: check the network, or the server in the Settings";
		case SampleCatalogError::Unavailable:
			return "The server has no sample catalog or file for this version of Owl Nest";
		case SampleCatalogError::Cancelled:
			return "Cancelled";
		case SampleCatalogError::Parse:
			return "The sample catalog cannot be read";
		case SampleCatalogError::NewerSchema:
			return "The sample catalog needs a newer Owl Nest";
		case SampleCatalogError::Mismatch:
			return "The file differs from the catalog (size or SHA-256): it was not kept";
		case SampleCatalogError::Extract:
			return "The archive could not be unpacked as a project";
		case SampleCatalogError::Destination:
			return "The destination is not an empty folder, or cannot be written";
		case SampleCatalogError::Missing:
			return "The catalog has no such file for this sample";
	}
	return "Unknown error";
}

auto getSampleCatalogUrl(const std::string_view iServer, const std::string_view iVersion) -> std::string {
	std::string server{iServer};
	while (server.ends_with('/')) server.pop_back();
	return std::format("{}/samples/{}/catalog.json", server, iVersion);
}

auto parseSampleCatalog(const std::string_view iJson, const std::string_view iCatalogUrl)
		-> expected<SampleCatalog, SampleCatalogError> {
	const auto document = nlohmann::json::parse(iJson, nullptr, false);
	if (document.is_discarded() || !document.is_object()) {
		OWL_CORE_WARN("SampleCatalog: '{}' is not a JSON object.", iCatalogUrl)
		return unexpected{SampleCatalogError::Parse};
	}
	const auto schema = document.find("schema");
	if (schema == document.end() || !schema->is_number_unsigned() || schema->get<uint32_t>() == 0) {
		OWL_CORE_WARN("SampleCatalog: '{}' has no schema.", iCatalogUrl)
		return unexpected{SampleCatalogError::Parse};
	}
	SampleCatalog catalog{.schema = schema->get<uint32_t>(),
						  .engineVersion = readText(document, "engineVersion"),
						  .hash = readText(document, "hash"),
						  .date = readText(document, "date"),
						  .samples = {}};
	if (catalog.schema > g_sampleCatalogSchema) {
		OWL_CORE_WARN("SampleCatalog: '{}' has schema {}, this Owl Nest reads up to {}.", iCatalogUrl, catalog.schema,
					  g_sampleCatalogSchema)
		return unexpected{SampleCatalogError::NewerSchema};
	}
	const auto samples = document.find("samples");
	if (samples == document.end() || !samples->is_array()) {
		OWL_CORE_WARN("SampleCatalog: '{}' has no sample list.", iCatalogUrl)
		return unexpected{SampleCatalogError::Parse};
	}
	for (const auto& node: *samples) {
		if (!node.is_object())
			continue;
		if (auto sample = readSample(node, iCatalogUrl, catalog.engineVersion); sample)
			catalog.samples.push_back(std::move(*sample));
	}
	return catalog;
}

auto fetchSampleCatalog(const std::string_view iServer, const packaging::DownloadProgress& iProgress)
		-> expected<SampleCatalog, SampleCatalogError> {
	const auto url = getSampleCatalogUrl(iServer, getVersionString());
	const auto content = packaging::downloadToString(url, g_sampleCatalogMaxSize, iProgress);
	if (!content) {
		OWL_CORE_WARN("SampleCatalog: Cannot fetch '{}' ({}).", url, packaging::getErrorMessage(content.error()))
		return unexpected{fromDownload(content.error())};
	}
	return parseSampleCatalog(*content, url);
}

auto isSourceCompatible(const std::string_view iSampleVersion, const std::string_view iNestVersion) -> bool {
	const auto sample = parseVersion(iSampleVersion);
	const auto nest = parseVersion(iNestVersion);
	if (!sample || !nest)
		return false;
	if ((*sample)[0] != (*nest)[0])
		return false;
	if ((*nest)[0] == 0 && (*sample)[1] != (*nest)[1])
		return false;
	return *sample <= *nest;
}

auto getSampleTargetLabel(const std::string_view iTarget) -> std::string {
	constexpr std::array<std::pair<std::string_view, std::string_view>, 5> labels{{{"linux-x64", "Linux x64"},
																				   {"linux-arm64", "Linux arm64"},
																				   {"windows-x64", "Windows x64"},
																				   {"android-arm64", "Android"},
																				   {"web", "Web"}}};
	for (const auto& [name, label]: labels)
		if (name == iTarget)
			return std::string{label};
	return std::string{iTarget};
}

auto downloadSampleFile(const SampleFile& iFile, const std::filesystem::path& iDestination,
						const packaging::DownloadProgress& iProgress) -> expected<void, SampleCatalogError> {
	if (const auto downloaded = packaging::downloadToFile(iFile.url, iDestination, iProgress); !downloaded) {
		OWL_CORE_WARN("SampleCatalog: Cannot download '{}' ({}).", iFile.url,
					  packaging::getErrorMessage(downloaded.error()))
		return unexpected{fromDownload(downloaded.error())};
	}
	std::error_code ec;
	if (std::filesystem::file_size(iDestination, ec) != iFile.size || ec ||
		packaging::sha256OfFile(iDestination) != iFile.sha256) {
		OWL_CORE_WARN("SampleCatalog: '{}' differs from the catalog, removed.", iDestination.string())
		std::filesystem::remove(iDestination, ec);
		return unexpected{SampleCatalogError::Mismatch};
	}
	return {};
}

auto installSampleSource(const SampleEntry& iSample, const std::filesystem::path& iProjectDirectory,
						 const packaging::DownloadProgress& iProgress)
		-> expected<std::filesystem::path, SampleCatalogError> {
	if (!iSample.source) {
		OWL_CORE_WARN("SampleCatalog: The catalog lists no sources for '{}'.", iSample.id)
		return unexpected{SampleCatalogError::Missing};
	}
	if (iProjectDirectory.empty() || !isEmptyOrMissing(iProjectDirectory)) {
		OWL_CORE_WARN("SampleCatalog: '{}' is not an empty folder.", iProjectDirectory.string())
		return unexpected{SampleCatalogError::Destination};
	}
	std::error_code ec;
	const auto parent = iProjectDirectory.parent_path();
	const auto work = parent / std::format(".{}.download", iProjectDirectory.filename().string());
	std::filesystem::remove_all(work, ec);
	std::filesystem::create_directories(work / "unpacked", ec);
	if (ec) {
		OWL_CORE_WARN("SampleCatalog: Cannot create '{}' ({}).", work.string(), ec.message())
		return unexpected{SampleCatalogError::Destination};
	}
	const auto cleanUp = [&work]() -> void {
		std::error_code ignored;
		std::filesystem::remove_all(work, ignored);
	};
	const auto archive = work / iSample.source->file;
	if (const auto downloaded = downloadSampleFile(*iSample.source, archive, iProgress); !downloaded) {
		cleanUp();
		return unexpected{downloaded.error()};
	}
	if (!packaging::extractTarGz(archive, work / "unpacked")) {
		OWL_CORE_WARN("SampleCatalog: Cannot unpack '{}'.", archive.string())
		cleanUp();
		return unexpected{SampleCatalogError::Extract};
	}
	const auto root = findProjectRoot(work / "unpacked");
	if (!root) {
		OWL_CORE_WARN("SampleCatalog: '{}' holds no single project.", archive.string())
		cleanUp();
		return unexpected{SampleCatalogError::Extract};
	}
	std::filesystem::remove(iProjectDirectory, ec);
	std::filesystem::rename(*root, iProjectDirectory, ec);
	cleanUp();
	if (ec) {
		OWL_CORE_WARN("SampleCatalog: Cannot move the sources to '{}' ({}).", iProjectDirectory.string(), ec.message())
		return unexpected{SampleCatalogError::Destination};
	}
	OWL_CORE_INFO("SampleCatalog: Sample '{}' unpacked into '{}'.", iSample.id, iProjectDirectory.string())
	return iProjectDirectory;
}

}// namespace owl::nest
