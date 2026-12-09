/**
 * @file YamlEmitter.h
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "core/YamlNode.h"

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace owl::core {

/**
 * @brief
 *  Structure tokens streamed into a `YamlEmitter`.
 */
enum struct YamlToken : uint8_t {
	Key,///< The next scalar is a key of the current map.
	Value,///< The next scalar or container is the value of the pending key.
	BeginMap,///< Open a map.
	EndMap,///< Close the current map.
	BeginSeq,///< Open a sequence.
	EndSeq,///< Close the current sequence.
	Flow,///< The next map or sequence is written on one line (`[1, 2]`, `{a: 1}`).
	Literal,///< The next string is written as a block literal (`|`).
	DoubleQuoted,///< The next string is written between double quotes.
	Null,///< A null value (`~`).
};

/// Short names of the tokens: `emitter << yaml::Key << "name" << yaml::Value << 3`.
namespace yaml {
using enum YamlToken;
}// namespace yaml

/**
 * @brief
 *  Bytes streamed into a `YamlEmitter` as a base64 scalar tagged `!!binary`.
 */
struct YamlBinary {
	/// The bytes.
	std::span<const std::byte> bytes;
};

/**
 * @brief
 *  Encode bytes in base64 (the `!!binary` form).
 * @param[in] iBytes The bytes.
 * @return The base64 text.
 */
[[nodiscard]] OWL_API auto encodeBase64(std::span<const std::byte> iBytes) -> std::string;

/**
 * @brief
 *  Decode a base64 text (the `!!binary` form); spaces and line breaks are skipped.
 * @param[in] iText The base64 text.
 * @param[out] oBytes The decoded bytes.
 * @return False when the text is not base64.
 */
[[nodiscard]] OWL_API auto decodeBase64(std::string_view iText, std::string& oBytes) -> bool;

/**
 * @brief
 *  Editable view of a node of a `YamlDocument` (format migrations, edited documents).
 *
 * Reading goes through `view()` (or the shortcuts below). A lookup never creates a key: `getOrAdd` and `append`
 * do. The view stays valid while its node is not removed and its document lives.
 */
class OWL_API YamlRef final {
public:
	/**
	 * @brief
	 *  Default constructor: an undefined node.
	 */
	YamlRef() = default;

	/**
	 * @brief
	 *  Constructor.
	 * @param[in] iTree The tree.
	 * @param[in] iId The node id (`g_YamlNone` for an undefined node).
	 */
	YamlRef(YamlTree* iTree, const YamlId iId) noexcept : mp_tree{iTree}, m_id{iId} {}

	/**
	 * @brief
	 *  Read-only view of the node.
	 * @return The view.
	 */
	[[nodiscard]] auto view() const noexcept -> YamlNode { return {mp_tree, m_id}; }

	/**
	 * @brief
	 *  Read-only view of the node.
	 * @return The view.
	 */
	// NOLINTNEXTLINE(google-explicit-constructor): an editable node reads like a read-only one.
	[[nodiscard]] operator YamlNode() const noexcept { return view(); }

	/**
	 * @brief
	 *  Check that the node exists.
	 * @return True when the node is defined.
	 */
	[[nodiscard]] explicit operator bool() const noexcept { return isDefined(); }

	/**
	 * @brief
	 *  Check that the node exists.
	 * @return True when the node is defined.
	 */
	[[nodiscard]] auto isDefined() const noexcept -> bool { return view().isDefined(); }

	/**
	 * @brief
	 *  Check for a map.
	 * @return True when the node is a map.
	 */
	[[nodiscard]] auto isMap() const noexcept -> bool { return view().isMap(); }

	/**
	 * @brief
	 *  Check for a sequence.
	 * @return True when the node is a sequence.
	 */
	[[nodiscard]] auto isSequence() const noexcept -> bool { return view().isSequence(); }

	/**
	 * @brief
	 *  Check for a non-null scalar.
	 * @return True when the node holds a non-null scalar.
	 */
	[[nodiscard]] auto isScalar() const noexcept -> bool { return view().isScalar(); }

