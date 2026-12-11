/**
 * @file CellRects_test.cpp
 * @author Silmaen
 * @date 09/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include "physics/CellRects.h"

#include <cstddef>
#include <cstdint>
#include <vector>

using namespace owl::physics;

TEST(CellRects, AFullGridIsOneRectangle) {
	const std::vector<uint8_t> solid(12, 1);
	const auto rects = mergeCells(solid, 4, 3);
	ASSERT_EQ(rects.size(), 1U);
	EXPECT_EQ(rects[0].columns, 4U);
	EXPECT_EQ(rects[0].rows, 3U);
}

TEST(CellRects, EverySolidCellIsCoveredOnce) {
	// 1 1 0 1
	// 1 1 0 1
	// 0 1 1 1
	const std::vector<uint8_t> solid{1, 1, 0, 1, 1, 1, 0, 1, 0, 1, 1, 1};
	const auto rects = mergeCells(solid, 4, 3);
	std::vector<int> covered(solid.size(), 0);
	for (const auto& rect: rects)
		for (uint32_t y = rect.y; y < rect.y + rect.rows; ++y)
			for (uint32_t x = rect.x; x < rect.x + rect.columns; ++x) ++covered[(static_cast<size_t>(y) * 4) + x];
	for (size_t index = 0; index < solid.size(); ++index) EXPECT_EQ(covered[index], solid[index] != 0 ? 1 : 0) << index;
	ASSERT_EQ(rects.size(), 3U);
	EXPECT_EQ(rects[0].columns, 2U);
	EXPECT_EQ(rects[0].rows, 2U);
	EXPECT_EQ(rects[1].x, 3U);
	EXPECT_EQ(rects[1].rows, 3U);
}

TEST(CellRects, AnEmptyOrShortGridGivesNothing) {
	EXPECT_TRUE(mergeCells(std::vector<uint8_t>(6, 0), 3, 2).empty());
	EXPECT_TRUE(mergeCells(std::vector<uint8_t>(2, 1), 3, 2).empty());
}
