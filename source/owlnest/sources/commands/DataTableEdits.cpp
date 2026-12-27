/**
 * @file DataTableEdits.cpp
 * @author Silmaen
 * @date 26/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "DataTableEdits.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <ranges>
#include <utility>

namespace owl::nest::commands {

using data::table::DataTable;
using data::table::Row;

auto sortedRows(const std::span<const size_t> iIndices, const size_t iCount) -> std::vector<size_t> {
	std::vector<size_t> sorted;
	for (const auto index: iIndices)
		if (index < iCount)
			sorted.push_back(index);
	std::ranges::sort(sorted);
	const auto [first, last] = std::ranges::unique(sorted);
	sorted.erase(first, last);
	return sorted;
}

auto removeTableRows(const DataTable& iTable, const std::span<const size_t> iIndices) -> std::optional<DataTable> {
	const auto indices = sortedRows(iIndices, iTable.rows.size());
	if (indices.empty())
		return std::nullopt;
	auto next = iTable;
	for (const auto index: indices | std::views::reverse)
		next.rows.erase(next.rows.begin() + static_cast<std::ptrdiff_t>(index));
	return next;
}

auto duplicateTableRows(const DataTable& iTable, const std::span<const size_t> iIndices) -> std::optional<RowsEdit> {
	const auto indices = sortedRows(iIndices, iTable.rows.size());
	if (indices.empty())
		return std::nullopt;
	RowsEdit edit{.table = iTable, .selection = {}};
	const auto insertAt = indices.back() + 1;
	std::vector<Row> copies;
	for (const auto index: indices) {
		auto copy = iTable.rows[index];
		for (uint32_t counter = 2;; ++counter) {
			copy.key = std::format("{}_{}", iTable.rows[index].key, counter);
			if (!edit.table.findRow(copy.key) &&
				std::ranges::none_of(copies, [&](const Row& iOther) -> bool { return iOther.key == copy.key; }))
				break;
		}
		copies.push_back(std::move(copy));
	}
	edit.table.rows.insert(edit.table.rows.begin() + static_cast<std::ptrdiff_t>(insertAt), copies.begin(),
						   copies.end());
	for (size_t i = 0; i < copies.size(); ++i) edit.selection.push_back(insertAt + i);
	return edit;
}

auto moveTableRows(const DataTable& iTable, const std::span<const size_t> iIndices, const bool iDown)
		-> std::optional<RowsEdit> {
	const auto indices = sortedRows(iIndices, iTable.rows.size());
	if (indices.empty() || (iDown && indices.back() + 1 >= iTable.rows.size()) || (!iDown && indices.front() == 0))
		return std::nullopt;
	RowsEdit edit{.table = iTable, .selection = {}};
	if (iDown) {
		for (const auto index: indices | std::views::reverse) {
			std::swap(edit.table.rows[index], edit.table.rows[index + 1]);
			edit.selection.push_back(index + 1);
		}
	} else {
		for (const auto index: indices) {
			std::swap(edit.table.rows[index], edit.table.rows[index - 1]);
			edit.selection.push_back(index - 1);
		}
	}
	return edit;
}

}// namespace owl::nest::commands
