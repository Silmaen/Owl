/**
 * @file AppImage.cpp
 * @author Silmaen
 * @date 28/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "AppImage.h"

#include "SquashFs.h"

#include <core/Core.h>
#include <core/Log.h>
#include <data/assets/pack/GameExporter.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace owl::nest::packaging {

namespace {

// Folder of the game in the image.
constexpr std::string_view g_gameFolder = "game";
// The `AI\x02` bytes that mark a type 2 AppImage, in the padding of the ELF identification.
constexpr size_t g_magicOffset = 8;

constexpr std::string_view g_appRun = "#!/bin/sh\n"
									  "HERE=\"$(dirname \"$(readlink -f \"$0\")\")\"\n"
									  "exec \"$HERE/game/launch.sh\" \"$@\"\n";

auto makeDesktopEntry(const AppImageSettings& iSettings, const std::string& iId, const bool iHasIcon) -> std::string {
	std::string text = "[Desktop Entry]\nType=Application\n";
	text += std::format("Name={}\n", iSettings.name);
	if (!iSettings.description.empty())
		text += std::format("Comment={}\n", iSettings.description);
	text += "Exec=AppRun\nTerminal=false\nCategories=Game;\n";
	if (iHasIcon)
		text += std::format("Icon={}\n", iId);
	text += std::format("X-AppImage-Arch={}\n", iSettings.architecture);
	return text;
}

}// namespace

auto writeAppImage(const std::filesystem::path& iGameDir, const AppImageSettings& iSettings,
				   const std::filesystem::path& iOutput) -> bool {
	std::ifstream runtimeFile(iSettings.runtime, std::ios::binary);
	std::vector<char> runtime{std::istreambuf_iterator<char>(runtimeFile), std::istreambuf_iterator<char>()};
	if (runtime.size() < g_magicOffset + 3 || runtime[0] != '\x7f' || runtime[1] != 'E') {
		OWL_CORE_WARN("AppImage: '{}' is not an AppImage runtime.", iSettings.runtime.string())
		return false;
	}
	runtime[g_magicOffset] = 'A';
	runtime[g_magicOffset + 1] = 'I';
	runtime[g_magicOffset + 2] = 2;

	const auto id = data::assets::pack::GameExporter::sanitizeFilename(iSettings.name);
	const bool hasIcon = !iSettings.icon.empty() && std::filesystem::is_regular_file(iSettings.icon);
	SquashFsBuilder image;
	image.addText("AppRun", std::string{g_appRun}, true);
	image.addText(id + ".desktop", makeDesktopEntry(iSettings, id, hasIcon), false);
	if (hasIcon) {
		image.addFile(id + ".png", iSettings.icon, false);
		image.addLink(".DirIcon", id + ".png");
	}
	image.addFolder(std::string{g_gameFolder}, iGameDir);

	std::ofstream out(iOutput, std::ios::binary);
	out.write(runtime.data(), static_cast<std::streamsize>(runtime.size()));
	if (!out || !image.write(out)) {
		OWL_CORE_WARN("AppImage: Cannot write '{}'.", iOutput.string())
		return false;
	}
	out.close();
	std::error_code ec;
	std::filesystem::permissions(iOutput,
								 std::filesystem::perms::owner_exec | std::filesystem::perms::group_exec |
										 std::filesystem::perms::others_exec,
								 std::filesystem::perm_options::add, ec);
	return !out.fail();
}

}// namespace owl::nest::packaging
