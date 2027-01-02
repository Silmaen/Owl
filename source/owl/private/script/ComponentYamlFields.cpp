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
#include "renderer/ParticleSystem.h"
#include "scene/ComponentRegistry.h"
#include "scene/Scene.h"
#include "scene/SceneSerializer.h"
#include "scene/component/ParticleEmitter.h"
#include "scene/component/Planet.h"
#include "scene/component/UiStyleYaml.h"

#include <algorithm>
#include <array>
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

void writeNumber(const core::YamlRef& iTarget, const double iNumber) {
	if (std::trunc(iNumber) == iNumber && std::abs(iNumber) < 9.0e15)
		iTarget.set(static_cast<int64_t>(iNumber));
	else
		iTarget.set(iNumber);
}

// The numbers of a table keyed `x, y[, z[, w]]` or `r, g, b[, a]`, in order; empty for any other table.
auto readVectorTable(lua_State* iState, const int iTable) -> std::vector<std::optional<double>> {
	std::vector<std::optional<double>> values;
	for (const std::string_view names: {"xyzw", "rgba"}) {
		size_t known = 0;
		for (size_t index = 0; index < names.size(); ++index) {
			const std::array name{names[index], '\0'};
			lua_getfield(iState, iTable, name.data());
			if (lua_type(iState, -1) == LUA_TNUMBER) {
				values.resize(index + 1);
				values[index] = lua_tonumber(iState, -1);
				++known;
			}
			lua_pop(iState, 1);
		}
		size_t keys = 0;
		for (lua_pushnil(iState); lua_next(iState, iTable) != 0; lua_pop(iState, 1)) ++keys;
		if (known > 0 && known == keys)
			return values;
		values.clear();
	}
	return values;
}

// Writes a vector over the list the file holds, a component left out keeping its value, or as a new list.
auto writeVector(const std::vector<std::optional<double>>& iValues, const core::YamlRef& iTarget) -> bool {
	const bool held = iTarget.isSequence();
	if (held ? iValues.size() > iTarget.size()
			 : iValues.size() < 2 ||
						!std::ranges::all_of(iValues, [](const auto& iValue) -> bool { return iValue.has_value(); }))
		return false;
	if (!held)
		iTarget.setSequence();
	for (size_t index = 0; index < iValues.size(); ++index)
		if (iValues[index])
			writeNumber(held ? iTarget[index] : iTarget.append(), *iValues[index]);
	return true;
}

