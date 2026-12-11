/**
 * @file GameArchive.h
 * @author Silmaen
 * @date 27/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <data/assets/pack/GameExporter.h>

#include <filesystem>
#include <string>
#include <vector>

namespace owl::nest::packaging {

/**
 * @brief
 *  The distributable files an exported game gave.
 */
struct ArchiveResult {
	/// The files written beside the game folder.
	std::vector<std::filesystem::path> files;
	/// What could not be written, for the export report.
	std::vector<std::string> warnings;
};

/**
 * @brief
 *  Pack an exported game folder into the distributable files of its target, beside the folder.
 *
 *  A desktop Linux game becomes a portable `<game>.tar.gz` and an `<game>-<arch>.AppImage`; the AppImage needs the
 *  `OwlAppImageRuntime` of the target in the runner folder. A Windows game becomes a `<game>.zip`, from any host. The
 *  other targets give nothing (an Android `.apk` is written apart, the Web game is its folder). Shared by Owl Nest *Pack Game* and
 *  `OwlNest --export`, so both ship the same files.
 * @param[in] iTarget The export target (`Host` resolved to the running platform).
 * @param[in] iGameDir The exported game folder.
 * @param[in] iRunnerDir The runner folder of the export, where the AppImage runtime is.
 * @return The files written and the warnings.
 */
[[nodiscard]] auto archiveExportedGame(data::assets::pack::ExportTarget iTarget, const std::filesystem::path& iGameDir,
									   const std::filesystem::path& iRunnerDir) -> ArchiveResult;

}// namespace owl::nest::packaging
