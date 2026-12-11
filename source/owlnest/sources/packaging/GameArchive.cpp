/**
 * @file GameArchive.cpp
 * @author Silmaen
 * @date 27/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "GameArchive.h"

#include "AppImage.h"
#include "TarGz.h"
#include "Zip.h"

#include <core/Log.h>

#include <core/YamlEmitter.h>

#include <filesystem>
#include <format>
#include <string>
#include <system_error>

namespace owl::nest::packaging {

namespace {

using data::assets::pack::ExportTarget;

// What the exported folder says of the game: its name, icon and description.
struct GameFacts {
	std::string name;
	std::string description;
	std::filesystem::path icon;
};

auto readGameFacts(const std::filesystem::path& iGameDir) -> GameFacts {
	GameFacts facts;
	facts.name = iGameDir.filename().string();
	try {
		const auto runnerDocument = core::YamlDocument::fromFile((iGameDir / "runner.yml"));
		const auto runner = runnerDocument->getRoot();
		if (const auto config = runner["RunnerConfig"]; config) {
			if (const auto name = config["GameName"]; name)
				facts.name = name.as<std::string>();
			if (const auto icon = config["Icon"]; icon)
				facts.icon = iGameDir / icon.as<std::string>();
		}
		const auto infoDocument = core::YamlDocument::fromFile((iGameDir / "game_info.yml"));
		const auto info = infoDocument->getRoot();
		if (const auto description = info["GameInfo"]["Description"]; description)
			facts.description = description.as<std::string>();
	} catch (const core::YamlError& error) {
		OWL_CORE_WARN("GameArchive: Cannot read the description of '{}': {}.", iGameDir.string(), error.what())
	}
	return facts;
}

// Path of an output file beside the game folder.
auto besideTheGame(const std::filesystem::path& iGameDir, const std::string& iSuffix) -> std::filesystem::path {
	auto path = iGameDir;
	path += iSuffix;
	return path;
}

}// namespace

auto archiveExportedGame(const ExportTarget iTarget, const std::filesystem::path& iGameDir,
						 const std::filesystem::path& iRunnerDir) -> ArchiveResult {
	ArchiveResult result;
	const auto target = data::assets::pack::resolveExportTarget(iTarget);
	if (target == ExportTarget::WindowsX64) {
		const auto archive = besideTheGame(iGameDir, ".zip");
		if (writeZip(iGameDir, archive))
			result.files.emplace_back(archive);
		else
			result.warnings.emplace_back("The zip archive could not be written");
		return result;
	}
	if (target != ExportTarget::LinuxX64 && target != ExportTarget::LinuxArm64)
		return result;

	const auto archive = besideTheGame(iGameDir, ".tar.gz");
	if (writeTarGz(iGameDir, archive))
		result.files.emplace_back(archive);
	else
		result.warnings.emplace_back("The portable archive could not be written");

	const auto runtime = iRunnerDir / g_appImageRuntimeName;
	if (!std::filesystem::is_regular_file(runtime)) {
		OWL_CORE_WARN("GameArchive: No AppImage, the runner folder '{}' has no '{}'.", iRunnerDir.string(),
					  g_appImageRuntimeName)
		result.warnings.emplace_back("No AppImage: this runner has no AppImage runtime");
		return result;
	}
	const auto facts = readGameFacts(iGameDir);
	const AppImageSettings settings{.name = facts.name,
									.description = facts.description,
									.architecture = target == ExportTarget::LinuxX64 ? "x86_64" : "aarch64",
									.icon = facts.icon,
									.runtime = runtime};
	const auto appImage = besideTheGame(iGameDir, std::format("-{}.AppImage", settings.architecture));
	if (writeAppImage(iGameDir, settings, appImage))
		result.files.emplace_back(appImage);
	else
		result.warnings.emplace_back("The AppImage could not be written");
	for (const auto& file: result.files) {
		std::error_code ec;
		OWL_CORE_INFO("GameArchive: Wrote '{}' ({} bytes).", file.filename().string(),
					  std::filesystem::file_size(file, ec))
	}
	return result;
}

}// namespace owl::nest::packaging
