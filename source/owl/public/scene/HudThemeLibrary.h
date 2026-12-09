/**
 * @file HudThemeLibrary.h
 * @author Silmaen
 * @date 01/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "data/assets/AssetCache.h"
#include "scene/HudTheme.h"

#include <filesystem>
#include <string_view>

namespace owl::scene {

/**
 * @brief
 *  Reads a HUD theme for the `HudThemeLibrary`, reporting a theme that cannot be used.
 */
struct OWL_API HudThemeLoader {
	/**
	 * @brief
	 *  Read one theme.
	 * @param[in] iPath The asset path.
	 * @return The theme or why it could not be read.
	 */
	static auto load(const std::filesystem::path& iPath) -> expected<HudTheme, HudThemeError>;
};

/**
 * @brief
 *  The HUD themes of an engine context, each read once; an edited theme replaces the read one.
 */
class OWL_API HudThemeLibrary final : public data::assets::AssetCache<HudTheme, HudThemeLoader> {
public:
	using AssetCache::set;

	/**
	 * @brief
	 *  Replace a theme by an edited one, its fonts resolved.
	 * @param[in] iAsset Asset path or GUID reference of the theme.
	 * @param[in] iTheme The edited theme.
	 */
	void set(std::string_view iAsset, const HudTheme& iTheme);
};

}// namespace owl::scene
