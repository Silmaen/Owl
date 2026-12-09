/**
 * @file AssetLibrary.h
 * @author Silmaen
 * @date 1/9/25
 * Copyright (c) 2025 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Log.h"
#include "data/assets/Asset.h"

#include "data/assets/AssetSearchPaths.h"

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

/**
 * @brief
 *  Concept that check existence of a conversion function from string to specification.
 */
template<typename T>
concept hasStringSpec = requires {
	{ T::stringToSpecification(std::declval<const std::string&>()) } -> std::same_as<typename T::Specification>;
};

/**
 * @brief
 *  Namespace for asset management.
 */
namespace owl::data::assets {
/**
 * @brief
 *  Class managing a library of assets.
 * @tparam DataType The underlying data type.
 */
template<assetDataType DataType>
class AssetLibrary final {
public:
	/// Asset type held by the library.
	using AssetType = Asset<DataType>;
	/// Creates an asset from its file.
	using FileFactory = std::function<shared<DataType>(const std::filesystem::path& iFile)>;
	/// Creates an asset from its specification.
	using SpecFactory = std::function<shared<DataType>(const typename DataType::Specification& iSpec)>;

	AssetLibrary() = default;

	/**
	 * @brief
	 *  A library creating its assets through factories (a back-end that the type alone does not know).
	 * @param[in] iFileFactory Creates an asset from its file.
	 * @param[in] iSpecFactory Creates an asset from its specification.
	 */
	AssetLibrary(FileFactory iFileFactory, SpecFactory iSpecFactory)
		: m_fileFactory{std::move(iFileFactory)}, m_specFactory{std::move(iSpecFactory)} {}

	~AssetLibrary() = default;

	AssetLibrary(const AssetLibrary&) = default;

	AssetLibrary(AssetLibrary&&) = default;

	/**
	 * @brief
	 *  Default copy affectation operator.
	 * @return A reference to this object.
	 */
	auto operator=(const AssetLibrary&) -> AssetLibrary& = default;

	/**
	 * @brief
	 *  Default move affectation operator.
	 * @return A reference to this object.
	 */
	auto operator=(AssetLibrary&&) -> AssetLibrary& = default;

	/**
	 * @brief
	 *  Add the asset to the library and name it.
	 * @param[in] iName Name of the asset.
	 * @param[in] iAsset The asset to add.
	 */
	void add(const std::string& iName, shared<DataType>& iAsset) { m_assets.emplace(iName, AssetType{iAsset}); }

	/**
	 * @brief
	 *  Load an asset from a file base on name.
	 * @param[in] iName Name of the asset.
	 * @return The asset.
	 */
	auto load(const std::string& iName) -> shared<DataType> {
		if (exists(iName)) {
			OWL_CORE_DEBUG("AssetLibrary: '{}' already loaded.", iName)
			return m_assets.at(iName).get();
		}
		shared<DataType> asset = nullptr;
		if (!DataType::extension().empty()) {
			auto assetFile = find(iName);
			if (!assetFile.has_value()) {
				OWL_CORE_WARN("AssetLibrary: '{}' not found in the asset folders.", iName)
				return nullptr;
			}
			asset = make(assetFile.value());
		} else if constexpr (hasStringSpec<DataType>) {
			asset = make(DataType::stringToSpecification(iName));
		}
		if (asset == nullptr) {
			OWL_CORE_WARN("AssetLibrary: Cannot load '{}'.", iName)
			return nullptr;
		}
		OWL_CORE_TRACE("AssetLibrary: '{}' added.", iName)
		add(iName, asset);
		return asset;
	}

	/**
	 * @brief
	 *  Load an asset from a file and name.
	 * @param[in] iName Name of the asset.
	 * @param[in] iFile File path to the asset.
	 * @return The asset.
	 */
	auto load(const std::string& iName, const std::filesystem::path& iFile) -> shared<DataType> {
		if (exists(iName)) {
			OWL_CORE_DEBUG("AssetLibrary: '{}' already loaded, '{}' not read.", iName, iFile.string())
			return m_assets.at(iName).get();
		}
		if (!DataType::extension().empty()) {
			if (!std::filesystem::exists(iFile)) {
				OWL_CORE_WARN("AssetLibrary: '{}' not loaded, file '{}' does not exist.", iName, iFile.string())
				return nullptr;
			}
		}
		auto asset = make(iFile);
		if (asset == nullptr) {
			OWL_CORE_WARN("AssetLibrary: Cannot load '{}' from '{}'.", iName, iFile.string())
			return nullptr;
		}
		OWL_CORE_TRACE("AssetLibrary: '{}' added.", iName)
		add(iName, asset);
		return asset;
	}

	/**
	 * @brief
	 *  Load an asset based on its internal specifications structure.
	 * @param[in] iName The name of the asset.
	 * @param[in] iSpec The specifications of the asset.
	 * @return The asset.
	 */
	auto load(const std::string& iName, const DataType::Specification& iSpec) -> shared<DataType> {
		if (exists(iName)) {
			OWL_CORE_DEBUG("AssetLibrary: '{}' already loaded.", iName)
			return m_assets[iName].get();
		}
		auto asset = make(iSpec);
		if (asset == nullptr) {
			OWL_CORE_WARN("AssetLibrary: Cannot load '{}' from its specification.", iName)
			return nullptr;
		}
		OWL_CORE_TRACE("AssetLibrary: '{}' added.", iName)
		add(iName, asset);
		return asset;
	}

	/**
	 * @brief
	 *  Access to the asset of the given name.
	 * @param[in] iName Name of the asset.
	 * @return Asset's pointer or nullptr if not exists.
	 */
	auto get(const std::string& iName) -> shared<DataType> {
		if (!exists(iName)) {
			OWL_CORE_ERROR("AssetLibrary: Asset '{}' not found in the library.", iName)
			return nullptr;
		}
		return m_assets.at(iName).get();
	}

