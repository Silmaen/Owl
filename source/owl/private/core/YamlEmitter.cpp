/**
 * @file YamlEmitter.cpp
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "core/YamlEmitter.h"
#include "core/YamlTree.h"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace owl::core {

namespace {

constexpr std::string_view g_base64Alphabet{"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"};

auto toSubstr(const std::string_view iText) noexcept -> ryml::csubstr { return {iText.data(), iText.size()}; }

// A string reads back as itself only when it is not null-like, not empty and holds no line break.
auto needsQuotes(const std::string_view iText) noexcept -> bool {
	return iText.empty() || iText == "~" || iText == "null" || iText == "Null" || iText == "NULL" ||
		   iText.find_first_of("\n\r\t") != std::string_view::npos || iText.front() == ' ' || iText.back() == ' ';
}

// Holds the text of a number, without allocation.
class NumberText final {
public:
	explicit NumberText(const int64_t iValue) noexcept { finish(std::to_chars(m_data.data(), end(), iValue)); }

	explicit NumberText(const uint64_t iValue) noexcept { finish(std::to_chars(m_data.data(), end(), iValue)); }

	NumberText(const double iValue, const bool iSingle) noexcept {
		if (std::isnan(iValue)) {
			assign(".nan");
		} else if (std::isinf(iValue)) {
			assign(iValue < 0 ? "-.inf" : ".inf");
		} else if (iSingle) {
			finish(std::to_chars(m_data.data(), end(), static_cast<float>(iValue)));
		} else {
			finish(std::to_chars(m_data.data(), end(), iValue));
		}
	}

	[[nodiscard]] auto view() const noexcept -> std::string_view { return {m_data.data(), m_size}; }

private:
	auto end() noexcept -> char* { return m_data.data() + m_data.size(); }

	void finish(const std::to_chars_result iResult) noexcept {
		m_size = iResult.ec == std::errc{} ? static_cast<size_t>(iResult.ptr - m_data.data()) : 0;
	}

	void assign(const std::string_view iText) noexcept {
		iText.copy(m_data.data(), iText.size());
		m_size = iText.size();
	}

	std::array<char, 40> m_data{};
	size_t m_size = 0;
};

// The key a node is written with: none (root, sequence element), the one it has already, or a text to copy.
struct NodeKey {
	enum struct Kind : uint8_t { None, Own, Text } kind = Kind::None;
	std::string_view text;
};

// Room in the arena for some texts: no copy then moves the arena, so a key copied first stays valid.
void reserveText(ryml::Tree& ioTree, const size_t iSize) {
	if (ioTree.arena_slack() < iSize)
		ioTree.reserve_arena(std::max(ioTree.arena_capacity() * 2, ioTree.arena_size() + iSize));
}

auto keyOf(ryml::Tree& ioTree, const ryml::id_type iId, const NodeKey& iKey) -> ryml::csubstr {
	switch (iKey.kind) {
		case NodeKey::Kind::None:
			return {};
		case NodeKey::Kind::Own:
			return ioTree.key(iId);
		case NodeKey::Kind::Text:
			return {ioTree.copy_to_arena(toSubstr(iKey.text))};
	}
	return {};
}

// Prepare a node to take a new content: children and type gone (a value cannot become a container), key kept.
auto clearNode(ryml::Tree& ioTree, const ryml::id_type iId) -> NodeKey {
	ioTree.remove_children(iId);
	const bool hasKey = ioTree.has_key(iId);
	ioTree._set_flags(iId, hasKey ? ryml::type_bits{ryml::KEY} : ryml::type_bits{ryml::NOTYPE});
	return {.kind = hasKey ? NodeKey::Kind::Own : NodeKey::Kind::None, .text = {}};
}

void writeScalar(ryml::Tree& ioTree, const ryml::id_type iId, const NodeKey& iKey, const std::string_view iText,
				 const ryml::type_bits iStyle) {
	reserveText(ioTree, iKey.text.size() + iText.size());
	const auto val = ioTree.copy_to_arena(toSubstr(iText));
	if (iKey.kind == NodeKey::Kind::None)
		ioTree.to_val(iId, val, iStyle);
	else
		ioTree.to_keyval(iId, keyOf(ioTree, iId, iKey), val, iStyle);
}

void writeContainer(ryml::Tree& ioTree, const ryml::id_type iId, const NodeKey& iKey, const bool iMap,
					const ryml::type_bits iStyle) {
	reserveText(ioTree, iKey.text.size());
	if (iKey.kind == NodeKey::Kind::None)
		iMap ? ioTree.to_map(iId, iStyle) : ioTree.to_seq(iId, iStyle);
	else if (const auto key = keyOf(ioTree, iId, iKey); iMap)
		ioTree.to_map(iId, key, iStyle);
	else
		ioTree.to_seq(iId, key, iStyle);
}

auto stringStyle(const std::string_view iText) noexcept -> ryml::type_bits {
	return needsQuotes(iText) ? ryml::type_bits{ryml::VAL_DQUO} : ryml::type_bits{0};
}

auto toView(const ryml::csubstr iText) noexcept -> std::string_view { return {iText.str, iText.len}; }

// Copy one node without its children into the arena of `ioTree`: the source may die first.
void copyOne(ryml::Tree& ioTree, const ryml::id_type iId, const NodeKey& iKey, const ryml::Tree& iSource,
			 const ryml::id_type iSourceId) {
	const auto type = iSource.type(iSourceId);
	if (iSource.is_container(iSourceId)) {
		writeContainer(ioTree, iId, iKey, iSource.is_map(iSourceId),
					   static_cast<ryml::type_bits>(type & ryml::CONTAINER_STYLE));
		return;
	}
	if (!iSource.has_val(iSourceId) || iSource.val_is_null(iSourceId)) {
		writeScalar(ioTree, iId, iKey, "~", 0);
		return;
	}
	writeScalar(ioTree, iId, iKey, toView(iSource.val(iSourceId)),
				static_cast<ryml::type_bits>(type & ryml::VAL_STYLE));
	if (iSource.has_val_tag(iSourceId))
		ioTree.set_val_tag(iId, ioTree.copy_to_arena(iSource.val_tag(iSourceId)));
}

void copyNode(ryml::Tree& ioTree, const ryml::id_type iId, const NodeKey& iKey, const ryml::Tree* iSource,
			  const ryml::id_type iSourceId) {
	if (iSource == nullptr || iSourceId == ryml::NONE) {
		writeScalar(ioTree, iId, iKey, "~", 0);
		return;
	}
	copyOne(ioTree, iId, iKey, *iSource, iSourceId);
	std::vector<std::pair<ryml::id_type, ryml::id_type>> pending{{iId, iSourceId}};
	while (!pending.empty()) {
		const auto [target, source] = pending.back();
		pending.pop_back();
		if (!iSource->is_container(source))
			continue;
		const bool map = iSource->is_map(source);
		for (auto child = iSource->first_child(source); child != ryml::NONE; child = iSource->next_sibling(child)) {
			const auto copy = ioTree.append_child(target);
			const NodeKey key =
					map ? NodeKey{.kind = NodeKey::Kind::Text, .text = toView(iSource->key(child))} : NodeKey{};
			copyOne(ioTree, copy, key, *iSource, child);
			pending.emplace_back(copy, child);
		}
	}
}

[[noreturn]] void throwBadStream(const std::string_view iWhat) {
	throw YamlError(std::format("YAML: Emitter misuse, {}.", iWhat));
}

}// namespace

auto encodeBase64(const std::span<const std::byte> iBytes) -> std::string {
	std::string out;
	out.reserve((iBytes.size() + 2) / 3 * 4);
	size_t index = 0;
	for (; index + 2 < iBytes.size(); index += 3) {
		const auto triple = (std::to_integer<uint32_t>(iBytes[index]) << 16U) |
							(std::to_integer<uint32_t>(iBytes[index + 1]) << 8U) |
							std::to_integer<uint32_t>(iBytes[index + 2]);
		for (const uint32_t shift: {18U, 12U, 6U, 0U}) out.push_back(g_base64Alphabet[(triple >> shift) & 0x3FU]);
	}
	if (const size_t rest = iBytes.size() - index; rest > 0) {
		uint32_t triple = std::to_integer<uint32_t>(iBytes[index]) << 16U;
		if (rest == 2)
			triple |= std::to_integer<uint32_t>(iBytes[index + 1]) << 8U;
		out.push_back(g_base64Alphabet[(triple >> 18U) & 0x3FU]);
		out.push_back(g_base64Alphabet[(triple >> 12U) & 0x3FU]);
		out.push_back(rest == 2 ? g_base64Alphabet[(triple >> 6U) & 0x3FU] : '=');
		out.push_back('=');
	}
	return out;
}

auto decodeBase64(const std::string_view iText, std::string& oBytes) -> bool {
	oBytes.clear();
	oBytes.reserve(iText.size() / 4 * 3);
	uint32_t accumulator = 0;
	uint32_t bits = 0;
	bool padding = false;
	for (const char character: iText) {
		if (character == ' ' || character == '\n' || character == '\r' || character == '\t')
			continue;
		if (character == '=') {
			padding = true;
			continue;
		}
		const auto pos = g_base64Alphabet.find(character);
		if (pos == std::string_view::npos || padding)
			return false;
		accumulator = (accumulator << 6U) | static_cast<uint32_t>(pos);
		bits += 6;
		if (bits >= 8) {
			bits -= 8;
			oBytes.push_back(static_cast<char>((accumulator >> bits) & 0xFFU));
		}
	}
	return true;
}

auto YamlRef::operator[](const std::string_view iKey) const -> YamlRef {
	const auto found = view()[iKey];
	return found ? YamlRef{mp_tree, found.m_id} : YamlRef{};
}

auto YamlRef::operator[](const size_t iIndex) const -> YamlRef {
	const auto found = view()[iIndex];
	return found ? YamlRef{mp_tree, found.m_id} : YamlRef{};
}

auto YamlRef::getOrAdd(const std::string_view iKey) const -> YamlRef {
	if (!isDefined())
		throw YamlError(std::format("YAML: Cannot add '{}' to an undefined node.", iKey));
	if (isNull())
		setMap();
	if (!isMap())
		throw YamlError(std::format("YAML: Cannot add '{}' to a node that is not a map.", iKey));
	if (const auto found = (*this)[iKey]; found)
		return found;
	const auto child = mp_tree->append_child(m_id);
	writeScalar(*mp_tree, child, {.kind = NodeKey::Kind::Text, .text = iKey}, "~", 0);
	return {mp_tree, child};
}

auto YamlRef::append() const -> YamlRef {
	if (!isDefined())
		throw YamlError("YAML: Cannot append to an undefined node.");
	if (isNull())
		setSequence();
	if (!isSequence())
		throw YamlError("YAML: Cannot append to a node that is not a sequence.");
	const auto child = mp_tree->append_child(m_id);
	mp_tree->to_val(child, ryml::csubstr{"~"});
	return {mp_tree, child};
}

auto YamlRef::remove(const std::string_view iKey) const -> bool {
	const auto found = (*this)[iKey];
	if (!found)
		return false;
	mp_tree->remove(found.m_id);
	return true;
}

void YamlRef::setMap() const { writeContainer(*mp_tree, m_id, clearNode(*mp_tree, m_id), true, ryml::BLOCK); }

void YamlRef::setSequence() const { writeContainer(*mp_tree, m_id, clearNode(*mp_tree, m_id), false, ryml::BLOCK); }

void YamlRef::setFlow() const {
	if (mp_tree->is_container(m_id))
		mp_tree->set_container_style(m_id, static_cast<ryml::NodeType_e>(ryml::FLOW_SL | ryml::FLOW_SPC));
}

void YamlRef::setNull() const { writeScalar(*mp_tree, m_id, clearNode(*mp_tree, m_id), "~", 0); }

void YamlRef::assign(const YamlNode& iSource) const {
	if (iSource.mp_tree == mp_tree && iSource.m_id == m_id)
		return;
	// A copy from the same tree goes through a detached tree: the source may be a child of this node.
	if (iSource.mp_tree == mp_tree) {
		ryml::Tree copy{getYamlCallbacks()};
		copy.reserve(16);
		copyNode(copy, copy.root_id(), {}, iSource.mp_tree, iSource.m_id);
		copyNode(*mp_tree, m_id, clearNode(*mp_tree, m_id), &copy, copy.root_id());
		return;
	}
	copyNode(*mp_tree, m_id, clearNode(*mp_tree, m_id), iSource.mp_tree, iSource.m_id);
}

auto YamlRef::children() const -> std::vector<YamlRef> {
	std::vector<YamlRef> out;
	if (!isDefined() || !mp_tree->is_container(m_id))
		return out;
	out.reserve(mp_tree->num_children(m_id));
	for (auto child = mp_tree->first_child(m_id); child != ryml::NONE; child = mp_tree->next_sibling(child))
		out.emplace_back(mp_tree, child);
	return out;
}

void YamlRef::setText(const std::string_view iText, const bool iString) const {
	writeScalar(*mp_tree, m_id, clearNode(*mp_tree, m_id), iText, iString ? stringStyle(iText) : ryml::type_bits{0});
}

void YamlRef::setSigned(const int64_t iValue) const { setText(NumberText{iValue}.view(), false); }

void YamlRef::setUnsigned(const uint64_t iValue) const { setText(NumberText{iValue}.view(), false); }

void YamlRef::setDouble(const double iValue, const bool iSingle) const {
	setText(NumberText{iValue, iSingle}.view(), false);
}

struct YamlEmitter::State {
	enum struct Style : uint8_t {
		Auto,
		Literal,
		DoubleQuoted,
	};

	struct Frame {
		ryml::id_type id = ryml::NONE;
		bool map = false;
		bool hasKey = false;
		std::string key;
	};

	State() : tree{getYamlCallbacks()} {
		tree.reserve(64);
		tree.reserve_arena(1024);
		stack.reserve(16);
	}

	// The node of the next value (root, sequence element or map value), NONE when the next scalar is a key.
	auto nextValueNode() -> ryml::id_type {
		if (stack.empty()) {
			if (started)
				throwBadStream("a second root value");
			started = true;
			return tree.root_id();
		}
		const auto& frame = stack.back();
		if (frame.map && !frame.hasKey)
			return ryml::NONE;
		return tree.append_child(frame.id);
	}

	[[nodiscard]] auto inMap() const -> bool { return !stack.empty() && stack.back().map; }

	// The key of the next value: the pending key of the current map, none elsewhere (valid until the next key).
	auto takeKey() -> NodeKey {
		if (!inMap())
			return {};
		stack.back().hasKey = false;
		return {.kind = NodeKey::Kind::Text, .text = stack.back().key};
	}

	void scalar(const std::string_view iText, const bool iString) {
		const auto style = nextStyle;
		nextStyle = Style::Auto;
		nextFlow = false;
		const auto id = nextValueNode();
		if (id == ryml::NONE) {
			auto& frame = stack.back();
			frame.key.assign(iText);
			frame.hasKey = true;
			return;
		}
		ryml::type_bits bits = 0;
		if (style == Style::Literal)
			bits = ryml::VAL_LITERAL;
		else if (style == Style::DoubleQuoted)
			bits = ryml::VAL_DQUO;
		else if (iString)
			bits = stringStyle(iText);
		writeScalar(tree, id, takeKey(), iText, bits);
	}

	void open(const bool iMap) {
		const auto style = nextFlow ? ryml::type_bits{ryml::FLOW_SL | ryml::FLOW_SPC} : ryml::type_bits{ryml::BLOCK};
		nextFlow = false;
		nextStyle = Style::Auto;
		const auto id = nextValueNode();
		if (id == ryml::NONE)
			throwBadStream("a map or a sequence used as a key");
		writeContainer(tree, id, takeKey(), iMap, style);
		stack.push_back({.id = id, .map = iMap, .hasKey = false, .key = {}});
	}

	void close() {
		if (stack.empty())
			throwBadStream("a container closed twice");
		if (const auto& frame = stack.back(); frame.hasKey) {
			writeScalar(tree, tree.append_child(frame.id), {.kind = NodeKey::Kind::Text, .text = frame.key}, "~", 0);
		}
		stack.pop_back();
	}

	ryml::Tree tree;
	bool started = false;
	std::vector<Frame> stack;
	bool nextFlow = false;
	Style nextStyle = Style::Auto;
};

YamlEmitter::YamlEmitter() : mp_state{mkUniq<State>()} {}

YamlEmitter::~YamlEmitter() = default;

void YamlEmitter::scalar(const std::string_view iText, const bool iString) { mp_state->scalar(iText, iString); }

void YamlEmitter::hash(const std::span<const std::byte> iBytes) noexcept {
	for (const auto byte: iBytes) m_hash = (m_hash ^ std::to_integer<uint64_t>(byte)) * 0x100000001b3ULL;
}

void YamlEmitter::hashValue(const uint8_t iTag, const uint64_t iBits) noexcept {
	std::array<std::byte, 9> bytes{};
	bytes[0] = static_cast<std::byte>(iTag);
	for (size_t i = 0; i < 8; ++i) bytes[i + 1] = static_cast<std::byte>((iBits >> (8 * i)) & 0xFFU);
	hash(bytes);
}

auto YamlEmitter::operator<<(const YamlToken iToken) -> YamlEmitter& {
	if (m_hashing) {
		if (iToken == YamlToken::BeginMap || iToken == YamlToken::EndMap || iToken == YamlToken::BeginSeq ||
			iToken == YamlToken::EndSeq || iToken == YamlToken::Null)
			hashValue(static_cast<uint8_t>(iToken), 0);
		return *this;
	}
	switch (iToken) {
		case YamlToken::Key:
		case YamlToken::Value:
			break;
		case YamlToken::BeginMap:
			mp_state->open(true);
			break;
		case YamlToken::EndMap:
		case YamlToken::EndSeq:
			mp_state->close();
			break;
		case YamlToken::BeginSeq:
			mp_state->open(false);
			break;
		case YamlToken::Flow:
			mp_state->nextFlow = true;
			break;
		case YamlToken::Literal:
			mp_state->nextStyle = State::Style::Literal;
			break;
		case YamlToken::DoubleQuoted:
			mp_state->nextStyle = State::Style::DoubleQuoted;
			break;
		case YamlToken::Null:
			scalar("~", false);
			break;
	}
	return *this;
}

auto YamlEmitter::operator<<(const bool iValue) -> YamlEmitter& {
	if (m_hashing) {
		hashValue('b', iValue ? 1 : 0);
		return *this;
	}
	scalar(iValue ? "true" : "false", false);
	return *this;
}

auto YamlEmitter::operator<<(const int64_t iValue) -> YamlEmitter& {
	if (m_hashing) {
		hashValue('i', static_cast<uint64_t>(iValue));
		return *this;
	}
	scalar(NumberText{iValue}.view(), false);
	return *this;
}

auto YamlEmitter::operator<<(const uint64_t iValue) -> YamlEmitter& {
	if (m_hashing) {
		hashValue('u', iValue);
		return *this;
	}
	scalar(NumberText{iValue}.view(), false);
	return *this;
}

auto YamlEmitter::operator<<(const float iValue) -> YamlEmitter& {
	if (m_hashing) {
		hashValue('f', std::bit_cast<uint32_t>(iValue));
		return *this;
	}
	scalar(NumberText{static_cast<double>(iValue), true}.view(), false);
	return *this;
}

auto YamlEmitter::operator<<(const double iValue) -> YamlEmitter& {
	if (m_hashing) {
		hashValue('d', std::bit_cast<uint64_t>(iValue));
		return *this;
	}
	scalar(NumberText{iValue, false}.view(), false);
	return *this;
}

auto YamlEmitter::operator<<(const std::string_view iValue) -> YamlEmitter& {
	if (m_hashing) {
		hashValue('s', iValue.size());
		hash(std::as_bytes(std::span{iValue.data(), iValue.size()}));
		return *this;
	}
	scalar(iValue, true);
	return *this;
}

auto YamlEmitter::operator<<(const YamlBinary& iValue) -> YamlEmitter& {
	if (m_hashing) {
		hashValue('x', iValue.bytes.size());
		hash(iValue.bytes);
		return *this;
	}
	const auto encoded = encodeBase64(iValue.bytes);
	auto& state = *mp_state;
	state.nextStyle = State::Style::Auto;
	const auto id = state.nextValueNode();
	if (id == ryml::NONE)
		throwBadStream("binary data used as a key");
	writeScalar(state.tree, id, state.takeKey(), encoded, 0);
	state.tree.set_val_tag(id, ryml::csubstr{"!!binary"});
	return *this;
}

auto YamlEmitter::operator<<(const YamlNode& iNode) -> YamlEmitter& {
	if (m_hashing) {
		const auto text = iNode.emit();
		hashValue('n', text.size());
		hash(std::as_bytes(std::span{text.data(), text.size()}));
		return *this;
	}
	auto& state = *mp_state;
	if (iNode.isScalar() && state.inMap() && !state.stack.back().hasKey) {
		state.scalar(iNode.getScalar(), true);
		return *this;
	}
	state.nextFlow = false;
	state.nextStyle = State::Style::Auto;
	const auto id = state.nextValueNode();
	if (id == ryml::NONE)
		throwBadStream("a map or a sequence used as a key");
	copyNode(state.tree, id, state.takeKey(), iNode.mp_tree, iNode.m_id);
	return *this;
}

void YamlEmitter::startHashing() noexcept { m_hashing = true; }

auto YamlEmitter::getRoot() const noexcept -> YamlNode {
	if (!mp_state->started)
		return {};
	return {&mp_state->tree, mp_state->tree.root_id()};
}

auto YamlEmitter::str() const -> std::string {
	if (!mp_state->started)
		return {};
	if (!mp_state->tree.is_container(mp_state->tree.root_id()))
		return getRoot().emit();
	auto text = ryml::emitrs_yaml<std::string>(mp_state->tree);
	if (text.ends_with('\n'))
		text.pop_back();
	return text;
}

}// namespace owl::core
