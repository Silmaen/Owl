/**
 * @file HudPopup.cpp
 * @author Silmaen
 * @date 31/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "scene/ui/HudPopup.h"

#include "app/Application.h"
#include "data/fonts/TextLayout.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

namespace owl::scene::ui {

namespace {

// Width of a text at a font size: its layout in the default font, half an em per character without a font.
auto measureText(const std::string& iText, const float iFontSize) -> float {
	shared<data::fonts::Font> font;
	if (app::Application::instanced())
		font = app::Application::get().getFontLibrary().getDefaultFont();
	if (!font)
		return iFontSize * 0.5f * static_cast<float>(iText.size());
	return measureTextLayout(*font, iText, data::fonts::TextLayout{.fontSize = iFontSize}).diagonal().x();
}

// Rows shown from the scroll position, at most `maxVisible` and no more than the rows left.
auto visibleCount(const UiPopup& iPopup) -> int32_t {
	const auto total = static_cast<int32_t>(iPopup.items.size());
	return std::max(0, std::min(std::max(1, iPopup.maxVisible), total - iPopup.scroll));
}

// The popup of a level: 0 is the root, n is the submenu n - 1. The level must exist.
auto levelOf(UiPopup& ioRoot, const size_t iLevel) -> UiPopup& {
	return iLevel == 0 ? ioRoot : ioRoot.submenus[iLevel - 1];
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

auto popupTextLeft(const UiPopup& iPopup) -> float {
	const bool withChecks =
			std::ranges::any_of(iPopup.rows, [](const UiMenuRow& iRow) -> bool { return iRow.checked.has_value(); });
	return popupRowPadding + (withChecks ? iPopup.rowHeight * 0.6f : 0.f);
}

auto fittedPopupWidth(const UiPopup& iPopup) -> float {
	const float arrowRoom = measureText(">", iPopup.fontSize) + popupRowPadding;
	float widest = 0.f;
	for (size_t row = 0; row < iPopup.items.size(); ++row) {
		const float arrow = hasSubmenu(iPopup, row) ? arrowRoom : 0.f;
		widest = std::max(widest, measureText(iPopup.items[row], iPopup.fontSize) + arrow);
	}
	return popupTextLeft(iPopup) + widest + popupRowPadding;
}

auto isPopupRowEnabled(const UiPopup& iPopup, const size_t iRow) -> bool {
	if (iRow >= iPopup.items.size())
		return false;
	if (iRow < iPopup.rows.size() && iPopup.rows[iRow].header)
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
	const int32_t direction = std::clamp(iStep, -1, 1);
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

void setPopupRows(UiPopup& ioPopup, std::vector<UiMenuRow> iRows) {
	ioPopup.items.clear();
	ioPopup.enabledItems.clear();
	ioPopup.items.reserve(iRows.size());
	ioPopup.enabledItems.reserve(iRows.size());
	for (const auto& row: iRows) {
		ioPopup.items.push_back(row.text);
		ioPopup.enabledItems.push_back(row.enabled && !row.header);
	}
	ioPopup.rows = std::move(iRows);
}

auto hasSubmenu(const UiPopup& iPopup, const size_t iRow) -> bool {
	return iRow < iPopup.rows.size() && iPopup.rows[iRow].items != nullptr && !iPopup.rows[iRow].items->empty();
}

auto openSubmenu(UiPopup& ioRoot, const size_t iLevel, const size_t iRow, const math::vec2& iViewport) -> bool {
	if (iLevel > ioRoot.submenus.size())
		return false;
	// The parent's values are copied before `submenus` may grow, which would invalidate the reference.
	const UiPopup& parent = levelOf(ioRoot, iLevel);
	if (!isPopupRowEnabled(parent, iRow) || !hasSubmenu(parent, iRow))
		return false;
	if (ioRoot.submenus.size() > iLevel && parent.hover == static_cast<int32_t>(iRow))
		return true;
	const math::vec2 parentPosition = parent.position;
	const math::vec2 parentSize = parent.size;
	const float rowHeight = parent.rowHeight;
	const float requestedWidth = parent.rows[iRow].width;
	const auto slot = static_cast<float>(static_cast<int32_t>(iRow) - parent.scroll);
	UiPopup child;
	child.open = true;
	child.fontSize = parent.fontSize;
	child.rowHeight = parent.rowHeight;
	child.maxVisible = parent.maxVisible;
	child.backgroundColor = parent.backgroundColor;
	child.hoverColor = parent.hoverColor;
	child.textColor = parent.textColor;
	child.disabledTextColor = parent.disabledTextColor;
	child.headerColor = parent.headerColor;
	child.checkColor = parent.checkColor;
	child.borderColor = parent.borderColor;
	child.callback = parent.callback;
	child.caller = parent.caller;
	setPopupRows(child, *parent.rows[iRow].items);
	const auto shown = static_cast<float>(std::min(static_cast<int32_t>(child.items.size()), child.maxVisible));
	float width = requestedWidth > 0.f ? requestedWidth : std::max(parentSize.x(), fittedPopupWidth(child));
	const float height = shown * rowHeight;
	float x = parentPosition.x() + parentSize.x();
	float y = parentPosition.y() + slot * rowHeight;
	if (iViewport.x() > 0.f && iViewport.y() > 0.f) {
		width = std::min(width, iViewport.x());
		if (x + width > iViewport.x())
			x = parentPosition.x() - width;
		x = std::clamp(x, 0.f, std::max(0.f, iViewport.x() - width));
		y = std::clamp(y, 0.f, std::max(0.f, iViewport.y() - height));
	}
	child.size = {width, height};
	child.position = {x, y};
	closeSubmenus(ioRoot, iLevel);
	levelOf(ioRoot, iLevel).hover = static_cast<int32_t>(iRow);
	ioRoot.submenus.push_back(std::move(child));
	return true;
}

void closeSubmenus(UiPopup& ioRoot, const size_t iLevel) {
	if (iLevel < ioRoot.submenus.size())
		ioRoot.submenus.resize(iLevel);
}

auto activePopup(UiPopup& ioRoot) -> UiPopup& { return ioRoot.submenus.empty() ? ioRoot : ioRoot.submenus.back(); }

}// namespace owl::scene::ui
