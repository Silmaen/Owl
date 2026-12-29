/**
 * @file ComponentYamlFields.cpp
 * @author Silmaen
 * @date 29/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "ComponentYamlFields.h"

#include "core/Serializer.h"
#include "core/SerializerImpl.h"
#include "core/YamlEmitter.h"
#include "scene/ComponentRegistry.h"
#include "scene/Scene.h"
#include "scene/SceneSerializer.h"
#include "scene/component/Planet.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

namespace owl::script {

namespace {

// Most nested levels a value written from Lua may hold.
constexpr int g_maxDepth = 16;

auto descriptorOf(const scene::Entity& iEntity, const std::string_view iComponent)
		-> const scene::ComponentDescriptor* {
	if (!iEntity)
		return nullptr;
	const auto* desc = scene::ComponentRegistry::find(std::string{iComponent});
	return desc != nullptr && desc->key == iComponent && desc->has(iEntity) ? desc : nullptr;
}

auto splitPath(const std::string_view iPath) -> std::vector<std::string_view> {
	std::vector<std::string_view> keys;
	for (const auto part: std::views::split(iPath, '.')) keys.emplace_back(part.begin(), part.end());
	return keys;
}

// A list position of a path, from 1; none for a key that is not a whole number.
auto listIndex(const std::string_view iKey) -> std::optional<size_t> {
	size_t index = 0;
	if (iKey.empty())
		return std::nullopt;
	for (const char digit: iKey) {
		if (digit < '0' || digit > '9')
			return std::nullopt;
		index = index * 10 + static_cast<size_t>(digit - '0');
	}
	return index >= 1 ? std::optional{index - 1} : std::nullopt;
}

auto findNode(core::YamlNode iNode, const std::vector<std::string_view>& iKeys) -> core::YamlNode {
	for (const auto key: iKeys) {
		if (iNode.isSequence()) {
			const auto index = listIndex(key);
			if (!index || *index >= iNode.size())
				return {};
			iNode = iNode[*index];
		} else if (iNode.isMap()) {
			iNode = iNode[key];
		} else {
			return {};
		}
		if (!iNode.isDefined())
			return {};
	}
	return iNode;
}

void pushNode(lua_State* iState, const core::YamlNode& iNode) {// NOLINT(misc-no-recursion)
	if (iNode.isMap()) {
		lua_createtable(iState, 0, static_cast<int>(iNode.size()));
		for (const auto child: iNode) {
			const auto key = child.getKey();
			lua_pushlstring(iState, key.data(), key.size());
			pushNode(iState, child);
			lua_rawset(iState, -3);
		}
		return;
	}
	if (iNode.isSequence()) {
		lua_createtable(iState, static_cast<int>(iNode.size()), 0);
		int index = 0;
		for (const auto child: iNode) {
			pushNode(iState, child);
			lua_rawseti(iState, -2, ++index);
		}
		return;
	}
	if (iNode.isNull() || !iNode.isScalar()) {
		lua_pushnil(iState);
		return;
	}
	const auto text = iNode.getScalar();
	if (!iNode.isQuoted()) {
		if (bool flag = false; core::detail::readBool(text, flag)) {
			lua_pushboolean(iState, flag ? 1 : 0);
			return;
		}
		if (double number = 0.0; core::detail::readDouble(text, number)) {
			lua_pushnumber(iState, number);
			return;
		}
	}
	lua_pushlstring(iState, text.data(), text.size());
}

auto writeValue(lua_State* iState, const int iIndex, const core::YamlRef& iTarget,// NOLINT(misc-no-recursion)
				const int iDepth) -> bool {
	switch (lua_type(iState, iIndex)) {
		case LUA_TBOOLEAN:
			iTarget.set(lua_toboolean(iState, iIndex) != 0);
			return true;
		case LUA_TNUMBER:
			{
				const double number = lua_tonumber(iState, iIndex);
				if (std::trunc(number) == number && std::abs(number) < 9.0e15)
					iTarget.set(static_cast<int64_t>(number));
				else
					iTarget.set(number);
				return true;
			}
		case LUA_TSTRING:
			{
				size_t length = 0;
				const char* text = lua_tolstring(iState, iIndex, &length);
				iTarget.set(std::string_view{text, length});
				return true;
			}
		case LUA_TTABLE:
			{
				if (iDepth >= g_maxDepth)
					return false;
				const int table = iIndex > 0 ? iIndex : lua_gettop(iState) + iIndex + 1;
				if (const auto count = static_cast<int>(lua_objlen(iState, table)); count > 0) {
					iTarget.setSequence();
					for (int item = 1; item <= count; ++item) {
						lua_rawgeti(iState, table, item);
						const bool written = writeValue(iState, -1, iTarget.append(), iDepth + 1);
						lua_pop(iState, 1);
						if (!written)
							return false;
					}
					return true;
				}
				iTarget.setMap();
				lua_pushnil(iState);
				while (lua_next(iState, table) != 0) {
					if (lua_type(iState, -2) != LUA_TSTRING ||
						!writeValue(iState, -1, iTarget.getOrAdd(lua_tostring(iState, -2)), iDepth + 1)) {
						lua_pop(iState, 2);
						return false;
					}
					lua_pop(iState, 1);
				}
				return true;
			}
		default:
			return false;
	}
}

// The node a path names in an editable component; the last key of a map may be added, a list may grow by one.
auto reachNode(core::YamlRef iNode, const std::vector<std::string_view>& iKeys) -> std::optional<core::YamlRef> {
	for (size_t level = 0; level < iKeys.size(); ++level) {
		const auto key = iKeys[level];
		const bool last = level + 1 == iKeys.size();
		if (iNode.isSequence()) {
			const auto index = listIndex(key);
			if (!index || *index > iNode.size() || (*index == iNode.size() && !last))
				return std::nullopt;
			iNode = *index == iNode.size() ? iNode.append() : iNode[*index];
		} else if (iNode.isMap()) {
			if (!last && !iNode[key].isDefined())
				return std::nullopt;
			iNode = iNode.getOrAdd(key);
		} else {
			return std::nullopt;
		}
	}
	return iNode;
}

void readComponent(const scene::ComponentDescriptor& iDesc, const scene::Entity& iEntity, const core::YamlNode& iNode) {
	const core::Serializer scratch;
	scratch.getImpl()->node = iNode;
	scene::Entity entity = iEntity;
	iDesc.deserialize(entity, scratch);
	// A new ground builds off the frame, as the typed fields of a planet do.
	if (iDesc.key == scene::component::Planet::key() && entity.hasComponent<scene::component::Planet>())
		entity.getComponent<scene::component::Planet>().requestSurface(
				entity.getScene() != nullptr ? entity.getScene()->getTaskScheduler() : nullptr);
}

}// namespace

auto pushComponentYamlField(lua_State* iState, const scene::Entity& iEntity, const std::string_view iComponent,
							const std::string_view iPath) -> bool {
	const auto* desc = descriptorOf(iEntity, iComponent);
	if (desc == nullptr || iPath.empty())
		return false;
	const auto text = scene::SceneSerializer::serializeComponentToString(iEntity, desc->key);
	if (text.empty())
		return false;
	try {
		const core::YamlDocument document{text};
		const auto node = findNode(document.getRoot()[desc->key], splitPath(iPath));
		if (!node.isDefined())
			return false;
		pushNode(iState, node);
		return true;
	} catch (const core::YamlError&) { return false; }
}

auto setComponentYamlField(lua_State* iState, const int iValueIndex, const scene::Entity& iEntity,
						   const std::string_view iComponent, const std::string_view iPath) -> bool {
	const auto* desc = descriptorOf(iEntity, iComponent);
	if (desc == nullptr || iPath.empty())
		return false;
	const auto before = scene::SceneSerializer::serializeComponentToString(iEntity, desc->key);
	if (before.empty())
		return false;
	const auto keys = splitPath(iPath);
	try {
		core::YamlDocument document{before};
		const auto fields = document.getEditableRoot()[desc->key];
		if (!fields.isMap())
			return false;
		const auto target = reachNode(fields, keys);
		if (!target || !writeValue(iState, iValueIndex, *target, 0))
			return false;
		const bool known = findNode(core::YamlDocument{before}.getRoot()[desc->key], keys).isDefined();
		readComponent(*desc, iEntity, document.getRoot()[desc->key]);
		const auto written = scene::SceneSerializer::serializeComponentToString(iEntity, desc->key);
		// A field the file leaves out at its default reads back absent: kept when it was there or the component changed.
		if (const core::YamlDocument after{written};
			known || written != before || findNode(after.getRoot()[desc->key], keys).isDefined())
			return true;
		const core::YamlDocument original{before};
		readComponent(*desc, iEntity, original.getRoot()[desc->key]);
		return false;
	} catch (const core::YamlError&) { return false; }
}

}// namespace owl::script
