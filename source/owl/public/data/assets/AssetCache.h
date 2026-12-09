/**
 * @file AssetCache.h
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "data/assets/AssetReference.h"

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace owl::data::assets {

/**
 * @brief
 *  The default way an `AssetCache` reads an asset: the static `T::load(path)` of the asset type.
 * @tparam T The asset type.
 */
template<typename T>
struct StaticLoad {
	/**
	 * @brief
	 *  Read one asset.
	 * @param[in] iPath The asset path.
	 * @return The asset, as an optional or an expected.
	 */
	static auto load(const std::filesystem::path& iPath) -> decltype(T::load(iPath)) { return T::load(iPath); }
};

/**
 * @brief
 *  A loader of an `AssetCache`: a static `load(path)` returning an optional or an expected of the asset.
 */
template<typename Loader, typename T>
concept isAssetLoader = requires(const std::filesystem::path& iPath) {
	{ static_cast<bool>(Loader::load(iPath)) };
	{ *Loader::load(iPath) } -> std::convertible_to<T>;
};

/**
 * @brief
 *  Cache of one asset type, shared by the scenes of an engine context: each asset is read once, keyed by its path in
 *  the asset registry (a GUID reference and its path give the same entry), until it is invalidated.
 *
 * A file that fails to load is cached as null, so a missing asset is not read again every frame. Thread-safe: the
 * scripts of several scenes may read at once.
 * @tparam T The asset type.
 * @tparam Loader How an asset is read (`T::load` by default).
 */
template<typename T, isAssetLoader<T> Loader = StaticLoad<T>>
class AssetCache {
public:
	AssetCache() = default;

	~AssetCache() = default;

	AssetCache(const AssetCache&) = delete;

	AssetCache(AssetCache&&) = delete;

	auto operator=(const AssetCache&) -> AssetCache& = delete;

	auto operator=(AssetCache&&) -> AssetCache& = delete;

	/**
	 * @brief
	 *  Get an asset, read on first use.
	 * @param[in] iAsset Asset path or GUID reference.
	 * @return The asset, or null when the reference is empty or the file failed to load.
	 */
	[[nodiscard]] auto get(const std::string_view iAsset) -> shared<const T> {
		if (iAsset.empty())
			return nullptr;
		std::string path = toAssetPath(iAsset);
		const std::scoped_lock<std::mutex> lock{m_mutex};
		if (const auto found = m_assets.find(path); found != m_assets.end())
			return found->second;
		++m_loadCount;
		shared<const T> asset;
		if (auto loaded = Loader::load(path); loaded)
			asset = mkShared<const T>(std::move(*loaded));
		m_assets.emplace(std::move(path), asset);
		return asset;
	}

	/**
	 * @brief
	 *  Replace the cached asset (an asset edited in memory).
	 * @param[in] iAsset Asset path or GUID reference.
	 * @param[in] iValue The asset to hand out from now on.
	 */
	void set(const std::string_view iAsset, shared<const T> iValue) {
		const std::scoped_lock<std::mutex> lock{m_mutex};
		m_assets.insert_or_assign(toAssetPath(iAsset), std::move(iValue));
	}

	/**
	 * @brief
	 *  Forget one asset: the next `get` reads its file again.
	 * @param[in] iAsset Asset path or GUID reference.
	 */
	void invalidate(const std::string_view iAsset) {
		const std::scoped_lock<std::mutex> lock{m_mutex};
		m_assets.erase(toAssetPath(iAsset));
	}

	/**
	 * @brief
	 *  Forget every asset.
	 */
	void clear() {
		const std::scoped_lock<std::mutex> lock{m_mutex};
		m_assets.clear();
	}

	/**
	 * @brief
	 *  Number of files read since the cache was created.
	 * @return The count.
	 */
	[[nodiscard]] auto getLoadCount() const -> uint64_t {
		const std::scoped_lock<std::mutex> lock{m_mutex};
		return m_loadCount;
	}

	/**
	 * @brief
	 *  Number of cached entries, failed loads included.
	 * @return The count.
	 */
	[[nodiscard]] auto size() const -> size_t {
		const std::scoped_lock<std::mutex> lock{m_mutex};
		return m_assets.size();
	}

private:
	/// Guards the entries and the count.
	mutable std::mutex m_mutex;
	/// Assets by registry path (null for a file that failed to load).
	std::unordered_map<std::string, shared<const T>> m_assets;
	/// Number of files read.
	uint64_t m_loadCount = 0;
};

}// namespace owl::data::assets
