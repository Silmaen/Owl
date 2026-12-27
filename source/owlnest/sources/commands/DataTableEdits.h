/**
 * @file DataTableEdits.h
 * @author Silmaen
 * @date 26/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <data/table/DataTable.h>

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace owl::nest::commands {

/**
 * @brief
 *  A table after an edit of its rows, with the rows to select.
 */
struct RowsEdit {
	/// The table after the edit.
	data::table::DataTable table;
	/// Indices of the rows to select.
	std::vector<size_t> selection;
};

/**
 * @brief
 *  The indices of existing rows, sorted, each once.
 * @param[in] iIndices The indices given.
 * @param[in] iCount The number of rows.
 * @return The indices below the count, sorted and unique.
 */
[[nodiscard]] auto sortedRows(std::span<const size_t> iIndices, size_t iCount) -> std::vector<size_t>;

/**
 * @brief
 *  The table without some rows.
 * @param[in] iTable The table.
 * @param[in] iIndices The rows removed.
 * @return The table, nothing when no index names a row.
 */
[[nodiscard]] auto removeTableRows(const data::table::DataTable& iTable, std::span<const size_t> iIndices)
		-> std::optional<data::table::DataTable>;

/**
 * @brief
 *  The table with a copy of some rows after the last of them, each copy keyed `<key>_<n>`.
 * @param[in] iTable The table.
 * @param[in] iIndices The rows copied.
 * @return The table and the copies, nothing when no index names a row.
 */
[[nodiscard]] auto duplicateTableRows(const data::table::DataTable& iTable, std::span<const size_t> iIndices)
		-> std::optional<RowsEdit>;

/**
 * @brief
 *  The table with some rows moved one place up or down.
 * @param[in] iTable The table.
 * @param[in] iIndices The rows moved.
 * @param[in] iDown Whether they move down.
 * @return The table and the rows moved, nothing when they cannot move.
 */
[[nodiscard]] auto moveTableRows(const data::table::DataTable& iTable, std::span<const size_t> iIndices, bool iDown)
		-> std::optional<RowsEdit>;

}// namespace owl::nest::commands
