/**
 * @file LuaPlainData.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "LuaPlainData.h"

#include "core/external/lua.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace owl::script {

namespace {

enum struct Tag : uint8_t { Nil, False, True, Number, String, Buffer, Table, End };

constexpr uint64_t g_HashSeed = 0xcbf29ce484222325ULL;
constexpr uint64_t g_HashPrime = 0x100000001b3ULL;

auto hashBytes(uint64_t iHash, const std::span<const uint8_t> iBytes) -> uint64_t {
	for (const auto byte: iBytes) iHash = (iHash ^ byte) * g_HashPrime;
	return iHash;
}

auto toBytes(const auto iValue) -> std::array<uint8_t, sizeof(iValue)> {
	return std::bit_cast<std::array<uint8_t, sizeof(iValue)>>(iValue);
}

// Encoder of a Lua value, refusing what has no meaning in another state.
class PlainWriter final {
public:
	PlainWriter(lua_State* iState, PlainData& oData, std::string& oError)
		: m_state{iState}, m_bytes{oData.bytes}, m_error{oError} {}

	// NOLINTNEXTLINE(misc-no-recursion) bounded by PlainData::maxDepth; gives the hash, nothing for a refused value
	auto write(const int iIndex, const int iDepth) -> std::optional<uint64_t> {
		switch (lua_type(m_state, iIndex)) {
			case LUA_TNIL:
				return put(Tag::Nil, {});
			case LUA_TBOOLEAN:
				return put(lua_toboolean(m_state, iIndex) != 0 ? Tag::True : Tag::False, {});
			case LUA_TNUMBER:
				return put(Tag::Number, toBytes(static_cast<double>(lua_tonumber(m_state, iIndex))));
			case LUA_TSTRING:
				{
					size_t size = 0;
					const void* text = lua_tolstring(m_state, iIndex, &size);
					return putSized(Tag::String, {static_cast<const uint8_t*>(text), size});
				}
			case LUA_TBUFFER:
				{
					size_t size = 0;
					const void* content = lua_tobuffer(m_state, iIndex, &size);
					return putSized(Tag::Buffer, {static_cast<const uint8_t*>(content), size});
				}
			case LUA_TTABLE:
				return writeTable(iIndex, iDepth);
			default:
				m_error = std::format("a {} cannot be copied to another thread", luaL_typename(m_state, iIndex));
				return std::nullopt;
		}
	}

private:
	auto append(const std::span<const uint8_t> iBytes) -> bool {
		if (iBytes.size() > PlainData::maxBytes - m_bytes.size()) {
			m_error = std::format("the data takes more than {} MiB", PlainData::maxBytes / (size_t{1024} * 1024));
			return false;
		}
		m_bytes.insert(m_bytes.end(), iBytes.begin(), iBytes.end());
		return true;
	}

	auto put(const Tag iTag, const std::span<const uint8_t> iContent) -> std::optional<uint64_t> {
		const auto tag = static_cast<uint8_t>(iTag);
		if (!append({&tag, 1}) || !append(iContent))
			return std::nullopt;
		return hashBytes((g_HashSeed ^ tag) * g_HashPrime, iContent);
	}

	auto putSized(const Tag iTag, const std::span<const uint8_t> iContent) -> std::optional<uint64_t> {
		// Checked first: the size is stored on 32 bits.
		const auto size = static_cast<uint32_t>(std::min(iContent.size(), PlainData::maxBytes));
		const auto hash = put(iTag, toBytes(size));
		if (!hash || !append(iContent))
			return std::nullopt;
		return hashBytes(*hash, iContent);
	}

	// NOLINTNEXTLINE(misc-no-recursion) bounded by PlainData::maxDepth
	auto writeTable(const int iIndex, const int iDepth) -> std::optional<uint64_t> {
		if (iDepth >= PlainData::maxDepth) {
			m_error = std::format("the data nests more than {} tables", PlainData::maxDepth);
			return std::nullopt;
		}
		const void* table = lua_topointer(m_state, iIndex);
		if (std::ranges::find(m_open, table) != m_open.end()) {
			m_error = "a table holds itself";
			return std::nullopt;
		}
		if (lua_getmetatable(m_state, iIndex) != 0) {
			lua_pop(m_state, 1);
			m_error = "a table with a metatable cannot be copied to another thread";
			return std::nullopt;
		}
		m_open.push_back(table);
		lua_checkstack(m_state, 4);
		const int index = lua_absindex(m_state, iIndex);
		auto hash = put(Tag::Table, toBytes(static_cast<uint32_t>(lua_objlen(m_state, index))));
		if (!hash)
			return std::nullopt;
		lua_pushnil(m_state);
		while (lua_next(m_state, index) != 0) {
			const auto entry = writeEntry(iDepth);
			if (!entry) {
				lua_pop(m_state, 2);
				return std::nullopt;
			}
			// A sum: the order the keys come in does not change it.
			*hash += *entry;
			lua_pop(m_state, 1);
		}
		m_open.pop_back();
		const auto end = put(Tag::End, {});
		return end ? hash : std::nullopt;
	}

	// NOLINTNEXTLINE(misc-no-recursion) bounded by PlainData::maxDepth; the key and the value top the stack
	auto writeEntry(const int iDepth) -> std::optional<uint64_t> {
		const int keyType = lua_type(m_state, -2);
		if (keyType != LUA_TSTRING && keyType != LUA_TNUMBER && keyType != LUA_TBOOLEAN) {
			m_error = std::format("a {} key cannot be copied to another thread", luaL_typename(m_state, -2));
			return std::nullopt;
		}
		const auto key = write(-2, iDepth + 1);
		const auto value = key ? write(-1, iDepth + 1) : std::nullopt;
		if (!value) {
			if (key && keyType == LUA_TSTRING)
				m_error = std::format("field '{}': {}", lua_tostring(m_state, -2), m_error);
			return std::nullopt;
		}
		return hashBytes(*key, toBytes(*value));
	}

	lua_State* m_state;
	std::vector<uint8_t>& m_bytes;
	std::string& m_error;
	std::vector<const void*> m_open;
};

// Decoder of the bytes of a PlainWriter.
class PlainReader final {
public:
	PlainReader(lua_State* iState, const std::vector<uint8_t>& iBytes) : m_state{iState}, m_bytes{iBytes} {}

	// NOLINTNEXTLINE(misc-no-recursion) as deep as the tables written
	void push() {
		switch (static_cast<Tag>(take(1).front())) {
			case Tag::Nil:
			case Tag::End:
				lua_pushnil(m_state);
				return;
			case Tag::False:
				lua_pushboolean(m_state, 0);
				return;
			case Tag::True:
				lua_pushboolean(m_state, 1);
				return;
			case Tag::Number:
				lua_pushnumber(m_state, takeValue<double>());
				return;
			case Tag::String:
				{
					const auto text = take(takeValue<uint32_t>());
					lua_pushlstring(m_state, reinterpret_cast<const char*>(text.data()), text.size());
				}
				return;
			case Tag::Buffer:
				{
					const auto content = take(takeValue<uint32_t>());
					void* buffer = lua_newbuffer(m_state, content.size());
					if (!content.empty())
						std::memcpy(buffer, content.data(), content.size());
				}
				return;
			case Tag::Table:
				lua_checkstack(m_state, 4);
				lua_createtable(m_state, static_cast<int>(takeValue<uint32_t>()), 0);
				while (static_cast<Tag>(m_bytes[m_at]) != Tag::End) {
					push();
					push();
					lua_rawset(m_state, -3);
				}
				++m_at;
				return;
		}
	}

private:
	auto take(const size_t iSize) -> std::span<const uint8_t> {
		const auto taken = std::span{m_bytes}.subspan(m_at, iSize);
		m_at += iSize;
		return taken;
	}

	template<typename T>
	auto takeValue() -> T {
		T value{};
		std::memcpy(&value, take(sizeof(T)).data(), sizeof(T));
		return value;
	}

	lua_State* m_state;
	const std::vector<uint8_t>& m_bytes;
	size_t m_at{0};
};

}// namespace

auto readPlainData(lua_State* iState, const int iIndex, std::string& oError) -> std::optional<PlainData> {
	PlainData data;
	const auto hash = PlainWriter{iState, data, oError}.write(lua_absindex(iState, iIndex), 0);
	if (!hash)
		return std::nullopt;
	data.hash = *hash;
	return data;
}

void pushPlainData(lua_State* iState, const PlainData& iData) {
	lua_checkstack(iState, 1);
	if (iData.bytes.empty()) {
		lua_pushnil(iState);
		return;
	}
	PlainReader{iState, iData.bytes}.push();
}

}// namespace owl::script
