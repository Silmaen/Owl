/**
 * @file CellRects.h
 * @author Silmaen
 * @date 09/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"

#include <cstdint>
#include <span>
#include <vector>

namespace owl::physics {

/**
 * @brief
 *  A rectangle of cells of a grid.
 */
struct CellRect {
	/// Column of its first cell.
	uint32_t x = 0;
	/// Row of its first cell.
	uint32_t y = 0;
	/// Number of columns.
	uint32_t columns = 1;
	/// Number of rows.
	uint32_t rows = 1;
};

/**
 * @brief
 *  Cover the solid cells of a grid with rectangles: each grows from its first free cell along the row, then down while
 *  the rows below are solid over its whole width. Every solid cell is in exactly one rectangle, in the same order on
 *  every run.
 * @param[in] iSolid One value per cell, row after row, not 0 for a solid cell.
 * @param[in] iWidth Number of columns.
 * @param[in] iHeight Number of rows.
 * @return The rectangles, by their first cell in row order.
 */
[[nodiscard]] OWL_API auto mergeCells(std::span<const uint8_t> iSolid, uint32_t iWidth, uint32_t iHeight)
		-> std::vector<CellRect>;

}// namespace owl::physics
