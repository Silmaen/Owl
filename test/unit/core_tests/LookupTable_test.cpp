/**
 * @file LookupTable_test.cpp
 * @author Silmaen
 * @date 09/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/utils/LookupTable.h>

#include <array>
#include <string_view>
#include <vector>

namespace {

struct Entry {
	std::string_view name;
	int value = 0;
};

constexpr std::array<Entry, 3> g_Table{
		{{.name = "one", .value = 1}, {.name = "two", .value = 2}, {.name = "two", .value = 3}}};

}// namespace

TEST(LookupTable, FindsTheFirstMatchingEntry) {
	const auto* found = owl::core::utils::findEntry(g_Table, std::string_view{"two"}, &Entry::name);
	ASSERT_NE(found, nullptr);
	EXPECT_EQ(found->value, 2);
	EXPECT_EQ(owl::core::utils::findEntry(g_Table, std::string_view{"three"}, &Entry::name), nullptr);
}

TEST(LookupTable, WorksAtCompileTime) {
	static_assert(owl::core::utils::findEntry(g_Table, 3, &Entry::value)->name == "two");
	static_assert(owl::core::utils::findEntry(g_Table, 9, &Entry::value) == nullptr);
	SUCCEED();
}

TEST(LookupTable, GivesAWritableEntryOfAMutableTable) {
	std::vector<Entry> table{{.name = "a", .value = 1}, {.name = "b", .value = 2}};
	auto* found = owl::core::utils::findEntry(table, 2, &Entry::value);
	ASSERT_NE(found, nullptr);
	found->value = 20;
	EXPECT_EQ(table[1].value, 20);
	std::vector<Entry> empty;
	EXPECT_EQ(owl::core::utils::findEntry(empty, 1, &Entry::value), nullptr);
}
