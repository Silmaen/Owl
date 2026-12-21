/**
 * @file UiTable.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "scene/component/UiTable.h"

#include "UiStyleYaml.h"
#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <magic_enum/magic_enum.hpp>
#include <numeric>
#include <optional>
#include <string>
#include <system_error>
#include <tuple>
#include <vector>

namespace owl::scene::component {

namespace {

const std::string g_emptyCell;

auto asNumber(const std::string& iText) -> std::optional<double> {
	double value = 0.;
	const auto* const end = iText.data() + iText.size();
	if (const auto [ptr, error] = std::from_chars(iText.data(), end, value); error == std::errc{} && ptr == end)
		return value;
	return std::nullopt;
}

// Numbers compare as numbers, anything else as text without regard to case.
auto lessThan(const std::string& iFirst, const std::string& iSecond) -> bool {
	const auto first = asNumber(iFirst);
	const auto second = asNumber(iSecond);
	if (first && second)
		return *first < *second;
	return std::ranges::lexicographical_compare(iFirst, iSecond, [](const char iLeft, const char iRight) -> bool {
		return std::tolower(static_cast<unsigned char>(iLeft)) < std::tolower(static_cast<unsigned char>(iRight));
	});
}

}// namespace

void UiTable::rebuild(UiList& ioList) {
	order.resize(rows.size());
	std::iota(order.begin(), order.end(), 0u);
	if (sortColumn >= 0 && static_cast<size_t>(sortColumn) < columns.size()) {
		const auto column = static_cast<size_t>(sortColumn);
		const auto cellOf = [this, column](const uint32_t iRow) -> const std::string& {
			return column < rows[iRow].size() ? rows[iRow][column] : g_emptyCell;
		};
		std::ranges::stable_sort(order, [&](const uint32_t iFirst, const uint32_t iSecond) -> bool {
			return sortAscending ? lessThan(cellOf(iFirst), cellOf(iSecond))
								 : lessThan(cellOf(iSecond), cellOf(iFirst));
		});
	}
	ioList.setCount(static_cast<uint32_t>(rows.size()));
	ioList.invalidateRows();
}

void UiTable::setRows(std::vector<std::vector<std::string>> iRows, UiList& ioList) {
	rows = std::move(iRows);
	ioList.selectedIndex = -1;
	rebuild(ioList);
}

auto UiTable::setCell(const size_t iRow, const size_t iColumn, const std::string& iText, UiList& ioList) -> bool {
	if (iRow >= rows.size())
		return false;
	auto& row = rows[iRow];
	if (row.size() <= iColumn)
		row.resize(iColumn + 1);
	row[iColumn] = iText;
	if (static_cast<size_t>(sortColumn) == iColumn) {
		const auto selected = getSelectedRow(ioList);
		rebuild(ioList);
		ioList.selectedIndex = -1;
		if (selected)
			std::ignore = selectRow(static_cast<int64_t>(*selected), ioList);
	}
	return true;
}

void UiTable::sortBy(const int32_t iColumn, const bool iAscending, UiList& ioList) {
	const auto selected = getSelectedRow(ioList);
	sortColumn = iColumn >= 0 && static_cast<size_t>(iColumn) < columns.size() ? iColumn : -1;
	sortAscending = iAscending;
	rebuild(ioList);
	ioList.selectedIndex = -1;
	if (selected)
		std::ignore = selectRow(static_cast<int64_t>(*selected), ioList);
}

auto UiTable::toggleSort(const size_t iColumn, UiList& ioList) -> bool {
	if (iColumn >= columns.size() || !columns[iColumn].sortable)
		return false;
	const bool same = sortColumn == static_cast<int32_t>(iColumn);
	sortBy(static_cast<int32_t>(iColumn), same ? !sortAscending : true, ioList);
	return true;
}

auto UiTable::moveRow(const size_t iFrom, const size_t iTo, UiList& ioList) -> bool {
	if (iFrom >= rows.size() || iTo >= rows.size())
		return false;
	if (sortColumn < 0 && iFrom != iTo) {
		auto moved = std::move(rows[iFrom]);
		rows.erase(rows.begin() + static_cast<std::ptrdiff_t>(iFrom));
		rows.insert(rows.begin() + static_cast<std::ptrdiff_t>(iTo), std::move(moved));
		rebuild(ioList);
	}
	ioList.selectedIndex = -1;
	ioList.select(static_cast<int64_t>(iTo));
	return true;
}

auto UiTable::selectRow(const int64_t iRow, UiList& ioList) const -> bool {
	if (iRow < 0 || iRow >= static_cast<int64_t>(rows.size()) || order.size() != rows.size())
		return ioList.select(-1);
	const auto found = std::ranges::find(order, static_cast<uint32_t>(iRow));
	return ioList.select(found == order.end() ? -1 : std::distance(order.begin(), found));
}

auto UiTable::rowAt(const size_t iPosition) const -> std::optional<size_t> {
	if (iPosition < order.size())
		return order[iPosition];
	if (order.size() != rows.size() && iPosition < rows.size())
		return iPosition;
	return std::nullopt;
}

auto UiTable::getSelectedRow(const UiList& iList) const -> std::optional<size_t> {
	return iList.selectedIndex < 0 ? std::nullopt : rowAt(static_cast<size_t>(iList.selectedIndex));
}

auto UiTable::getCell(const size_t iPosition, const size_t iColumn) const -> const std::string& {
	const auto row = rowAt(iPosition);
	if (!row || iColumn >= rows[*row].size())
		return g_emptyCell;
	return rows[*row][iColumn];
}

auto UiTable::getColumnEdges(const float iWidth) const -> std::vector<float> {
	float total = 0.f;
	for (const auto& column: columns) total += std::max(column.weight, 0.f);
	std::vector<float> edges;
	edges.reserve(columns.size() + 1);
	float used = 0.f;
	for (const auto& column: columns) {
		edges.push_back(total > 0.f ? iWidth * used / total : 0.f);
		used += std::max(column.weight, 0.f);
	}
	edges.push_back(iWidth);
	return edges;
}

void UiTable::serialize(const core::Serializer& iOut) const {
	auto& emitter = iOut.getImpl()->emitter;
	emitter << core::yaml::Key << key();
	emitter << core::yaml::BeginMap;
	emitter << core::yaml::Key << "columns" << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& column: columns) {
		emitter << core::yaml::Flow << core::yaml::BeginMap;
		emitter << core::yaml::Key << "title" << core::yaml::Value << column.title;
		emitter << core::yaml::Key << "weight" << core::yaml::Value << column.weight;
		emitter << core::yaml::Key << "alignment" << core::yaml::Value
				<< std::string(magic_enum::enum_name(column.alignment));
		emitter << core::yaml::Key << "sortable" << core::yaml::Value << column.sortable;
		emitter << core::yaml::EndMap;
	}
	emitter << core::yaml::EndSeq;
	emitter << core::yaml::Key << "headerHeight" << core::yaml::Value << headerHeight;
	emitter << core::yaml::Key << "headerColor" << core::yaml::Value << headerColor;
	emitter << core::yaml::Key << "headerTextColor" << core::yaml::Value << headerTextColor;
	emitter << core::yaml::Key << "gridColor" << core::yaml::Value << gridColor;
	emitter << core::yaml::Key << "sortColumn" << core::yaml::Value << sortColumn;
	emitter << core::yaml::Key << "sortAscending" << core::yaml::Value << sortAscending;
	emitter << core::yaml::Key << "onSortCallback" << core::yaml::Value << onSortCallback;
	emitter << core::yaml::Key << "onSelectCallback" << core::yaml::Value << onSelectCallback;
	emitter << core::yaml::Key << "rows" << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& row: rows) {
		emitter << core::yaml::Flow << core::yaml::BeginSeq;
		for (const auto& cell: row) emitter << cell;
		emitter << core::yaml::EndSeq;
	}
	emitter << core::yaml::EndSeq;
	utils::emitStyleRef(emitter, style);
	emitter << core::yaml::EndMap;
}

namespace {

template<typename Node, typename Value>
void readValue(const Node& iNode, const char* iKey, Value& oValue) {
	if (const auto field = iNode[iKey]; field)
		oValue = field.template as<Value>();
}

}// namespace

void UiTable::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (const auto list = node["columns"]; list && list.isSequence()) {
		columns.clear();
		for (const auto item: list) {
			UiTableColumn column;
			readValue(item, "title", column.title);
			readValue(item, "weight", column.weight);
			readValue(item, "sortable", column.sortable);
			if (const auto alignment = item["alignment"]; alignment)
				column.alignment = magic_enum::enum_cast<data::fonts::HorizontalAlignment>(alignment.as<std::string>())
										   .value_or(column.alignment);
			columns.push_back(std::move(column));
		}
	}
	readValue(node, "headerHeight", headerHeight);
	readValue(node, "headerColor", headerColor);
	readValue(node, "headerTextColor", headerTextColor);
	readValue(node, "gridColor", gridColor);
	readValue(node, "sortColumn", sortColumn);
	readValue(node, "sortAscending", sortAscending);
	readValue(node, "onSortCallback", onSortCallback);
	readValue(node, "onSelectCallback", onSelectCallback);
	rows.clear();
	if (const auto list = node["rows"]; list && list.isSequence()) {
		for (const auto item: list) {
			std::vector<std::string> row;
			for (const auto cell: item) row.push_back(cell.as<std::string>());
			rows.push_back(std::move(row));
		}
	}
	order.clear();
	utils::readStyleRef(node, style);
}

}// namespace owl::scene::component
