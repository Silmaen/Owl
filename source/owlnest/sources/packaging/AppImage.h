/**
 * @file AppImage.h
 * @author Silmaen
 * @date 28/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <filesystem>
#include <string>

namespace owl::nest::packaging {

/// File name of the AppImage runtime inside a Linux runner folder or archive.
constexpr const char* g_appImageRuntimeName = "OwlAppImageRuntime";

/**
 * @brief
 *  What an AppImage is made from.
 */
struct AppImageSettings {
	/// Display name of the game.
	std::string name;
	/// One-line description of the game, for the desktop entry.
	std::string description;
	/// Architecture named in the desktop entry and the file name (`x86_64`, `aarch64`).
	std::string architecture;
	/// PNG icon of the game, empty for none.
	std::filesystem::path icon;
	/// The `OwlAppImageRuntime` of the target.
	std::filesystem::path runtime;
};

/**
 * @brief
 *  Write the AppImage of an exported Linux game: the runtime of Owl followed by a SquashFS image holding the game
 *  folder, its `AppRun`, its desktop entry and its icon.
 *
 *  Type 2 AppImage (the bytes `A`, `I`, 2 in the ELF header, the image at the end of the ELF): `--appimage-offset` and
 *  `--appimage-extract` work, and the game starts without FUSE, from a copy unpacked in the user cache.
 * @param[in] iGameDir The exported game folder.
 * @param[in] iSettings What the AppImage is made from.
 * @param[in] iOutput The `.AppImage` file to write.
 * @return True on success.
 */
[[nodiscard]] auto writeAppImage(const std::filesystem::path& iGameDir, const AppImageSettings& iSettings,
								 const std::filesystem::path& iOutput) -> bool;

}// namespace owl::nest::packaging
