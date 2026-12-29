/**
 * @file RichText_test.cpp
 * @author Silmaen
 * @date 29/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <data/fonts/RichText.h>

#include <string>

using namespace owl;
using namespace owl::data::fonts;

TEST(RichText, PlainTextIsOneSpan) {
	const auto text = parseRichText("hello");
	EXPECT_EQ(text.plain, "hello");
	ASSERT_EQ(text.spans.size(), 1u);
	EXPECT_FALSE(text.spans[0].bold);
	EXPECT_FALSE(text.spans[0].color.has_value());
}

TEST(RichText, TagsStyleTheirRuns) {
	const auto text = parseRichText("a<b>bold</b> <i>it</i><color=#ff0000>red</color>");
	EXPECT_EQ(text.plain, "abold itred");
	ASSERT_EQ(text.spans.size(), 5u);
	EXPECT_TRUE(text.getSpanAt(1)->bold);
	EXPECT_FALSE(text.getSpanAt(5)->bold);
	EXPECT_TRUE(text.getSpanAt(6)->italic);
	const auto& red = text.getSpanAt(8)->color;
	ASSERT_TRUE(red.has_value());
	EXPECT_FLOAT_EQ(red->x(), 1.f);
	EXPECT_FLOAT_EQ(red->y(), 0.f);
	EXPECT_EQ(text.getSpanAt(11), nullptr);
}

TEST(RichText, ColoursNestAndReadDecimals) {
	const auto text = parseRichText("<color=0,1,0>g<color=#0000ff80>b</color>g</color>");
	EXPECT_EQ(text.plain, "gbg");
	EXPECT_FLOAT_EQ(text.getSpanAt(0)->color->y(), 1.f);
	EXPECT_NEAR(text.getSpanAt(1)->color->w(), 128.f / 255.f, 1e-5f);
	EXPECT_FLOAT_EQ(text.getSpanAt(2)->color->y(), 1.f);
}

TEST(RichText, IconsAndLinks) {
	const auto text = parseRichText("<link=shop>buy <icon=coin.png></link>!");
	EXPECT_EQ(text.plain, std::string{"buy "} + g_richIconPlaceholder + "!");
	EXPECT_EQ(text.getSpanAt(0)->link, "shop");
	EXPECT_EQ(text.getSpanAt(4)->icon, "coin.png");
	EXPECT_EQ(text.getSpanAt(4)->link, "shop");
	EXPECT_TRUE(text.getSpanAt(5)->link.empty());
}

TEST(RichText, UnknownTagsAndEscapesStayText) {
	EXPECT_EQ(parseRichText("a <u>b</u> <<b> c").plain, "a <u>b</u> <b> c");
	EXPECT_EQ(parseRichText("<color=nope>x").plain, "<color=nope>x");
	EXPECT_EQ(parseRichText("open <b").plain, "open <b");
}