	/**
	 * @brief
	 *  Check for a null value.
	 * @return True when the node is defined and null.
	 */
	[[nodiscard]] auto isNull() const noexcept -> bool { return view().isNull(); }

	/**
	 * @brief
	 *  Number of children.
	 * @return The child count of a map or a sequence, 0 otherwise.
	 */
	[[nodiscard]] auto size() const noexcept -> size_t { return view().size(); }

	/**
	 * @brief
	 *  Convert the node into a value (`YamlNode::as`).
	 * @tparam T The value type.
	 * @return The value.
	 */
	template<typename T>
	[[nodiscard]] auto as() const -> T {
		return view().as<T>();
	}

	/**
	 * @brief
	 *  Convert the node into a value, with a fallback (`YamlNode::as`).
	 * @tparam T The value type.
	 * @param[in] iFallback Value returned when the node is undefined or cannot be converted.
	 * @return The value or the fallback.
	 */
	template<typename T>
	[[nodiscard]] auto as(const T& iFallback) const -> T {
		return view().as<T>(iFallback);
	}

	/**
	 * @brief
	 *  Look up a key of a map, never creating it.
	 * @param[in] iKey The key.
	 * @return The value, undefined when missing.
	 */
	[[nodiscard]] auto operator[](std::string_view iKey) const -> YamlRef;

	/**
	 * @brief
	 *  Access an element of a sequence.
	 * @param[in] iIndex The position.
	 * @return The element, undefined when out of range.
	 */
	[[nodiscard]] auto operator[](size_t iIndex) const -> YamlRef;

	/**
	 * @brief
	 *  Look up a key of a map, adding it (with a null value) when missing; a null node becomes a map.
	 * @param[in] iKey The key.
	 * @return The value.
	 * @throw YamlError When the node is a scalar or a sequence.
	 */
	[[nodiscard]] auto getOrAdd(std::string_view iKey) const -> YamlRef;

	/**
	 * @brief
	 *  Append a null element to a sequence; a null node becomes a sequence.
	 * @return The new element.
	 * @throw YamlError When the node is a scalar or a map.
	 */
	[[nodiscard]] auto append() const -> YamlRef;

	/**
	 * @brief
	 *  Remove a key of a map.
	 * @param[in] iKey The key.
	 * @return True when the key was there.
	 */
	// NOLINTNEXTLINE(modernize-use-nodiscard): removing a key that may be absent is a valid use.
	auto remove(std::string_view iKey) const -> bool;

	/**
	 * @brief
	 *  Turn the node into an empty map (its key is kept).
	 */
	void setMap() const;

	/**
	 * @brief
	 *  Turn the node into an empty sequence (its key is kept).
	 */
	void setSequence() const;

	/**
	 * @brief
	 *  Write the map or sequence on one line.
	 */
	void setFlow() const;

	/**
	 * @brief
	 *  Turn the node into a null value.
	 */
	void setNull() const;

	/**
	 * @brief
	 *  Replace the node by a copy of another one (its key is kept).
	 * @param[in] iSource The node to copy, from any document.
	 */
	void assign(const YamlNode& iSource) const;

	/**
	 * @brief
	 *  Replace the node by a scalar.
	 * @tparam T The value type (arithmetic or string).
	 * @param[in] iValue The value.
	 */
	template<typename T>
	void set(const T& iValue) const {
		if constexpr (std::same_as<T, bool>)
			setText(iValue ? "true" : "false", false);
		else if constexpr (std::integral<T> && std::is_signed_v<T>)
			setSigned(static_cast<int64_t>(iValue));
		else if constexpr (std::integral<T>)
			setUnsigned(static_cast<uint64_t>(iValue));
		else if constexpr (std::floating_point<T>)
			setDouble(static_cast<double>(iValue), std::same_as<T, float>);
		else
			setText(std::string_view{iValue}, true);
	}

	/**
	 * @brief
	 *  First child, read-only.
	 * @return The iterator.
	 */
	[[nodiscard]] auto begin() const noexcept -> YamlNode::Iterator { return view().begin(); }

