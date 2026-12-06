/**
 * @file GltfModel.h
 * @author Silmaen
 * @date 05/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <tiny_gltf_v3.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace owl::data::geometry::gltf {

/// A parsed glTF file (TinyGLTF v3 C model), its memory freed with it.
using Model = tinygltf3::Model;

/**
 * @brief
 *  View an array of the C model as a span.
 * @tparam T Element type.
 * @param[in] iData First element, null for an empty array.
 * @param[in] iCount Number of elements.
 * @return The elements.
 */
template<typename T>
[[nodiscard]] auto items(const T* iData, const uint64_t iCount) -> std::span<const T> {
	if (iData == nullptr)
		return {};
	return {iData, static_cast<size_t>(iCount)};
}

/**
 * @brief
 *  View a string of the C model.
 * @param[in] iString The string.
 * @return Its characters, empty when absent.
 */
[[nodiscard]] inline auto text(const tg3_str& iString) -> std::string_view {
	if (iString.data == nullptr)
		return {};
	return {iString.data, iString.len};
}

/**
 * @brief
 *  Get the accessor of a primitive attribute.
 * @param[in] iPrimitive The primitive.
 * @param[in] iName Name of the attribute (`POSITION`, `TEXCOORD_0`, ...).
 * @return Index of its accessor, -1 when the primitive has none.
 */
[[nodiscard]] inline auto attribute(const tg3_primitive& iPrimitive, const std::string_view iName) -> int32_t {
	for (const auto& pair: items(iPrimitive.attributes, iPrimitive.attributes_count)) {
		if (text(pair.key) == iName)
			return pair.value;
	}
	return -1;
}

/**
 * @brief
 *  Get an extension of an object.
 * @param[in] iExtensions Extras and extensions of the object.
 * @param[in] iName Name of the extension.
 * @return Its value, null when the object does not use it.
 */
[[nodiscard]] inline auto extension(const tg3_extras_ext& iExtensions, const std::string_view iName)
		-> const tg3_value* {
	for (const auto& entry: items(iExtensions.extensions, iExtensions.extensions_count)) {
		if (text(entry.name) == iName)
			return &entry.value;
	}
	return nullptr;
}

/**
 * @brief
 *  Get a member of a JSON object value.
 * @param[in] iObject The object.
 * @param[in] iKey Key of the member.
 * @return Its value, null when absent or when the value is no object.
 */
[[nodiscard]] inline auto member(const tg3_value& iObject, const std::string_view iKey) -> const tg3_value* {
	if (iObject.type != TG3_VALUE_OBJECT)
		return nullptr;
	for (const auto& pair: items(iObject.object_data, iObject.object_count)) {
		if (text(pair.key) == iKey)
			return &pair.value;
	}
	return nullptr;
}

/**
 * @brief
 *  Read a JSON number value.
 * @param[in] iValue The value, may be null.
 * @return The number, nothing for an absent or non-numeric value.
 */
[[nodiscard]] inline auto number(const tg3_value* iValue) -> std::optional<double> {
	if (iValue == nullptr)
		return std::nullopt;
	if (iValue->type == TG3_VALUE_REAL)
		return iValue->real_val;
	if (iValue->type == TG3_VALUE_INT)
		return static_cast<double>(iValue->int_val);
	return std::nullopt;
}

}// namespace owl::data::geometry::gltf
