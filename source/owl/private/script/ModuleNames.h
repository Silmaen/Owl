/**
 * @file ModuleNames.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <regex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

/**
 * @brief
 *  Names of the Lua modules (`require("scripts.game.towers")`, `jobs.start("scripts.game.plan")`) and their files.
 */
namespace owl::script {

/// Longest module name.
inline constexpr size_t g_MaxModuleName = 128;

/**
 * @brief
 *  Whether a text is a module name: words of letters, digits and underscores joined by dots.
 * @param[in] iName The text.
 * @return True for a module name.
 */
[[nodiscard]] inline auto isModuleName(const std::string_view iName) -> bool {
	if (iName.empty() || iName.size() > g_MaxModuleName)
		return false;
	bool afterDot = true;
	for (const char character: iName) {
		if (character == '.') {
			if (afterDot)
				return false;
			afterDot = true;
			continue;
		}
		if (std::isalnum(static_cast<unsigned char>(character)) == 0 && character != '_')
			return false;
		afterDot = false;
	}
	return !afterDot;
}

/**
 * @brief
 *  File of a module, relative to the project.
 * @param[in] iName The module name (`scripts.game.towers`).
 * @return The path (`scripts/game/towers.lua`).
 */
[[nodiscard]] inline auto getModuleFile(const std::string_view iName) -> std::string {
	std::string path{iName};
	std::ranges::replace(path, '.', '/');
	return path + ".lua";
}

/**
 * @brief
 *  The modules a source names as text in a `require` or a `jobs.start`; a name the script computes is not seen.
 * @param[in] iSource The Lua source.
 * @return The module names, in order, repeats included.
 */
[[nodiscard]] inline auto findModuleNames(const std::string& iSource) -> std::vector<std::string> {
	static const std::regex pattern(R"(\b(?:require|jobs\s*\.\s*start)\s*\(?\s*["']([A-Za-z0-9_.]+)["'])");
	std::vector<std::string> names;
	for (auto it = std::sregex_iterator(iSource.begin(), iSource.end(), pattern); it != std::sregex_iterator(); ++it)
		if (auto name = (*it)[1].str(); isModuleName(name))
			names.push_back(std::move(name));
	return names;
}

}// namespace owl::script