	/**
	 * @brief
	 *  End of the children.
	 * @return The end iterator.
	 */
	[[nodiscard]] auto end() const noexcept -> YamlNode::Iterator { return view().end(); }

	/**
	 * @brief
	 *  Editable views of the children of a map or a sequence.
	 * @return The children, in order.
	 */
	[[nodiscard]] auto children() const -> std::vector<YamlRef>;

	/**
	 * @brief
	 *  Write the node as YAML text (`YamlNode::emit`).
	 * @return The text.
	 */
	[[nodiscard]] auto emit() const -> std::string { return view().emit(); }

private:
	/**
	 * @brief
	 *  Write a text scalar.
	 * @param[in] iText The text.
	 * @param[in] iString When true, a text that would read as null is quoted.
	 */
	void setText(std::string_view iText, bool iString) const;

	/**
	 * @brief
	 *  Write a signed integer.
	 * @param[in] iValue The value.
	 */
	void setSigned(int64_t iValue) const;

	/**
	 * @brief
	 *  Write an unsigned integer.
	 * @param[in] iValue The value.
	 */
	void setUnsigned(uint64_t iValue) const;

	/**
	 * @brief
	 *  Write a floating point value.
	 * @param[in] iValue The value.
	 * @param[in] iSingle Written with the shortest text that reads back the same `float`.
	 */
	void setDouble(double iValue, bool iSingle) const;

	/// The tree.
	YamlTree* mp_tree = nullptr;
	/// Node id in the tree.
	YamlId m_id = g_YamlNone;
};

/**
 * @brief
 *  Streaming YAML writer building a rapidyaml tree (no text until asked).
 *
 * Maps alternate keys and values; `yaml::Key` and `yaml::Value` make it explicit. In hashing mode
 * (`startHashing`) nothing is stored: the structure and the binary value of every scalar (bits of the floats, not
 * their text) feed a 64-bit hash.
 */
class OWL_API YamlEmitter final {
public:
	YamlEmitter(const YamlEmitter&) = delete;

	YamlEmitter(YamlEmitter&&) = delete;

	auto operator=(const YamlEmitter&) -> YamlEmitter& = delete;

	auto operator=(YamlEmitter&&) -> YamlEmitter& = delete;

	/**
	 * @brief
	 *  Default constructor.
	 */
	YamlEmitter();

	~YamlEmitter();

	/**
	 * @brief
	 *  Stream a structure token.
	 * @param[in] iToken The token.
	 * @return This emitter.
	 */
	auto operator<<(YamlToken iToken) -> YamlEmitter&;

	/**
	 * @brief
	 *  Stream a boolean (`true` / `false`).
	 * @param[in] iValue The value.
	 * @return This emitter.
	 */
	auto operator<<(bool iValue) -> YamlEmitter&;

	/**
	 * @brief
	 *  Stream a signed integer.
	 * @param[in] iValue The value.
	 * @return This emitter.
	 */
	auto operator<<(int64_t iValue) -> YamlEmitter&;

	/**
	 * @brief
	 *  Stream an unsigned integer.
	 * @param[in] iValue The value.
	 * @return This emitter.
	 */
	auto operator<<(uint64_t iValue) -> YamlEmitter&;

	/**
	 * @brief
	 *  Stream any other integer type.
	 * @tparam T The integer type.
	 * @param[in] iValue The value.
	 * @return This emitter.
	 */
	template<std::integral T>
		requires(!std::same_as<T, bool> && !std::same_as<T, int64_t> && !std::same_as<T, uint64_t>)
	auto operator<<(const T iValue) -> YamlEmitter& {
		if constexpr (std::is_signed_v<T>)
			return *this << static_cast<int64_t>(iValue);
		else
			return *this << static_cast<uint64_t>(iValue);
	}

	/**
	 * @brief
	 *  Stream a float, with the shortest text that reads back the same value.
	 * @param[in] iValue The value.
	 * @return This emitter.
	 */
	auto operator<<(float iValue) -> YamlEmitter&;

