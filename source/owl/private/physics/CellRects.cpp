/**
 * @file CellRects.cpp
 * @author Silmaen
 * @date 09/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "CellRects.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace owl::physics {

auto mergeCells(const std::span<const uint8_t> iSolid, const uint32_t iWidth, const uint32_t iHeight)
		-> std::vector<CellRect> {
	std::vector<CellRect> rects;
	if (iSolid.size() < static_cast<size_t>(iWidth) * iHeight)
		return rects;
	std::vector<uint8_t> taken(iSolid.size(), 0);
	const auto free = [&](const uint32_t iX, const uint32_t iY) -> bool {
		const size_t index = (static_cast<size_t>(iY) * iWidth) + iX;
		return iSolid[index] != 0 && taken[index] == 0;
	};
	for (uint32_t y = 0; y < iHeight; ++y) {
		for (uint32_t x = 0; x < iWidth; ++x) {
			if (!free(x, y))
				continue;
			uint32_t columns = 1;
			while (x + columns < iWidth && free(x + columns, y)) ++columns;
			uint32_t rows = 1;
			const auto rowFree = [&](const uint32_t iRow) -> bool {
				for (uint32_t column = x; column < x + columns; ++column)
					if (!free(column, iRow))
						return false;
				return true;
			};
			while (y + rows < iHeight && rowFree(y + rows)) ++rows;
			for (uint32_t row = y; row < y + rows; ++row)
				for (uint32_t column = x; column < x + columns; ++column)
					taken[(static_cast<size_t>(row) * iWidth) + column] = 1;
			rects.push_back({.x = x, .y = y, .columns = columns, .rows = rows});
		}
	}
	return rects;
}

}// namespace owl::physics
