/**
 * @file GameState.cpp
 * @author Silmaen
 * @date 13/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "scene/GameState.h"

#include "core/SerializerImpl.h"
#include "core/YamlEmitter.h"
#include "core/YamlNode.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <ranges>
#include <string>
#include <string_view>
#include <type_traits>
#include <variant>

namespace owl::scene {

namespace {

// NOLINTNEXTLINE(misc-no-recursion) a table holds tables, at most TableValue::g_maxDepth deep
void emitTable(core::YamlEmitter& iEmitter, const TableValue& iValue) {
	using Kind = TableValue::Kind;
	iEmitter << core::yaml::Flow << core::yaml::BeginSeq;
	switch (iValue.kind) {
		case Kind::Nil:
			iEmitter << "z";
			break;
		case Kind::Boolean:
			iEmitter << "b" << iValue.boolean;
			break;
		case Kind::Integer:
			iEmitter << "i" << iValue.integer;
			break;
		case Kind::Number:
			iEmitter << "n" << iValue.number;
			break;
		case Kind::String:
			iEmitter << "s" << iValue.text;
			break;
		case Kind::Table:
			iEmitter << "t" << core::yaml::Flow << core::yaml::BeginSeq;
			for (const auto& item: iValue.items) emitTable(iEmitter, item);
			iEmitter << core::yaml::EndSeq << core::yaml::Flow << core::yaml::BeginMap;
			for (const auto& [name, field]: iValue.fields) {
				iEmitter << core::yaml::Key << name << core::yaml::Value;
				emitTable(iEmitter, field);
			}
			iEmitter << core::yaml::EndMap;
			break;
	}
	iEmitter << core::yaml::EndSeq;
}

// NOLINTNEXTLINE(misc-no-recursion) a table holds tables, the depth bounded by TableValue::g_maxDepth
auto readTable(const core::YamlNode& iNode, const size_t iDepth) -> TableValue {
	using Kind = TableValue::Kind;
	TableValue value;
	if (!iNode.isSequence() || iNode.size() == 0 || iDepth > TableValue::g_maxDepth)
		return value;
	const std::string_view tag = iNode[0].getScalar();
	if (tag == "b" && iNode.size() > 1) {
		value.kind = Kind::Boolean;
		value.boolean = iNode[1].as<bool>();
	} else if (tag == "i" && iNode.size() > 1) {
		value.kind = Kind::Integer;
		value.integer = iNode[1].as<int64_t>();
	} else if (tag == "n" && iNode.size() > 1) {
		value.kind = Kind::Number;
		value.number = iNode[1].as<double>();
	} else if (tag == "s" && iNode.size() > 1) {
		value.kind = Kind::String;
		value.text = iNode[1].as<std::string>();
	} else if (tag == "t" && iNode.size() > 2) {
		value.kind = Kind::Table;
		for (const auto item: iNode[1]) value.items.push_back(readTable(item, iDepth + 1));
		for (const auto field: iNode[2])
			value.fields.emplace(std::string{field.getKey()}, readTable(field, iDepth + 1));
	}
	return value;
}

}// namespace

// NOLINTNEXTLINE(misc-no-recursion) a table holds tables, at most g_maxDepth deep
auto TableValue::getDepth() const -> size_t {
	if (kind != Kind::Table)
		return 0;
	size_t deepest = 0;
	for (const auto& item: items) deepest = std::max(deepest, item.getDepth());
	for (const auto& [name, field]: fields) deepest = std::max(deepest, field.getDepth());
	return deepest + 1;
}

void GameState::set(const std::string& iKey, Value iValue) { m_data[iKey] = std::move(iValue); }

auto GameState::get(const std::string& iKey) const -> std::optional<Value> {
	if (const auto it = m_data.find(iKey); it != m_data.end())
		return it->second;
	return std::nullopt;
}

auto GameState::get(const std::string& iKey, const Value& iDefault) const -> Value {
	if (const auto it = m_data.find(iKey); it != m_data.end())
		return it->second;
	return iDefault;
}

void GameState::remove(const std::string& iKey) {
	m_data.erase(iKey);
	m_tables.erase(iKey);
}

void GameState::setTable(const std::string& iKey, TableValue iTable) { m_tables[iKey] = std::move(iTable); }

auto GameState::findTable(const std::string& iKey) const -> const TableValue* {
	const auto found = m_tables.find(iKey);
	return found != m_tables.end() ? &found->second : nullptr;
}

auto GameState::tableKeys() const -> std::vector<std::string> {
	std::vector<std::string> names;
	names.reserve(m_tables.size());
	for (const auto& name: m_tables | std::views::keys) names.push_back(name);
	return names;
}

void GameState::clear() {
	m_data.clear();
	m_tables.clear();
}

auto GameState::keys() const -> std::vector<std::string> {
	std::vector<std::string> result;
	result.reserve(m_data.size());
	for (const auto& key: m_data | std::views::keys) result.push_back(key);
	return result;
}

auto GameState::empty() const noexcept -> bool { return m_data.empty(); }

auto GameState::size() const noexcept -> size_t { return m_data.size(); }

void GameState::serialize(const core::Serializer& iOut) const {
	iOut.getImpl()->emitter << core::yaml::Key << "GameState" << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& [key, value]: m_data) {
		iOut.getImpl()->emitter << core::yaml::BeginMap;
		iOut.getImpl()->emitter << core::yaml::Key << "key" << core::yaml::Value << key;
		std::visit(
				[&](const auto& iVal) -> void {
					using T = std::decay_t<decltype(iVal)>;
					if constexpr (std::is_same_v<T, int64_t>) {
						iOut.getImpl()->emitter << core::yaml::Key << "type" << core::yaml::Value << "int";
						iOut.getImpl()->emitter << core::yaml::Key << "value" << core::yaml::Value << iVal;
					} else if constexpr (std::is_same_v<T, float>) {
						iOut.getImpl()->emitter << core::yaml::Key << "type" << core::yaml::Value << "float";
						iOut.getImpl()->emitter << core::yaml::Key << "value" << core::yaml::Value << iVal;
					} else if constexpr (std::is_same_v<T, std::string>) {
						iOut.getImpl()->emitter << core::yaml::Key << "type" << core::yaml::Value << "string";
						iOut.getImpl()->emitter << core::yaml::Key << "value" << core::yaml::Value << iVal;
					} else if constexpr (std::is_same_v<T, bool>) {
						iOut.getImpl()->emitter << core::yaml::Key << "type" << core::yaml::Value << "bool";
						iOut.getImpl()->emitter << core::yaml::Key << "value" << core::yaml::Value << iVal;
					}
				},
				value);
		iOut.getImpl()->emitter << core::yaml::EndMap;
	}
	iOut.getImpl()->emitter << core::yaml::EndSeq;
	if (const auto version = std::max(m_dataVersion, m_migrationTarget); version != 0)
		iOut.getImpl()->emitter << core::yaml::Key << "GameDataVersion" << core::yaml::Value << version;
	if (m_tables.empty())
		return;
	iOut.getImpl()->emitter << core::yaml::Key << "GameTables" << core::yaml::Value << core::yaml::BeginMap;
	for (const auto& [name, table]: m_tables) {
		iOut.getImpl()->emitter << core::yaml::Key << name << core::yaml::Value;
		emitTable(iOut.getImpl()->emitter, table);
	}
	iOut.getImpl()->emitter << core::yaml::EndMap;
}

void GameState::deserialize(const core::Serializer& iNode) {
	m_data.clear();
	m_tables.clear();
	m_dataVersion = 0;
	if (const auto version = iNode.getImpl()->node["GameDataVersion"]; version.isScalar())
		m_dataVersion = version.as<int64_t>();
	if (const auto tables = iNode.getImpl()->node["GameTables"]; tables.isMap()) {
		for (const auto entry: tables) m_tables.emplace(std::string{entry.getKey()}, readTable(entry, 1));
	}
	const auto gsNode = iNode.getImpl()->node["GameState"];
	if (!gsNode.isSequence())
		return;
	for (const auto entry: gsNode) {
		if (!entry["key"] || !entry["type"] || !entry["value"])
			continue;
		const auto key = entry["key"].as<std::string>();
		const auto type = entry["type"].as<std::string>();
		if (type == "int")
			m_data[key] = entry["value"].as<int64_t>();
		else if (type == "float")
			m_data[key] = entry["value"].as<float>();
		else if (type == "string")
			m_data[key] = entry["value"].as<std::string>();
		else if (type == "bool")
			m_data[key] = entry["value"].as<bool>();
	}
}

}// namespace owl::scene
