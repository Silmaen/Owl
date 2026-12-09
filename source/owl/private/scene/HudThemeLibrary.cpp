/**
 * @file HudThemeLibrary.cpp
 * @author Silmaen
 * @date 01/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "scene/HudThemeLibrary.h"

#include <utility>

namespace owl::scene {

auto HudThemeLoader::load(const std::filesystem::path& iPath) -> expected<HudTheme, HudThemeError> {
	auto theme = HudTheme::load(iPath);
	if (!theme)
		OWL_CORE_WARN("HudThemeLibrary: Theme '{}' unusable, check the 'HudTheme' key or 'DefaultHudTheme'.",
					  iPath.string())
	return theme;
}

void HudThemeLibrary::set(const std::string_view iAsset, const HudTheme& iTheme) {
	auto theme = mkShared<HudTheme>(iTheme);
	theme->resolveFonts();
	AssetCache::set(iAsset, std::move(theme));
}

}// namespace owl::scene
