/**
 * @file AssetScanner.h
 * @author Silmaen
 * @date 09/03/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "PackFormat.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

/**
 * @brief
 *  Packing namespace.
 */
namespace owl::data::assets::pack {
/**
 * @brief
 *  Describes an asset reference that is found in a scene.
 */
struct AssetReference {
	/// Relative path for the pack entry.
	std::string packPath;
	/// Absolute path on disk.
	std::filesystem::path diskPath;
	/// The asset type.
	AssetType assetType = AssetType::Other;
};

/**
 * @brief
 *  Scans scene files to discover all referenced assets.
 */
class OWL_API AssetScanner final {
public:
	/**
	 * @brief
	 *  Scan a single scene file and return all referenced assets.
	 * @param[in] iSceneFile Absolute path to the scene file.
	 * @param[out] oWarnings Optional output filled with messages for unresolvable references.
	 * @return All discovered asset references: the scene itself, the engine shaders and the default font included.
	 */
	[[nodiscard]] static auto scanScene(const std::filesystem::path& iSceneFile,
										std::vector<std::string>* oWarnings = nullptr) -> std::vector<AssetReference>;

	/**
	 * @brief
	 *  Scan all scenes reachable from a project's first scene.
	 * @param[in] iProjectDir The project root directory.
	 * @param[in] iFirstScene Relative path to the first scene.
	 * @param[out] oWarnings Optional output filled with messages for unresolvable references.
	 * @param[in] iDefaultHud Relative path to the project's default HUD (scenes naming their own are followed anyway).
	 * @param[in] iDefaultHudTheme Relative path to the project's default HUD theme.
	 * @param[in] iModScreen Scene of the mod screen, packed with what it references; none when empty.
	 * @return Deduplicated list of all assets across all reachable scenes.
	 */
	[[nodiscard]] static auto scanProject(const std::filesystem::path& iProjectDir, const std::string& iFirstScene,
										  std::vector<std::string>* oWarnings = nullptr,
										  const std::string& iDefaultHud = {}, const std::string& iDefaultHudTheme = {},
										  const std::string& iModScreen = {}) -> std::vector<AssetReference>;

	/**
	 * @brief
	 *  Add the files of the project asset folders that match patterns, with what they reference: the assets a game
	 *  loads by a computed name (`extraAssets` of the project export settings).
	 * @param[in] iPatterns Patterns of paths relative to an asset folder (`matchesGlob`).
	 * @param[in,out] ioAssets The assets, the files found and their references appended once.
	 * @param[out] oWarnings Optional output filled with patterns that match nothing and unresolvable references.
	 */
	static void scanExtraAssets(const std::vector<std::string>& iPatterns, std::vector<AssetReference>& ioAssets,
								std::vector<std::string>* oWarnings = nullptr);

	/**
	 * @brief
	 *  Whether a path matches a pattern: `*` any run of characters but `/`, `**` any run of folders, `?` one character.
	 * @param[in] iPattern The pattern, such as `prefabs/` then `**` for every prefab.
	 * @param[in] iPath The path, with `/` separators.
	 * @return True when the path matches.
	 */
	[[nodiscard]] static auto matchesGlob(std::string_view iPattern, std::string_view iPath) -> bool;
};

}// namespace owl::data::assets::pack