auto writeValue(lua_State* iState, const int iIndex, const core::YamlRef& iTarget,// NOLINT(misc-no-recursion)
				const int iDepth) -> bool {
	switch (lua_type(iState, iIndex)) {
		case LUA_TBOOLEAN:
			iTarget.set(lua_toboolean(iState, iIndex) != 0);
			return true;
		case LUA_TNUMBER:
			writeNumber(iTarget, lua_tonumber(iState, iIndex));
			return true;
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
				if (!iTarget.isMap())
					if (const auto vector = readVectorTable(iState, table); !vector.empty())
						return writeVector(vector, iTarget);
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

// Whether a component kept the value written: numbers to the precision of a float, a map by the keys written.
auto sameValue(const core::YamlNode& iWritten,// NOLINT(misc-no-recursion): as deep as the value written.
			   const core::YamlNode& iRead) -> bool {
	if (iWritten.isScalar() && iRead.isScalar()) {
		if (iWritten.getScalar() == iRead.getScalar())
			return true;
		double left = 0;
		double right = 0;
		constexpr double floatPrecision = 1e-6;
		return core::detail::readDouble(iWritten.getScalar(), left) &&
			   core::detail::readDouble(iRead.getScalar(), right) &&
			   std::abs(left - right) <= floatPrecision * std::max({1.0, std::abs(left), std::abs(right)});
	}
	if (iWritten.isSequence() != iRead.isSequence() || iWritten.isMap() != iRead.isMap() ||
		(iWritten.isSequence() && iWritten.size() != iRead.size()))
		return false;
	if (iWritten.isSequence()) {
		for (size_t index = 0; index < iWritten.size(); ++index)
			if (!sameValue(iWritten[index], iRead[index]))
				return false;
		return true;
	}
	// A key the file leaves out holds its default.
	for (const auto item: iWritten)
		if (const auto read = iRead[item.getKey()]; read.isDefined() && !sameValue(item, read))
			return false;
	return iWritten.isMap();
}

// Marks the styled fields a path writes as the widget's own, as `ui.set_color` does: a theme keeps them.
void overrideStyle(const core::YamlRef& iFields, const std::string_view iComponent,
				   const std::vector<std::string_view>& iKeys, const core::YamlNode& iWritten) {
	const auto mark = [&iFields](const std::string_view iOwner, const std::string_view iField) -> void {
		const auto property = scene::component::utils::findStyleProperty(iOwner, iField);
		if (!property)
			return;
		const auto overrides = iFields.getOrAdd("styleOverrides");
		if (!overrides.isSequence())
			overrides.setSequence();
		overrides.append().set(scene::component::getStylePropertyName(*property));
	};
	if (iKeys.front() != "Box")
		mark(iComponent, iKeys.front());
	else if (iKeys.size() > 1)
		mark("Box", iKeys[1]);
	else
		for (const auto field: iWritten) mark("Box", field.getKey());
}

// The particles in flight of an emitter, null for another component.
auto particlesOf(const scene::ComponentDescriptor& iDesc, const scene::Entity& iEntity)
		-> shared<renderer::ParticleSystem> {
	if (iDesc.key != scene::component::ParticleEmitter::key() ||
		!iEntity.hasComponent<scene::component::ParticleEmitter>())
		return nullptr;
	return iEntity.getComponent<scene::component::ParticleEmitter>().m_slot.system;
}

// Reads the component anew; an emitter takes back the particles it had in flight.
void readComponent(const scene::ComponentDescriptor& iDesc, const scene::Entity& iEntity, const core::YamlNode& iNode,
				   const shared<renderer::ParticleSystem>& iParticles) {
	const core::Serializer scratch;
	scratch.getImpl()->node = iNode;
	scene::Entity entity = iEntity;
	iDesc.deserialize(entity, scratch);
	if (iParticles != nullptr)
		entity.getComponent<scene::component::ParticleEmitter>().m_slot.system = iParticles;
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

auto componentYamlPathExists(const scene::Entity& iEntity, const std::string_view iComponent,
							 const std::string_view iPath) -> bool {
	const auto* desc = descriptorOf(iEntity, iComponent);
	if (desc == nullptr || iPath.empty())
		return false;
	const auto text = scene::SceneSerializer::serializeComponentToString(iEntity, desc->key);
	if (text.empty())
		return false;
	try {
		const core::YamlDocument document{text};
		return findNode(document.getRoot()[desc->key], splitPath(iPath)).isDefined();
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
	const auto particles = particlesOf(*desc, iEntity);
	try {
		core::YamlDocument document{before};
		const auto fields = document.getEditableRoot()[desc->key];
		if (!fields.isMap())
			return false;
		const auto target = reachNode(fields, keys);
		if (!target || !writeValue(iState, iValueIndex, *target, 0))
			return false;
		overrideStyle(fields, desc->key, keys, target->view());
		readComponent(*desc, iEntity, document.getRoot()[desc->key], particles);
		const auto written = scene::SceneSerializer::serializeComponentToString(iEntity, desc->key);
		// The field reads back what was written, or is left out of the file (its default) after a change.
		const core::YamlDocument after{written};
		const auto readBack = findNode(after.getRoot()[desc->key], keys);
		if (readBack.isDefined() ? sameValue(target->view(), readBack) : written != before)
			return true;
	} catch (const core::YamlError& error) {
		// A value the component cannot read may throw half way through: the component is read back whole below.
		OWL_CORE_DEBUG("Script: The field '{}' of '{}' refuses the value: {}.", iPath, iComponent, error.what())
	}
	const core::YamlDocument original{before};
	readComponent(*desc, iEntity, original.getRoot()[desc->key], particles);
	return false;
}

}// namespace owl::script
