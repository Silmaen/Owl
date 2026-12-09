/**
 * @file ExportReport.cpp
 * @author Silmaen
 * @date 23/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "data/assets/pack/ExportReport.h"

#include "core/YamlEmitter.h"
#include "data/assets/AssetMeta.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <set>
#include <string>
#include <system_error>
#include <vector>

namespace owl::data::assets::pack {

namespace {

auto isSharedLibrary(const std::filesystem::path& iFile) -> bool {
	const auto ext = iFile.extension().string();
	return ext == ".so" || ext == ".dll" || ext == ".dylib" ||
		   iFile.filename().string().find(".so.") != std::string::npos;
}

auto normalized(const std::filesystem::path& iPath) -> std::filesystem::path {
	std::error_code ec;
	auto result = std::filesystem::weakly_canonical(iPath, ec);
	return ec ? iPath.lexically_normal() : result;
}

auto isInside(const std::filesystem::path& iFile, const std::filesystem::path& iDirectory) -> bool {
	const auto relative = iFile.lexically_relative(iDirectory);
	return !relative.empty() && *relative.begin() != "..";
}

void emitList(core::YamlEmitter& ioOut, const char* iKey, const std::vector<std::string>& iValues) {
	ioOut << core::yaml::Key << iKey << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& value: iValues) ioOut << value;
	ioOut << core::yaml::EndSeq;
}

}// namespace

void ExportReport::addWarnings(const std::vector<std::string>& iWarnings) {
	for (const auto& warning: iWarnings)
		if (std::ranges::find(warnings, warning) == warnings.end())
			warnings.push_back(warning);
}

auto ExportReport::toYaml() const -> std::string {
	core::YamlEmitter out;
	out << core::yaml::BeginMap << core::yaml::Key << "ExportReport" << core::yaml::Value << core::yaml::BeginMap;
	out << core::yaml::Key << "GameDirectory" << core::yaml::Value << gameDirectory.string();
	out << core::yaml::Key << "Platform" << core::yaml::Value << platform;
	out << core::yaml::Key << "Sizes" << core::yaml::Value << core::yaml::BeginMap;
	out << core::yaml::Key << "Total" << core::yaml::Value << sizes.getTotal();
	out << core::yaml::Key << "Pack" << core::yaml::Value << sizes.pack;
	out << core::yaml::Key << "Runner" << core::yaml::Value << sizes.runner;
	out << core::yaml::Key << "Libraries" << core::yaml::Value << sizes.libraries;
	out << core::yaml::Key << "Other" << core::yaml::Value << sizes.other;
	out << core::yaml::EndMap;
	out << core::yaml::Key << "Assets" << core::yaml::Value << core::yaml::BeginMap;
	out << core::yaml::Key << "Packed" << core::yaml::Value << assetCount;
	out << core::yaml::Key << "Cooked" << core::yaml::Value << cookedAssets;
	out << core::yaml::Key << "CacheHits" << core::yaml::Value << cacheHits;
	out << core::yaml::EndMap;
	out << core::yaml::Key << "Renderers" << core::yaml::Value << core::yaml::Flow << renderers;
	out << core::yaml::Key << "Shaders" << core::yaml::Value << core::yaml::BeginMap;
	out << core::yaml::Key << "Baked" << core::yaml::Value << shadersBaked;
	out << core::yaml::Key << "Targets" << core::yaml::Value << core::yaml::Flow << shaderTargets;
	out << core::yaml::Key << "EngineFilesSkipped" << core::yaml::Value << engineFilesSkipped;
	out << core::yaml::EndMap;
	std::vector<std::string> modNames;
	modNames.reserve(mods.size());
	for (const auto& mod: mods) modNames.push_back(mod.filename().string());
	emitList(out, "Mods", modNames);
	emitList(out, "UnusedAssets", unusedAssets);
	emitList(out, "Warnings", warnings);
	out << core::yaml::EndMap << core::yaml::EndMap;
	return std::string{out.str()} + "\n";
}

auto ExportReport::getSummary() const -> std::string {
	auto summary = std::format("Game written to '{}' ({}).\n", gameDirectory.string(), platform);
	summary += std::format("Size: {} (pack {}, runner {}, libraries {}, other {}).\n", formatByteSize(sizes.getTotal()),
						   formatByteSize(sizes.pack), formatByteSize(sizes.runner), formatByteSize(sizes.libraries),
						   formatByteSize(sizes.other));
	std::string targets;
	for (const auto& target: shaderTargets) targets += (targets.empty() ? "" : ", ") + target;
	summary += std::format("Assets: {} packed; shaders: {} baked for {}.\n", assetCount, shadersBaked,
						   targets.empty() ? std::string{"no target"} : targets);
	summary += std::format("Unused assets: {}; warnings: {}.", unusedAssets.size(), warnings.size());
	return summary;
}

auto ExportReport::write() const -> bool {
	const auto file = gameDirectory / g_exportReportFile;
	std::ofstream out(file, std::ios::binary);
	if (!out) {
		OWL_CORE_WARN("ExportReport: Cannot write '{}'.", file.string())
		return false;
	}
	out << toYaml();
	if (!out) {
		OWL_CORE_WARN("ExportReport: Cannot write '{}'.", file.string())
		return false;
	}
	return true;
}

auto classifyExportFile(const std::filesystem::path& iFile, const std::filesystem::path& iExecutable)
		-> ExportFileKind {
	const auto ext = iFile.extension().string();
	if (ext == ".owlpack" || ext == ".owlmod")
		return ExportFileKind::Pack;
	if ((!iExecutable.empty() && iFile.filename() == iExecutable.filename()) ||
		iFile.filename().string().starts_with("OwlGameRunner."))
		return ExportFileKind::Runner;
	if (isSharedLibrary(iFile))
		return ExportFileKind::Library;
	return ExportFileKind::Other;
}

auto measureExportSizes(const std::filesystem::path& iGameDirectory, const std::filesystem::path& iExecutable)
		-> ExportSizes {
	ExportSizes sizes;
	std::error_code ec;
	for (const auto& entry: std::filesystem::recursive_directory_iterator(iGameDirectory, ec)) {
		std::error_code fileEc;
		if (entry.is_symlink(fileEc) || !entry.is_regular_file(fileEc))
			continue;
		const auto bytes = entry.file_size(fileEc);
		if (fileEc)
			continue;
		const bool topLevel = entry.path().parent_path() == iGameDirectory;
		switch (classifyExportFile(entry.path(), topLevel ? iExecutable : std::filesystem::path{})) {
			case ExportFileKind::Pack:
				sizes.pack += bytes;
				break;
			case ExportFileKind::Runner:
				sizes.runner += bytes;
				break;
			case ExportFileKind::Library:
				sizes.libraries += bytes;
				break;
			case ExportFileKind::Other:
				sizes.other += bytes;
				break;
		}
	}
	if (ec)
		OWL_CORE_WARN("ExportReport: Cannot measure '{}': {}.", iGameDirectory.string(), ec.message())
	return sizes;
}

auto findUnusedAssets(const std::filesystem::path& iProjectDirectory, const std::vector<AssetReference>& iUsed,
					  const std::vector<std::filesystem::path>& iExcluded) -> std::vector<std::string> {
	std::set<std::filesystem::path> used;
	for (const auto& ref: iUsed) used.insert(normalized(ref.diskPath));
	std::vector<std::filesystem::path> excluded;
	excluded.reserve(iExcluded.size());
	for (const auto& path: iExcluded)
		if (!path.empty())
			excluded.push_back(normalized(path));
	const auto root = normalized(iProjectDirectory);
	std::vector<std::string> unused;
	std::error_code ec;
	for (auto it = std::filesystem::recursive_directory_iterator(root, ec);
		 !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
		const auto& path = it->path();
		const bool hidden = path.filename().string().starts_with('.');
		const bool skipped = std::ranges::any_of(excluded, [&path](const std::filesystem::path& iExcludedPath) -> bool {
			return path == iExcludedPath || isInside(path, iExcludedPath);
		});
		std::error_code typeEc;
		if (it->is_directory(typeEc)) {
			if (hidden || skipped)
				it.disable_recursion_pending();
			continue;
		}
		if (hidden || skipped || !it->is_regular_file(typeEc) || !importerOf(path).has_value())
			continue;
		if (!used.contains(path))
			unused.push_back(path.lexically_relative(root).generic_string());
	}
	if (ec)
		OWL_CORE_WARN("ExportReport: Cannot list the assets of '{}': {}.", root.string(), ec.message())
	std::ranges::sort(unused);
	return unused;
}

auto formatByteSize(const uintmax_t iBytes) -> std::string {
	constexpr std::array<const char*, 3> units{"KiB", "MiB", "GiB"};
	if (iBytes < 1024)
		return std::format("{} B", iBytes);
	auto value = static_cast<double>(iBytes) / 1024.0;
	size_t unit = 0;
	while (value >= 1024.0 && unit + 1 < units.size()) {
		value /= 1024.0;
		++unit;
	}
	if (value < 10.0)
		return std::format("{:.2f} {}", value, units[unit]);
	if (value < 100.0)
		return std::format("{:.1f} {}", value, units[unit]);
	return std::format("{:.0f} {}", value, units[unit]);
}

}// namespace owl::data::assets::pack
