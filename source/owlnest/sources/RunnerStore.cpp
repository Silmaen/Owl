/**
 * @file RunnerStore.cpp
 * @author Silmaen
 * @date 23/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "RunnerStore.h"

#include "packaging/Download.h"
#include "packaging/TarGz.h"

#include <core/Core.h>
#include <core/Log.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace owl::nest {

namespace {

using data::assets::pack::ExportTarget;

constexpr std::string_view g_manifestName = "runners.json";
// Written once an archive is unpacked: a folder without it is an interrupted install.
constexpr std::string_view g_installedMark = ".installed";
// The cache folder of the runners a development Owl Nest imports: they carry no checksum to check.
constexpr std::string_view g_developmentHash = "dev";
constexpr std::array g_targets{ExportTarget::LinuxX64, ExportTarget::LinuxArm64, ExportTarget::WindowsX64,
							   ExportTarget::Android, ExportTarget::Web};

}// namespace

RunnerStore::RunnerStore(std::filesystem::path iNestDirectory, std::filesystem::path iCacheRoot)
	: m_nestDirectory{std::move(iNestDirectory)}, m_cacheRoot{std::move(iCacheRoot)}, m_version{getVersionString()},
	  m_hash{g_developmentHash} {
	const auto manifestFile = m_nestDirectory / g_manifestName;
	std::ifstream in(manifestFile);
	if (!in)
		return;
	const auto manifest = nlohmann::json::parse(in, nullptr, false);
	if (manifest.is_discarded() || !manifest.contains("runners")) {
		OWL_CORE_WARN("RunnerStore: Cannot read '{}'.", manifestFile.string())
		return;
	}
	m_version = manifest.value("version", m_version);
	m_hash = manifest.value("hash", "");
	for (const auto& [target, entry]: manifest["runners"].items())
		m_archives[target] = {.file = entry.value("file", ""),
							  .size = entry.value("size", uint64_t{0}),
							  .sha256 = entry.value("sha256", "")};
}

auto RunnerStore::getTargetName(const ExportTarget iTarget) -> std::string_view {
	switch (data::assets::pack::resolveExportTarget(iTarget)) {
		case ExportTarget::Android:
			return "android-arm64";
		case ExportTarget::Web:
			return "web";
		case ExportTarget::LinuxArm64:
			return "linux-arm64";
		case ExportTarget::WindowsX64:
			return "windows-x64";
		case ExportTarget::Host:
		case ExportTarget::LinuxX64:
			return "linux-x64";
	}
	return "linux-x64";
}

auto RunnerStore::getErrorMessage(const RunnerError iError) -> std::string_view {
	switch (iError) {
		case RunnerError::NoManifest:
			return "This Owl Nest lists no runner (no runners.json)";
		case RunnerError::UnknownRunner:
			return "Not a runner of this Owl Nest release";
		case RunnerError::Download:
			return "The runner server could not be reached";
		case RunnerError::Mismatch:
			return "The archive differs from the one of this release";
		case RunnerError::Extract:
			return "The archive could not be unpacked";
	}
	return "Unknown error";
}

auto RunnerStore::isBundled(const ExportTarget iTarget) -> bool {
	const auto target = data::assets::pack::resolveExportTarget(iTarget);
	return target == ExportTarget::Web || target == data::assets::pack::getHostExportTarget();
}

auto RunnerStore::getArchive(const ExportTarget iTarget) const -> std::optional<RunnerArchive> {
	if (const auto found = m_archives.find(getTargetName(iTarget)); found != m_archives.end())
		return found->second;
	return std::nullopt;
}

auto RunnerStore::getRunnerDirectory(const ExportTarget iTarget) const -> std::filesystem::path {
	if (data::assets::pack::resolveExportTarget(iTarget) == ExportTarget::Web)
		return m_nestDirectory / "web";
	if (isBundled(iTarget))
		return m_nestDirectory;
	return getCacheDirectory() / getTargetName(iTarget);
}

auto RunnerStore::isInstalled(const ExportTarget iTarget) const -> bool {
	if (isBundled(iTarget))
		return true;
	return exists(getRunnerDirectory(iTarget) / g_installedMark);
}

auto RunnerStore::getCacheDirectory() const -> std::filesystem::path {
	return m_cacheRoot / std::format("{}-{}", m_version, m_hash);
}

auto RunnerStore::getDownloadUrl(const ExportTarget iTarget, const std::string_view iServer) const -> std::string {
	const auto archive = getArchive(iTarget);
	if (!archive)
		return {};
	std::string server{iServer};
	while (server.ends_with('/')) server.pop_back();
	return std::format("{}/runners/{}/{}/{}", server, m_version, m_hash, archive->file);
}

auto RunnerStore::download(const ExportTarget iTarget, const std::string_view iServer,
						   const std::function<bool(uint64_t, uint64_t)>& iProgress) -> expected<void, RunnerError> {
	if (!hasManifest()) {
		OWL_CORE_WARN("RunnerStore: No runners.json next to Owl Nest.")
		return unexpected{RunnerError::NoManifest};
	}
	const auto archive = getArchive(iTarget);
	if (!archive) {
		OWL_CORE_WARN("RunnerStore: runners.json lists no {} runner.", getTargetName(iTarget))
		return unexpected{RunnerError::UnknownRunner};
	}
	const auto url = getDownloadUrl(iTarget, iServer);
	const auto file = m_cacheRoot / archive->file;
	if (const auto downloaded = packaging::downloadToFile(url, file, iProgress); !downloaded) {
		OWL_CORE_WARN("RunnerStore: Cannot download '{}' ({}).", url, packaging::getErrorMessage(downloaded.error()))
		return unexpected{RunnerError::Download};
	}
	std::error_code ec;
	auto installed = install(iTarget, file);
	std::filesystem::remove(file, ec);
	if (installed)
		OWL_CORE_INFO("RunnerStore: Runner {} downloaded from '{}'.", getTargetName(iTarget), url)
	return installed;
}

auto RunnerStore::getArchiveTarget(const std::string_view iFileName, const std::string_view iVersion)
		-> std::optional<ExportTarget> {
	const auto prefix = std::format("OwlGameRunner-{}-", iVersion);
	if (!iFileName.starts_with(prefix))
		return std::nullopt;
	for (const auto target: g_targets) {
		const auto suffix = std::format("-{}.tar.gz", getTargetName(target));
		if (iFileName.size() > prefix.size() + suffix.size() && iFileName.ends_with(suffix))
			return target;
	}
	return std::nullopt;
}

auto RunnerStore::importArchive(const std::filesystem::path& iArchive) -> expected<ExportTarget, RunnerError> {
	if (!hasManifest())
		return importDevelopmentArchive(iArchive);
	for (const auto target: g_targets) {
		const auto archive = getArchive(target);
		if (!archive || archive->file != iArchive.filename().string())
			continue;
		if (const auto installed = install(target, iArchive); !installed)
			return unexpected{installed.error()};
		OWL_CORE_INFO("RunnerStore: Runner {} imported from '{}'.", getTargetName(target), iArchive.string())
		return target;
	}
	OWL_CORE_WARN("RunnerStore: '{}' is no runner archive of this release.", iArchive.filename().string())
	return unexpected{RunnerError::UnknownRunner};
}

auto RunnerStore::importDevelopmentArchive(const std::filesystem::path& iArchive)
		-> expected<ExportTarget, RunnerError> {
	const auto target = getArchiveTarget(iArchive.filename().string(), m_version);
	if (!target) {
		OWL_CORE_WARN("RunnerStore: '{}' is no runner archive of Owl {}.", iArchive.filename().string(), m_version)
		return unexpected{RunnerError::UnknownRunner};
	}
	if (const auto unpacked = unpack(*target, iArchive, packaging::sha256OfFile(iArchive)); !unpacked)
		return unexpected{unpacked.error()};
	OWL_CORE_WARN("RunnerStore: Runner {} imported unchecked from '{}': this development Owl Nest has no runners.json.",
				  getTargetName(*target), iArchive.string())
	return *target;
}

auto RunnerStore::removeOtherVersions() -> size_t {
	size_t removed = 0;
	std::error_code ec;
	const auto current = getCacheDirectory().filename();
	for (const auto& entry: std::filesystem::directory_iterator(m_cacheRoot, ec)) {
		if (!entry.is_directory() || entry.path().filename() == current)
			continue;
		if (std::filesystem::remove_all(entry.path(), ec) > 0 && !ec)
			++removed;
	}
	return removed;
}

auto RunnerStore::install(const ExportTarget iTarget, const std::filesystem::path& iArchive) const
		-> expected<void, RunnerError> {
	const auto archive = getArchive(iTarget);
	if (!archive)
		return unexpected{RunnerError::UnknownRunner};
	std::error_code ec;
	if (std::filesystem::file_size(iArchive, ec) != archive->size || ec ||
		packaging::sha256OfFile(iArchive) != archive->sha256) {
		OWL_CORE_WARN("RunnerStore: '{}' differs from the {} runner of this release.", iArchive.string(),
					  getTargetName(iTarget))
		return unexpected{RunnerError::Mismatch};
	}
	return unpack(iTarget, iArchive, archive->sha256);
}

auto RunnerStore::unpack(const ExportTarget iTarget, const std::filesystem::path& iArchive,
						 const std::string_view iSha256) const -> expected<void, RunnerError> {
	std::error_code ec;
	const auto directory = getRunnerDirectory(iTarget);
	std::filesystem::remove_all(directory, ec);
	std::filesystem::create_directories(directory, ec);
	if (!packaging::extractTarGz(iArchive, directory)) {
		OWL_CORE_WARN("RunnerStore: Cannot unpack '{}' into '{}'.", iArchive.string(), directory.string())
		std::filesystem::remove_all(directory, ec);
		return unexpected{RunnerError::Extract};
	}
	std::ofstream{directory / g_installedMark} << iSha256 << "\n";
	return {};
}

}// namespace owl::nest
