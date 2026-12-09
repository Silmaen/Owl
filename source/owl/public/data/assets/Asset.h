/**
 * @file Asset.h
 * @author Silmaen
 * @date 1/9/25
 * Copyright (c) 2025 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"

#include <filesystem>
#include <vector>

/**
 * @namespace owl::data
 * @brief
 *  Namespace for data management.
 */
namespace owl::data::assets {
/**
 * @brief
 *  Concept to ensure DataType meets specific requirements.
 *
 * This concept checks that the DataType has an internal class `Specification` and a static function that gives the
 * possible file extensions. The library creates the assets through the factories it is given, else through the static
 * `create` functions of the type (from a path and from a specification).
 */
template<typename DataType>
concept assetDataType = requires {
	// Check for existence of internal class Specification.
	typename DataType::Specification;

	// check existence of a static function that gives the possible file extensions.
	{ DataType::extension() } -> std::same_as<std::vector<std::string>>;
};

/**
 * @brief
 *  Class for managing the assets.
 * @tparam DataType the underlying data structure.
 */
template<assetDataType DataType>
class Asset final {
public:
	Asset() = delete;

	~Asset() = default;

	Asset(const Asset&) = default;

	Asset(Asset&&) = default;

	/**
	 * @brief
	 *  Default copy affectation operator.
	 * @return A reference to this object.
	 */
	auto operator=(const Asset&) -> Asset& = default;

	/**
	 * @brief
	 *  Default move affectation operator.
	 * @return A reference to this object.
	 */
	auto operator=(Asset&&) -> Asset& = default;

	/**
	 * @brief
	 *  Default constructor.
	 * @param[in] iData The internal data.
	 */
	explicit Asset(const shared<DataType>& iData) : m_asset{iData} {}

	/**
	 * @brief
	 *  Access to the data.
	 * @return The data;
	 */
	[[nodiscard]] auto get() const -> const shared<DataType>& { return m_asset; }

	/**
	 * @brief
	 *  Get the list of supported file extensions for this asset type.
	 * @return List of extensions.
	 */
	static auto extensions() -> std::vector<std::string> { return DataType::extension(); }

private:
	/// the real asset data;
	shared<DataType> m_asset;
};

}// namespace owl::data::assets
