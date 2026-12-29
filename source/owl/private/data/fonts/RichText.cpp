/**
 * @file RichText.cpp
 * @author Silmaen
 * @date 29/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "data/fonts/RichText.h"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace owl::data::fonts {

namespace {

// The style the open tags give, a span of it once text follows.
struct Style {
	std::optional<math::vec4> color;
	bool bold = false;
	bool italic = false;
	std::string link;
};

auto parseHex(const std::string_view iText) -> std::optional<math::vec4> {
	if (iText.size() != 6 && iText.size() != 8)
		return std::nullopt;
	math::vec4 color{1.f, 1.f, 1.f, 1.f};
	for (size_t channel = 0; channel * 2 < iText.size(); ++channel) {
		uint32_t value = 0;
		const auto* first = iText.data() + channel * 2;
		if (const auto [end, error] = std::from_chars(first, first + 2, value, 16);
			error != std::errc{} || end != first + 2)
			return std::nullopt;
		color[channel] = static_cast<float>(value) / 255.f;
	}
	return color;
}

auto parseColor(const std::string_view iText) -> std::optional<math::vec4> {
	if (iText.starts_with('#'))
		return parseHex(iText.substr(1));
	math::vec4 color{1.f, 1.f, 1.f, 1.f};
	size_t channel = 0;
	for (const auto part: std::views::split(iText, ',')) {
		if (channel == 4)
			return std::nullopt;
		std::string_view number{part.begin(), part.end()};
		while (!number.empty() && number.front() == ' ') number.remove_prefix(1);
		float value = 0.f;
		if (const auto [end, error] = std::from_chars(number.data(), number.data() + number.size(), value);
			error != std::errc{})
			return std::nullopt;
		color[channel++] = std::clamp(value, 0.f, 1.f);
	}
	return channel >= 3 ? std::optional{color} : std::nullopt;
}

void closeSpan(RichText& ioText, const Style& iStyle, const size_t iStart) {
	if (ioText.plain.size() <= iStart)
		return;
	ioText.spans.push_back({.begin = iStart,
							.end = ioText.plain.size(),
							.color = iStyle.color,
							.bold = iStyle.bold,
							.italic = iStyle.italic,
							.icon = {},
							.link = iStyle.link});
}

}// namespace

auto RichText::getSpanAt(const size_t iOffset) const -> const RichSpan* {
	// The runs follow each other in order: the last one starting at or before the byte holds it, if any does.
	const auto after = std::ranges::upper_bound(spans, iOffset, {}, &RichSpan::begin);
	if (after == spans.begin())
		return nullptr;
	const auto& span = *std::prev(after);
	return iOffset < span.end ? &span : nullptr;
}

// NOLINTNEXTLINE(readability-function-cognitive-complexity) One pass over the tags, each a short branch.
auto parseRichText(const std::string_view iMarkup) -> RichText {
	RichText text;
	Style style;
	std::vector<std::optional<math::vec4>> colors;
	size_t start = 0;
	size_t index = 0;
	while (index < iMarkup.size()) {
		const char character = iMarkup[index];
		if (character != '<') {
			text.plain.push_back(character);
			++index;
			continue;
		}
		if (index + 1 < iMarkup.size() && iMarkup[index + 1] == '<') {
			text.plain.push_back('<');
			index += 2;
			continue;
		}
		const size_t close = iMarkup.find('>', index);
		if (close == std::string_view::npos) {
			text.plain.append(iMarkup.substr(index));
			break;
		}
		const std::string_view tag = iMarkup.substr(index + 1, close - index - 1);
		Style next = style;
		bool known = true;
		bool icon = false;
		if (tag == "b")
			next.bold = true;
		else if (tag == "/b")
			next.bold = false;
		else if (tag == "i")
			next.italic = true;
		else if (tag == "/i")
			next.italic = false;
		else if (tag.starts_with("color=")) {
			const auto color = parseColor(tag.substr(6));
			known = color.has_value();
			if (known) {
				colors.push_back(style.color);
				next.color = color;
			}
		} else if (tag == "/color") {
			next.color = colors.empty() ? std::nullopt : colors.back();
			if (!colors.empty())
				colors.pop_back();
		} else if (tag.starts_with("link="))
			next.link = std::string{tag.substr(5)};
		else if (tag == "/link")
			next.link.clear();
		else if (tag.starts_with("icon=") && tag.size() > 5)
			icon = true;
		else
			known = false;
		if (!known) {
			text.plain.append(iMarkup.substr(index, close - index + 1));
			index = close + 1;
			continue;
		}
		closeSpan(text, style, start);
		if (icon) {
			const size_t at = text.plain.size();
			text.plain.push_back(g_richIconPlaceholder);
			text.spans.push_back({.begin = at,
								  .end = at + 1,
								  .color = std::nullopt,
								  .bold = false,
								  .italic = false,
								  .icon = std::string{tag.substr(5)},
								  .link = style.link});
		}
		style = next;
		start = text.plain.size();
		index = close + 1;
	}
	closeSpan(text, style, start);
	return text;
}

}// namespace owl::data::fonts
