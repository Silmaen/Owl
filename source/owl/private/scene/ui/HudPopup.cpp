/**
 * @file HudPopup.cpp
 * @author Silmaen
 * @date 31/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "scene/ui/HudPopup.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace owl::scene::ui {

namespace {

// Rows shown from the scroll position, at most `maxVisible` and no more than the rows left.
auto visibleCount(const UiPopup& iPopup) -> int32_t {
	const auto total = static_cast<int32_t>(iPopup.items.size());
	return std::max(0, std::min(std::max(1, iPopup.maxVisible), total - iPopup.scroll));
}

// Scroll the list so that the hovered row is shown, staying inside the list.
void keepHoverVisible(UiPopup& ioPopup) {
	const int32_t visible = std::max(1, ioPopup.maxVisible);
	const auto total = static_cast<int32_t>(ioPopup.items.size());
	if (ioPopup.hover < ioPopup.scroll)
		ioPopup.scroll = ioPopup.hover;
	else if (ioPopup.hover >= ioPopup.scroll + visible)
		ioPopup.scroll = ioPopup.hover - visible + 1;
	ioPopup.scroll = std::clamp(ioPopup.scroll, 0, std::max(0, total - visible));
}

}// namespace

auto placePopup(const math::vec2& iAnchorPosition, const math::vec2& iAnchorSize, const math::vec2& iPopupSize,
				const math::vec2& iViewport) -> math::vec2 {
	const float below = iAnchorPosition.y() + iAnchorSize.y();
	const float above = iAnchorPosition.y() - iPopupSize.y();
	const bool fitsBelow = below + iPopupSize.y() <= iViewport.y();
	const bool fitsAbove = above >= 0.f;
	const float y = !fitsBelow && fitsAbove ? above : below;
	const float x = std::clamp(iAnchorPosition.x(), 0.f, std::max(0.f, iViewport.x() - iPopupSize.x()));
	return {x, std::clamp(y, 0.f, std::max(0.f, iViewport.y() - iPopupSize.y()))};
}

auto isPopupRowEnabled(const UiPopup& iPopup, const size_t iRow) -> bool {
	if (iRow >= iPopup.items.size())
		return false;
	return iPopup.enabledItems.empty() || iRow >= iPopup.enabledItems.size() || iPopup.enabledItems[iRow];
}

auto popupRowAt(const UiPopup& iPopup, const math::vec2& iPoint) -> std::optional<size_t> {
	if (iPopup.rowHeight <= 0.f || iPopup.items.empty())
		return std::nullopt;
	const float dx = iPoint.x() - iPopup.position.x();
	const float dy = iPoint.y() - iPopup.position.y();
	if (dx < 0.f || dx >= iPopup.size.x() || dy < 0.f)
		return std::nullopt;
	const auto slot = static_cast<int32_t>(dy / iPopup.rowHeight);
	if (slot >= visibleCount(iPopup))
		return std::nullopt;
	return static_cast<size_t>(iPopup.scroll + slot);
}

void movePopupHover(UiPopup& ioPopup, const int32_t iStep) {
	const auto count = static_cast<int32_t>(ioPopup.items.size());
	const int32_t direction = iStep > 0 ? 1 : (iStep < 0 ? -1 : 0);
	if (count == 0 || direction == 0)
		return;
	int32_t current = ioPopup.hover;
	if (current < 0 || current >= count)
		current = direction > 0 ? -1 : count;
	for (int32_t step = 1; step <= count; ++step) {
		const int32_t candidate = ((current + direction * step) % count + count) % count;
		if (isPopupRowEnabled(ioPopup, static_cast<size_t>(candidate))) {
			ioPopup.hover = candidate;
			keepHoverVisible(ioPopup);
			return;
		}
	}
	ioPopup.hover = -1;
}

}// namespace owl::scene::ui