	/**
	 * @brief
	 *  Stream a double, with the shortest text that reads back the same value.
	 * @param[in] iValue The value.
	 * @return This emitter.
	 */
	auto operator<<(double iValue) -> YamlEmitter&;

	/**
	 * @brief
	 *  Stream a string (quoted when it would read as null or holds a line break).
	 * @param[in] iValue The value.
	 * @return This emitter.
	 */
	auto operator<<(std::string_view iValue) -> YamlEmitter&;

	/**
	 * @brief
	 *  Stream a string.
	 * @param[in] iValue The value.
	 * @return This emitter.
	 */
	auto operator<<(const std::string& iValue) -> YamlEmitter& { return *this << std::string_view{iValue}; }

	/**
	 * @brief
	 *  Stream a string.
	 * @param[in] iValue The value.
	 * @return This emitter.
	 */
	auto operator<<(const char* iValue) -> YamlEmitter& { return *this << std::string_view{iValue}; }

	/**
	 * @brief
	 *  Stream bytes as a base64 scalar tagged `!!binary`.
	 * @param[in] iValue The bytes.
	 * @return This emitter.
	 */
	auto operator<<(const YamlBinary& iValue) -> YamlEmitter&;

	/**
	 * @brief
	 *  Stream a copy of a node of a document (an undefined node writes null).
	 * @param[in] iNode The node.
	 * @return This emitter.
	 */
	auto operator<<(const YamlNode& iNode) -> YamlEmitter&;

	/**
	 * @brief
	 *  Stream a copy of a node of a document.
	 * @param[in] iNode The node.
	 * @return This emitter.
	 */
	auto operator<<(const YamlRef& iNode) -> YamlEmitter& { return *this << iNode.view(); }

	/**
	 * @brief
	 *  Switch to hashing: what is streamed from now on feeds `getHash()` instead of the tree.
	 */
	void startHashing() noexcept;

	/**
	 * @brief
	 *  The hash of what was streamed in hashing mode.
	 * @return The 64-bit FNV-1a hash.
	 */
	[[nodiscard]] auto getHash() const noexcept -> uint64_t { return m_hash; }

	/**
	 * @brief
	 *  The written document.
	 * @return The root of the tree (undefined when nothing was written).
	 */
	[[nodiscard]] auto getRoot() const noexcept -> YamlNode;

	/**
	 * @brief
	 *  Write the document as YAML text.
	 * @return The text, without a final line break; empty when nothing was written.
	 */
	[[nodiscard]] auto str() const -> std::string;

private:
	/// The tree and the open containers.
	struct State;

	/**
	 * @brief
	 *  Stream a scalar text.
	 * @param[in] iText The text.
	 * @param[in] iString True for a string (quoted when it would not read back as the same string).
	 */
	void scalar(std::string_view iText, bool iString);

	/**
	 * @brief
	 *  Hash bytes.
	 * @param[in] iBytes The bytes.
	 */
	void hash(std::span<const std::byte> iBytes) noexcept;

	/**
	 * @brief
	 *  Hash a tagged value.
	 * @param[in] iTag The value kind.
	 * @param[in] iBits The value bits.
	 */
	void hashValue(uint8_t iTag, uint64_t iBits) noexcept;

	/// The writing state.
	uniq<State> mp_state;
	/// Hashing mode.
	bool m_hashing = false;
	/// The hash state.
	uint64_t m_hash = 0xcbf29ce484222325ULL;
};

/**
 * @brief
 *  Stream a vector as a block sequence.
 * @tparam T The element type (anything the emitter streams).
 * @param[in,out] ioOut The emitter.
 * @param[in] iValues The elements.
 * @return The emitter.
 */
template<typename T>
auto operator<<(YamlEmitter& ioOut, const std::vector<T>& iValues) -> YamlEmitter& {
	ioOut << yaml::BeginSeq;
	for (const auto& value: iValues) ioOut << value;
	return ioOut << yaml::EndSeq;
}

}// namespace owl::core
