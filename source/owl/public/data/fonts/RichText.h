/**
 * @file RichText.h
 * @author Silmaen
 * @date 29/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "math/vectors.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace owl::data::fonts {

/// Character laid out in the place of an inline icon: about one em wide, never drawn itself.
constexpr char g_richIconPlaceholder = 'M';

/**
 * @brief
 *  A run of a rich text with one style: its bytes in the plain text and how they are drawn.
 */
struct OWL_API RichSpan {
	/// First byte of the run in the plain text.
	size_t begin = 0;
	/// Byte past the end of the run.
	size_t end = 0;
	/// Colour of the run, the colour of the text when none.
	std::optional<math::vec4> color;
	/// Drawn thicker.
	bool bold = false;
	/// Drawn slanted.
	bool italic = false;
	/// Texture reference of an inline icon drawn in the place of the run (one placeholder character); empty for text.
	std::string icon;
	/// Key of a link the run belongs to, given to `on_text_link`; empty for none.
	std::string link;
};

/**
 * @brief
 *  A text with its markup read: the characters to lay out and the runs that style them.
 */
struct OWL_API RichText {
	/// The text without its tags, an icon standing as one `g_richIconPlaceholder`.
	std::string plain;
	/// The runs, in order, covering the plain text whole.
	std::vector<RichSpan> spans;

	/**
	 * @brief
	 *  The run holding a byte of the plain text.
	 * @param[in] iOffset The byte.
	 * @return The run, null past the end.
	 */
	[[nodiscard]] auto getSpanAt(size_t iOffset) const -> const RichSpan*;
};

/**
 * @brief
 *  Read the markup of a text, tags in angle brackets: `b` bold, `i` italic, `color=#rrggbb` (or `#rrggbbaa`, or
 *  `r,g,b[,a]` from 0 to 1) a colour, each closed by the same name after a slash; `icon=reference` an inline image,
 *  `link=key` a link up to `/link`. Two opening brackets write one; a tag Owl does not know stays as text.
 * @param[in] iMarkup The text with its tags.
 * @return The plain text and its runs.
 */
[[nodiscard]] OWL_API auto parseRichText(std::string_view iMarkup) -> RichText;

}// namespace owl::data::fonts
