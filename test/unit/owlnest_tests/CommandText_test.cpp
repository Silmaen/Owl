/**
 * @file CommandText_test.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "commands/CommandText.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <string>

using namespace owl;
using namespace owl::nest::commands;

TEST(CommandText, TrimmedRemovesSurroundingSpaces) {
	EXPECT_EQ(trimmed("  ab c  "), "ab c");
	EXPECT_EQ(trimmed("   "), "");
}

TEST(CommandText, ParseIdReadsWholeDecimal) {
	const auto id = parseId(" 42 ");
	ASSERT_TRUE(id.has_value());
	EXPECT_EQ(static_cast<uint64_t>(*id), 42u);
}

TEST(CommandText, ParseIdRejectsEmptyAndTrailingCharacters) {
	EXPECT_FALSE(parseId("").has_value());
	EXPECT_FALSE(parseId("7 x").has_value());
	EXPECT_FALSE(parseId("12ab").has_value());
}

TEST(CommandText, IdTextRoundTrips) {
	const core::UUID original{18446744073709551615ULL};
	const auto text = idText(original);
	EXPECT_EQ(text, "18446744073709551615");
	const auto back = parseId(text);
	ASSERT_TRUE(back.has_value());
	EXPECT_EQ(static_cast<uint64_t>(*back), static_cast<uint64_t>(original));
}

TEST(CommandText, ParseFloatReadsLeadingNumber) {
	EXPECT_FLOAT_EQ(parseFloat("1.5"), 1.5f);
	EXPECT_FLOAT_EQ(parseFloat("2.5abc"), 2.5f);
	EXPECT_FLOAT_EQ(parseFloat("abc"), 0.f);
}
