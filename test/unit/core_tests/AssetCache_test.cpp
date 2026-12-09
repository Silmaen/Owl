/**
 * @file AssetCache_test.cpp
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Core.h>
#include <data/assets/AssetCache.h>

#include <filesystem>
#include <optional>
#include <string>

using namespace owl;

namespace {

struct Note {
	std::string text;
	static inline int s_reads = 0;
	static auto load(const std::filesystem::path& iPath) -> std::optional<Note> {
		++s_reads;
		if (iPath.string() == "missing.txt")
			return std::nullopt;
		return Note{.text = iPath.string()};
	}
};

}// namespace

TEST(AssetCache, ReadsEachAssetOnce) {
	Note::s_reads = 0;
	data::assets::AssetCache<Note> cache;
	const auto first = cache.get("a.txt");
	ASSERT_NE(first, nullptr);
	EXPECT_EQ(first->text, "a.txt");
	EXPECT_EQ(cache.get("a.txt"), first);
	EXPECT_EQ(cache.getLoadCount(), 1u);
	EXPECT_EQ(Note::s_reads, 1);
}

TEST(AssetCache, CachesAFailedLoad) {
	Note::s_reads = 0;
	data::assets::AssetCache<Note> cache;
	EXPECT_EQ(cache.get("missing.txt"), nullptr);
	EXPECT_EQ(cache.get("missing.txt"), nullptr);
	EXPECT_EQ(Note::s_reads, 1);
	EXPECT_EQ(cache.size(), 1u);
	EXPECT_EQ(cache.get(""), nullptr);
	EXPECT_EQ(cache.size(), 1u);
}

TEST(AssetCache, InvalidateSetAndClear) {
	data::assets::AssetCache<Note> cache;
	const auto first = cache.get("a.txt");
	cache.invalidate("a.txt");
	EXPECT_NE(cache.get("a.txt"), first);
	EXPECT_EQ(cache.getLoadCount(), 2u);
	cache.set("a.txt", mkShared<const Note>(Note{.text = "edited"}));
	EXPECT_EQ(cache.get("a.txt")->text, "edited");
	cache.clear();
	EXPECT_EQ(cache.size(), 0u);
}