	/**
	 * @brief
	 *  Verify if an asset exists.
	 * @param[in] iName Name of the asset.
	 * @return True if the asset exists.
	 */
	[[nodiscard]] auto exists(const std::string& iName) const -> bool { return m_assets.contains(iName); }

	/**
	 * @brief
	 *  Visit every loaded asset.
	 * @tparam Visitor Callable taking `(const std::string& name, const shared<DataType>& asset)`.
	 * @param[in] iVisitor Called once per asset, in no particular order.
	 */
	template<typename Visitor>
	void forEach(const Visitor& iVisitor) const {
		for (const auto& [name, asset]: m_assets) iVisitor(name, asset.get());
	}

	/**
	 * @brief
	 *  Forget the asset of the given name; holders keep their own reference, the library loads it again next time.
	 * @param[in] iName Name of the asset.
	 * @return True when the asset was in the library.
	 */
	auto remove(const std::string& iName) -> bool { return m_assets.erase(iName) > 0; }

	/**
	 * @brief
	 *  Forget every asset matching a predicate.
	 * @tparam Predicate Callable taking `(const std::string& name, const shared<DataType>& asset)`, returning bool.
	 * @param[in] iPredicate True for the assets to forget.
	 * @return The number of assets forgotten.
	 */
	template<typename Predicate>
	auto removeIf(const Predicate& iPredicate) -> size_t {
		return static_cast<size_t>(std::erase_if(m_assets, [&iPredicate](const auto& iEntry) -> bool {
			return iPredicate(iEntry.first, iEntry.second.get());
		}));
	}

	/**
	 * @brief
	 *  Forget every asset.
	 */
	void clear() { m_assets.clear(); }

	/**
	 * @brief
	 *  Get the number of assets in the library.
	 * @return The asset count.
	 */
	[[nodiscard]] auto size() const -> size_t { return m_assets.size(); }

	/**
	 * @brief
	 *  Get a lis of asset file found in the asset folders.
	 * @return The list of asset founds.
	 */
	[[nodiscard]] auto list() const -> std::vector<std::string> {
		if (AssetType::extensions().empty())
			return {};
		std::vector<std::string> result;
		std::vector<std::string> ext = AssetType::extensions();
		// get a list of directory to search.
		for (const auto& assetsPath: getAssetSearchPaths()) {
			if (!std::filesystem::exists(assetsPath))
				continue;
			for (const auto& entry: std::filesystem::recursive_directory_iterator(assetsPath)) {
				if (std::find(ext.begin(), ext.end(), entry.path().extension()) != ext.end()) {
					result.push_back(relative(entry.path(), assetsPath).string());
				}
			}
		}
		return result;
	}

	/**
	 * @brief
	 *  Find the file path of the given Asset name: the entry of the open pack, else a file of the asset folders.
	 * @param iName Name of the asset.
	 * @return Path to the file (relative pack entry or file on disk) or nullopt if not found.
	 */
	[[nodiscard]] static auto find(const std::string& iName) -> std::optional<std::filesystem::path> {
		if (AssetType::extensions().empty())
			return std::nullopt;
		const std::vector<std::string> ext = AssetType::extensions();
		if (auto packed = findPackedAsset(iName, ext); packed)
			return packed;
		// get a list of directory to search.
		const std::filesystem::path name(iName);
		const bool hasExtension = name.has_extension();
		for (const auto& assetsPath: getAssetSearchPaths()) {
			// check base folders
			{
				std::filesystem::path filePath = assetsPath / name;
				if (hasExtension) {
					if (std::filesystem::exists(filePath))
						return filePath;
				} else {
					for (const auto& e: ext) {
						std::filesystem::path filePathWithExt = filePath.string() + e;
						if (std::filesystem::exists(filePathWithExt))
							return filePathWithExt;
					}
				}
			}
			// Check sub-folders
			if (!std::filesystem::exists(assetsPath))
				continue;
			for (const auto& entry: std::filesystem::recursive_directory_iterator(assetsPath)) {
				if (!entry.is_directory())
					continue;
				std::filesystem::path filePath = entry.path() / name;
				if (hasExtension) {
					if (std::filesystem::exists(filePath))
						return filePath;
				} else {
					for (const auto& e: ext) {
						filePath.replace_extension(e);
						if (std::filesystem::exists(filePath))
							return filePath;
					}
				}
			}
		}
		return std::nullopt;
	}

private:
	/**
	 * @brief
	 *  Create an asset from its file.
	 * @param[in] iFile The file.
	 * @return The asset, null when it cannot be created.
	 */
	auto make(const std::filesystem::path& iFile) const -> shared<DataType> {
		if (m_fileFactory)
			return m_fileFactory(iFile);
		if constexpr (requires { DataType::create(iFile); })
			return DataType::create(iFile);
		else
			return nullptr;
	}

	/**
	 * @brief
	 *  Create an asset from its specification.
	 * @param[in] iSpec The specification.
	 * @return The asset, null when it cannot be created.
	 */
	auto make(const typename DataType::Specification& iSpec) const -> shared<DataType> {
		if (m_specFactory)
			return m_specFactory(iSpec);
		if constexpr (requires { DataType::create(iSpec); })
			return DataType::create(iSpec);
		else
			return nullptr;
	}

	/// Creates an asset from its file (the static `create` of the type when empty).
	FileFactory m_fileFactory;
	/// Creates an asset from its specification (the static `create` of the type when empty).
	SpecFactory m_specFactory;

	/// The list of assets.
	std::unordered_map<std::string, AssetType> m_assets;
};

}// namespace owl::data::assets
