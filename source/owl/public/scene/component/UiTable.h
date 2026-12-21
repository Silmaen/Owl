/**
 * @file UiTable.h
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "core/Serializer.h"
#include "data/fonts/TextLayout.h"
#include "math/vectors.h"
#include "scene/component/UiList.h"
#include "scene/component/UiStyle.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace owl::scene::component {

/**
 * @brief
 *  A column of a `UiTable`.
 */
struct OWL_API UiTableColumn {
	/// Text of the header.
	std::string title;
	/// Share of the width of the table this column takes, against the other columns.
	float weight{1.f};
	/// Placement of the cells and of the title.
	data::fonts::HorizontalAlignment alignment{data::fonts::HorizontalAlignment::Left};
	/// Whether a click on the header sorts by the column.
	bool sortable{true};

	/**
	 * @brief
	 *  Compare two columns.
	 * @param[in] iOther The other column.
	 * @return True when every field is equal.
	 */
	auto operator==(const UiTableColumn& iOther) const -> bool = default;
};

/**
 * @brief
 *  HUD widget showing a table: a header of columns, rows of cells, a click on a header sorts by its column and a click
 *  on a row selects it.
 *
 * It sits on the same entity as a `UiList`, which carries the rows (height, spacing, scrolling, selection colours,
 * the bar); adding a `UiTable` adds the list. The table holds the cells: a script fills them with `ui.table_set_rows`,
 * a scene may ship some. `UiList::selectedIndex` is a position of the sorted view; `getSelectedRow` gives the row of the
 * data it shows.
 *
 * `onSortCallback` runs when a header was clicked (it reads `_table_entity`, `_sort_column` and `_sort_ascending`,
 * 1-based column) and `onSelectCallback` when the selection changes (`_table_entity`, `_selected_row`, 1-based, in
 * the order the data was given).
 */
struct OWL_API UiTable {
	/// The columns, left to right.
	std::vector<UiTableColumn> columns{{.title = "Name", .weight = 2.f}, {.title = "Value", .weight = 1.f}};
	/// Height of the header, in reference pixels.
	float headerHeight{28.f};
	/// Colour of the header.
	math::vec4 headerColor{0.10f, 0.11f, 0.15f, 1.f};
	/// Colour of the header texts.
	math::vec4 headerTextColor{0.85f, 0.88f, 0.95f, 1.f};
	/// Colour of the lines between the columns, in the header and the rows.
	math::vec4 gridColor{1.f, 1.f, 1.f, 0.08f};
	/// Column the rows are sorted by, 0-based; -1 keeps the order of the data.
	int32_t sortColumn{-1};
	/// Whether the sort goes from the smallest to the largest.
	bool sortAscending{true};
	/// Style of the HUD theme the header follows.
	UiStyleRef style;
	/// Lua function called after a header click sorted the table.
	std::string onSortCallback;
	/// Lua function called when the selection changes.
	std::string onSelectCallback;
	/// The cells, one list per row, in the order the data was given.
	std::vector<std::vector<std::string>> rows;
	/// Data row shown at each position of the sorted view (runtime only, rebuilt by `rebuild`).
	std::vector<uint32_t> order;

	/**
	 * @brief
	 *  Replace the rows; the list takes their number, the selection is cleared, the sort is applied.
	 * @param[in] iRows The cells, one list per row.
	 * @param[in,out] ioList The list of the entity.
	 */
	void setRows(std::vector<std::vector<std::string>> iRows, UiList& ioList);

	/**
	 * @brief
	 *  Change a cell (the row grows with empty cells to reach the column).
	 * @param[in] iRow Row of the data, 0-based.
	 * @param[in] iColumn Column, 0-based.
	 * @param[in] iText The text.
	 * @param[in,out] ioList The list of the entity.
	 * @return False when the row does not exist.
	 */
	auto setCell(size_t iRow, size_t iColumn, const std::string& iText, UiList& ioList) -> bool;

	/**
	 * @brief
	 *  Sort by a column, the selected row staying selected.
	 * @param[in] iColumn Column, 0-based; -1 or a column that does not exist restores the order of the data.
	 * @param[in] iAscending Direction of the sort.
	 * @param[in,out] ioList The list of the entity.
	 */
	void sortBy(int32_t iColumn, bool iAscending, UiList& ioList);

	/**
	 * @brief
	 *  What a click on a header does: the column becomes the sort column, ascending, or its direction flips.
	 * @param[in] iColumn Column, 0-based.
	 * @param[in,out] ioList The list of the entity.
	 * @return False when the column cannot be sorted.
	 */
	auto toggleSort(size_t iColumn, UiList& ioList) -> bool;

	/**
	 * @brief
	 *  Move a row of the sorted view to another position: the data follows when the table is not sorted.
	 *
	 * With a sort column the data keeps its order (the view is the sort), only the selection moves.
	 * @param[in] iFrom Position of the row in the list, 0-based.
	 * @param[in] iTo Position it is moved to, 0-based.
	 * @param[in,out] ioList The list of the entity.
	 * @return False when a position does not exist.
	 */
	auto moveRow(size_t iFrom, size_t iTo, UiList& ioList) -> bool;

	/**
	 * @brief
	 *  Select a row of the data.
	 * @param[in] iRow Row of the data, 0-based; -1 clears the selection.
	 * @param[in,out] ioList The list of the entity.
	 * @return True when the selection changed.
	 */
	auto selectRow(int64_t iRow, UiList& ioList) const -> bool;

	/**
	 * @brief
	 *  Row of the data a position of the sorted view shows.
	 * @param[in] iPosition Position in the list, 0-based.
	 * @return The row, or nothing past the end.
	 */
	[[nodiscard]] auto rowAt(size_t iPosition) const -> std::optional<size_t>;

	/**
	 * @brief
	 *  Row of the data selected in the list.
	 * @param[in] iList The list of the entity.
	 * @return The row, or nothing without a selection.
	 */
	[[nodiscard]] auto getSelectedRow(const UiList& iList) const -> std::optional<size_t>;

	/**
	 * @brief
	 *  Text of a cell of the sorted view (empty past the cells of the row).
	 * @param[in] iPosition Position in the list, 0-based.
	 * @param[in] iColumn Column, 0-based.
	 * @return The text.
	 */
	[[nodiscard]] auto getCell(size_t iPosition, size_t iColumn) const -> const std::string&;

	/**
	 * @brief
	 *  Left edges of the columns inside a width, and the right edge of the last one.
	 * @param[in] iWidth Width of the table.
	 * @return The columns count plus one edges, from 0 to `iWidth`.
	 */
	[[nodiscard]] auto getColumnEdges(float iWidth) const -> std::vector<float>;

	/**
	 * @brief
	 *  Rebuild `order` from the rows and the sort, and give the list the number of rows.
	 * @param[in,out] ioList The list of the entity.
	 */
	void rebuild(UiList& ioList);

	/**
	 * @brief
	 *  Name of the component in the editor.
	 * @return The name.
	 */
	static auto name() noexcept -> const char* { return "UI Table"; }

	/**
	 * @brief
	 *  Key of the component in the scene file.
	 * @return The key.
	 */
	static auto key() noexcept -> const char* { return "UiTable"; }

	/**
	 * @brief
	 *  Write the component.
	 * @param[in] iOut The serializer.
	 */
	void serialize(const core::Serializer& iOut) const;

	/**
	 * @brief
	 *  Read the component.
	 * @param[in] iNode The serializer.
	 */
	void deserialize(const core::Serializer& iNode);
};

}// namespace owl::scene::component
