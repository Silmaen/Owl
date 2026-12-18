/**
 * @file TilesetMalformed_test.cpp
 * @author Silmaen
 * @date 17/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "NullRenderer.h"
#include "testHelper.h"

#include <core/Log.h>
#include <scene/Tileset.h>

#include <format>
#include <string>
#include <tuple>

using owl::scene::Tileset;

TEST(TilesetMalformed, AValueOfTheWrongTypeIsRefused) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	Tileset tileset;
	tileset.columns = 3;
	EXPECT_FALSE(tileset.deserializeFromString(owl::test::nullRenderer(), "Tileset: t\ncolumns: 2&\nrows: 1\n"));
	EXPECT_EQ(tileset.columns, 3u);
}

TEST(TilesetMalformed, AnOversizedGridIsRefused) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	Tileset tileset;
	EXPECT_FALSE(tileset.deserializeFromString(owl::test::nullRenderer(), "Tileset: t\ncolumns: 65536\nrows: 65536\n"));
	EXPECT_TRUE(tileset.deserializeFromString(owl::test::nullRenderer(), "Tileset: t\ncolumns: 4\nrows: 2\n"));
	EXPECT_EQ(tileset.tiles.size(), 8u);
}

TEST(TilesetMalformed, ATextureNameTooLongForTheSystemIsMissing) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	Tileset tileset;
	const std::string text = std::format("Tileset: t\ntexture: {}.png\ncolumns: 1\nrows: 1\n", std::string(5000, 'g'));
	EXPECT_NO_THROW(std::ignore = tileset.deserializeFromString(owl::test::nullRenderer(), text));
}
