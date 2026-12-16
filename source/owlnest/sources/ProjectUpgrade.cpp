/**
 * @file ProjectUpgrade.cpp
 * @author Silmaen
 * @date 16/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "ProjectUpgrade.h"


#include <core/Core.h>
#include <core/Log.h>
#include <data/assets/AssetMeta.h>
#include <data/assets/pack/ExtensionManifest.h>
#include <data/dialogue/Dialogue.h>
#include <data/fonts/FontSettings.h>
#include <data/localisation/Localisation.h>
#include <data/sequence/Sequence.h>
#include <data/table/DataTable.h>
#include <data/voxel/VoxelStructure.h>
#if OWL_WITH_GUI
#include <gui/widgets/NodeCanvasSerializer.h>
#endif
#include <input/ActionMap.h>
#include <platform/AtomicFile.h>
#include <platform/FileUtils.h>
#include <renderer/Material.h>
#include <scene/AnimationClip.h>
#include <scene/HudTheme.h>
#include <scene/PrefabSerializer.h>
#include <scene/Replay.h>
#include <scene/SceneSerializer.h>
#include <scene/SettingsManager.h>
#include <scene/TilemapAsset.h>
#include <scene/Tileset.h>
#include <scene/ai/BehaviourTree.h>
#include <scene/pcg/PcgGraph.h>
#include <script/visual/VisualScript.h>
#include <sound/SoundCue.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <exception>
#include <format>
#include <iterator>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace owl::nest {

namespace {

using FormatGetter = auto (*)() -> const core::DocumentFormat&;

constexpr std::array<core::MigrationStep, 0> g_projectMigrations{};
constexpr core::DocumentFormat g_projectFormat{.name = "Project", .migrations = g_projectMigrations};

// Not constexpr: on Windows the address of a function imported from the engine DLL is not a constant expression.
const std::array<std::pair<std::string_view, FormatGetter>, 5> g_formatByName{{
		{project_upgrade::g_projectFile, &project_upgrade::projectFormat},
		{"game_settings.yml", &scene::SettingsManager::format},
		{input::ActionMap::fileName, &input::ActionMap::format},
		{data::localisation::Localisation::fileName, &data::localisation::Localisation::format},
		{data::assets::pack::g_extensionManifestEntry, &data::assets::pack::ExtensionManifest::format},
}};

// A format 3 tilemap has a binary payload: an older one is loaded and saved through the asset, never rewritten.
auto resaveTilemap(const std::filesystem::path& iFile) -> bool {
	scene::TilemapAsset tilemap;
	if (!tilemap.loadFromFile(iFile)) {
		OWL_ERROR("Upgrade: Cannot load the tilemap '{}'.", iFile.string())
		return false;
	}
	return tilemap.saveToFile(iFile, iFile.stem().string());
}

using Resave = auto (*)(const std::filesystem::path& iFile) -> bool;

constexpr std::array<std::pair<std::string_view, Resave>, 1> g_resaveByExtension{{
		{".owltilemap", &resaveTilemap},
}};

auto sceneFormat() -> const core::DocumentFormat& { return scene::SceneSerializer::format(scene::DocumentKind::Scene); }

auto hudFormat() -> const core::DocumentFormat& { return scene::SceneSerializer::format(scene::DocumentKind::Hud); }

// The flow graphs (.owlflow) are a format of the GUI module.
const std::array<std::pair<std::string_view, FormatGetter>, 19 + OWL_WITH_GUI> g_formatByExtension{{
		{".owl", &sceneFormat},
		{".owlhud", &hudFormat},
		{".owlprefab", &scene::PrefabSerializer::format},
		{".owltilemap", &scene::TilemapAsset::format},
		{".owltileset", &scene::Tileset::format},
		{".owlanim", &scene::AnimationClip::format},
		{".owlhudtheme", &scene::HudTheme::format},
		{".owlreplay", &scene::Replay::format},
		{".owlpcg", &scene::pcg::Graph::format},
		{".owlbt", &scene::ai::BehaviourTree::format},
		{".owlmat", &renderer::MaterialAsset::format},
		{".owlsound", &sound::SoundCue::format},
		{".owltable", &data::table::DataTable::format},
		{".owldlg", &data::dialogue::Dialogue::format},
		{".owlseq", &data::sequence::Sequence::format},
		{".owlvoxstruct", &data::voxel::VoxelStructure::format},
		{".owlfont", &data::fonts::FontSettings::format},
		{".owlmeta", &data::assets::AssetMeta::format},
		{".owlvs", &script::visual::VisualScript::format},
#if OWL_WITH_GUI
		{".owlflow", &gui::widgets::NodeCanvasSerializer::format},
#endif
}};

auto isHidden(const std::filesystem::path& iPath) -> bool {
	const auto name = iPath.filename().string();
	return !name.empty() && name.front() == '.';
}

auto classify(const std::filesystem::path& iFile, const std::filesystem::path& iRoot,
			  const core::DocumentFormat& iFormat) -> std::optional<UpgradeFile> {
	UpgradeFile file{.path = iFile.lexically_relative(iRoot),
					 .format = iFormat.name,
					 .version = 0,
					 .current = iFormat.currentVersion(),
					 .state = UpgradeState::Invalid};
	std::string text;
	try {
		text = platform::fileToString(iFile);
	} catch (const std::exception& iEx) {
		OWL_WARN("Upgrade: Cannot read '{}': {}.", iFile.string(), iEx.what())
		return file;
	}
	const auto version = project_upgrade::readFileVersion(text);
	if (!version)
		return file;
	file.version = *version;
	if (file.version == file.current)
		return std::nullopt;
	file.state = file.version < file.current ? UpgradeState::Older : UpgradeState::Newer;
	return file;
}

auto migrate(const std::filesystem::path& iFile, const core::DocumentFormat& iFormat) -> bool {
	const auto extension = iFile.extension().string();
	for (const auto& [ext, resave]: g_resaveByExtension)
		if (extension == ext)
			return resave(iFile);
	std::string text;
	try {
		text = platform::fileToString(iFile);
	} catch (const std::exception& iEx) {
		OWL_ERROR("Upgrade: Cannot read '{}': {}.", iFile.string(), iEx.what())
		return false;
	}
	if (const auto version = core::upgradeDocumentText(iFormat, text, iFile.string()); !version) {
		OWL_ERROR("Upgrade: Cannot migrate '{}': {}.", iFile.string(), core::describe(version.error()))
		return false;
	}
	if (const auto written = platform::writeFileAtomic(iFile, text); !written) {
		OWL_ERROR("Upgrade: Cannot write '{}': {}.", iFile.string(), platform::describe(written.error()))
		return false;
	}
	return true;
}

auto recordEngineVersion(const std::filesystem::path& iProjectDirectory) -> bool {
	const auto file = iProjectDirectory / project_upgrade::g_projectFile;
	std::string text;
	try {
		text = platform::fileToString(file);
	} catch (const std::exception& iEx) {
		OWL_ERROR("Upgrade: Cannot read '{}': {}.", file.string(), iEx.what())
		return false;
	}
	const auto recorded = project_upgrade::withEngineVersion(text, getVersionString());
	if (!recorded) {
		OWL_ERROR("Upgrade: No 'OwlProject' map in '{}', the engine version is not recorded.", file.string())
		return false;
	}
	if (const auto written = platform::writeFileAtomic(file, *recorded); !written) {
		OWL_ERROR("Upgrade: Cannot write '{}': {}.", file.string(), platform::describe(written.error()))
		return false;
	}
	return true;
}

}// namespace

auto UpgradePlan::countOf(const UpgradeState iState) const -> size_t {
	return static_cast<size_t>(
			std::ranges::count_if(files, [iState](const UpgradeFile& iFile) -> bool { return iFile.state == iState; }));
}

namespace project_upgrade {

auto projectFormat() -> const core::DocumentFormat& { return g_projectFormat; }

auto describe(const UpgradeError iError) -> std::string_view {
	switch (iError) {
		case UpgradeError::NoProject:
			return "the folder holds no owl_project.yml";
		case UpgradeError::Blocked:
			return "files of the project were written by a newer Owl, open it with that version";
		case UpgradeError::BackupFailed:
			return "the backup copy cannot be written next to the project";
		case UpgradeError::MigrationFailed:
			return "some files could not be migrated, see the log";
	}
	return "unknown error";
}

auto findFormat(const std::filesystem::path& iFile) -> const core::DocumentFormat* {
	const auto name = iFile.filename().string();
	for (const auto& [fileName, getter]: g_formatByName)
		if (name == fileName)
			return &getter();
	const auto extension = iFile.extension().string();
	for (const auto& [ext, getter]: g_formatByExtension)
		if (extension == ext)
			return &getter();
	return nullptr;
}

auto readFileVersion(const std::string_view iText) -> std::optional<uint32_t> {
	const std::string key = std::format("{}:", core::g_FormatVersionKey);
	size_t start = 0;
	while (start < iText.size()) {
		const size_t end = std::min(iText.find('\n', start), iText.size());
		if (const auto line = iText.substr(start, end - start); line.starts_with(key)) {
			auto value = line.substr(key.size());
			while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) value.remove_prefix(1);
			while (!value.empty() && (value.back() == ' ' || value.back() == '\r' || value.back() == '\t'))
				value.remove_suffix(1);
			uint32_t version = 0;
			const auto [ptr, ec] = std::from_chars(value.data(), value.data() + value.size(), version);
			if (ec != std::errc{} || ptr != value.data() + value.size() || version == 0)
				return std::nullopt;
			return version;
		}
		start = end + 1;
	}
	return core::g_UnversionedFormat;
}

auto withEngineVersion(const std::string_view iText, const std::string_view iVersion) -> std::optional<std::string> {
	std::vector<std::string_view> lines;
	for (size_t start = 0; start < iText.size();) {
		const size_t end = std::min(iText.find('\n', start), iText.size());
		lines.push_back(iText.substr(start, end - start));
		start = end + 1;
	}
	const auto trimmed = [](std::string_view iLine) -> std::string_view {
		while (!iLine.empty() && (iLine.back() == '\r' || iLine.back() == ' ')) iLine.remove_suffix(1);
		return iLine;
	};
	const auto map = std::ranges::find_if(
			lines, [&](const std::string_view iLine) -> bool { return trimmed(iLine) == "OwlProject:"; });
	if (map == lines.end())
		return std::nullopt;
	const auto first = std::next(map);
	const auto last = std::find_if(first, lines.end(), [](const std::string_view iLine) -> bool {
		return !iLine.empty() && iLine.front() != ' ' && iLine.front() != '\t' && iLine.front() != '#';
	});
	std::string indent{"  "};
	if (first != last && !first->empty())
		indent = std::string{first->substr(0, first->find_first_not_of(" \t"))};
	const std::string line = std::format("{}engineVersion: {}", indent, iVersion);
	const std::string key = indent + "engineVersion:";
	std::string out;
	bool replaced = false;
	for (auto it = lines.begin(); it != lines.end(); ++it) {
		if (it >= first && it < last && it->starts_with(key)) {
			out += line;
			replaced = true;
		} else {
			out += *it;
		}
		if (std::next(it) != lines.end() || iText.ends_with('\n'))
			out += '\n';
		if (it == map && !replaced && std::ranges::none_of(first, last, [&](const std::string_view iLine) -> bool {
				return iLine.starts_with(key);
			}))
			out += line + '\n';
	}
	return out;
}

auto needsScan(const std::string_view iRecordedEngineVersion) -> bool {
	return iRecordedEngineVersion != getVersionString();
}

auto scan(const std::filesystem::path& iProjectDirectory, const std::string_view iRecordedEngineVersion)
		-> UpgradePlan {
	UpgradePlan plan{.projectDirectory = iProjectDirectory,
					 .recordedEngineVersion = std::string{iRecordedEngineVersion},
					 .files = {},
					 .scannedFiles = 0};
	std::error_code error;
	auto it = std::filesystem::recursive_directory_iterator(
			iProjectDirectory, std::filesystem::directory_options::skip_permission_denied, error);
	for (const auto end = std::filesystem::recursive_directory_iterator{}; !error && it != end; it.increment(error)) {
		const auto& entry = *it;
		if (isHidden(entry.path())) {
			if (entry.is_directory(error))
				it.disable_recursion_pending();
			continue;
		}
		if (!entry.is_regular_file(error))
			continue;
		const auto* format = findFormat(entry.path());
		if (format == nullptr)
			continue;
		++plan.scannedFiles;
		if (auto file = classify(entry.path(), iProjectDirectory, *format); file)
			plan.files.push_back(std::move(*file));
	}
	if (error)
		OWL_WARN("Upgrade: Scan of '{}' stopped: {}.", iProjectDirectory.string(), error.message())
	std::ranges::sort(plan.files, {}, &UpgradeFile::path);
	return plan;
}

auto backup(const std::filesystem::path& iProjectDirectory, const std::string_view iVersionTag)
		-> expected<std::filesystem::path, UpgradeError> {
	const auto folder = iProjectDirectory.filename().empty() ? iProjectDirectory.parent_path().filename()
															 : iProjectDirectory.filename();
	const auto stamp =
			std::format("{:%Y%m%d-%H%M%S}", std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now()));
	auto copy = iProjectDirectory.parent_path() /
				std::format("{}_backup_{}_{}", folder.string(), iVersionTag.empty() ? "unknown" : iVersionTag, stamp);
	std::error_code error;
	if (exists(copy, error)) {
		OWL_ERROR("Upgrade: The backup folder '{}' already exists.", copy.string())
		return unexpected{UpgradeError::BackupFailed};
	}
	std::filesystem::copy(iProjectDirectory, copy, std::filesystem::copy_options::recursive, error);
	if (error) {
		OWL_ERROR("Upgrade: Cannot copy '{}' to '{}': {}.", iProjectDirectory.string(), copy.string(), error.message())
		return unexpected{UpgradeError::BackupFailed};
	}
	OWL_INFO("Upgrade: Project backed up to '{}'.", copy.string())
	return copy;
}

auto apply(const UpgradePlan& iPlan, const bool iBackup) -> expected<UpgradeReport, UpgradeError> {
	if (!exists(iPlan.projectDirectory / g_projectFile)) {
		OWL_ERROR("Upgrade: No '{}' in '{}'.", g_projectFile, iPlan.projectDirectory.string())
		return unexpected{UpgradeError::NoProject};
	}
	if (iPlan.isBlocked()) {
		OWL_ERROR("Upgrade: {} file(s) of '{}' were written by a newer Owl, nothing migrated.",
				  iPlan.countOf(UpgradeState::Newer), iPlan.projectDirectory.string())
		return unexpected{UpgradeError::Blocked};
	}
	UpgradeReport report;
	if (iBackup && iPlan.hasWork()) {
		const auto archive = backup(iPlan.projectDirectory, iPlan.recordedEngineVersion);
		if (!archive)
			return unexpected{archive.error()};
		report.backup = *archive;
	}
	for (const auto& file: iPlan.files) {
		if (file.state != UpgradeState::Older)
			continue;
		const auto path = iPlan.projectDirectory / file.path;
		const auto* format = findFormat(path);
		if (format != nullptr && migrate(path, *format))
			++report.migrated;
		else
			++report.failed;
	}
	if (report.failed == 0 && !recordEngineVersion(iPlan.projectDirectory))
		++report.failed;
	OWL_INFO("Upgrade: {} file(s) of '{}' migrated, {} failed.", report.migrated, iPlan.projectDirectory.string(),
			 report.failed)
	if (report.failed > 0)
		return unexpected{UpgradeError::MigrationFailed};
	return report;
}

}// namespace project_upgrade

}// namespace owl::nest
