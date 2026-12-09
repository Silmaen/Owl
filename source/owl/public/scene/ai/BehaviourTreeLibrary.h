/**
 * @file BehaviourTreeLibrary.h
 * @author Silmaen
 * @date 10/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "data/assets/AssetCache.h"
#include "scene/ai/BehaviourTree.h"

#include <filesystem>

namespace owl::scene::ai {

/**
 * @brief
 *  Reads a tree asset for the `BehaviourTreeLibrary` (`loadAsset`).
 */
struct TreeAssetLoader {
	/**
	 * @brief
	 *  Read one tree asset.
	 * @param[in] iPath The asset path.
	 * @return The tree or why it could not be read.
	 */
	static auto load(const std::filesystem::path& iPath) -> expected<BehaviourTree, TreeError> {
		return loadAsset(iPath);
	}
};

/**
 * @brief
 *  The behaviour trees of an engine context, each read once.
 */
class OWL_API BehaviourTreeLibrary final : public data::assets::AssetCache<BehaviourTree, TreeAssetLoader> {};

}// namespace owl::scene::ai
