/**
 * @file HudPopup.h
 * @author Silmaen
 * @date 31/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "core/UUID.h"
#include "math/vectors.h"

#include <entt/entt.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace owl::scene::ui {

/**
 * @brief
 *  One row of a menu a script opens, with the state and the behaviour a plain text row lacks.
 *
 * A row with `items` opens a submenu when it is chosen by the pointer or the keyboard. A header row shows its text
 * only and cannot be chosen. A row with `keepOpen` leaves the menu open after it runs its callback.
 */
struct OWL_API UiMenuRow {
	/// Text of the row.
	std::string text;
	/// Identifier the script gives the row, empty for none.
	std::string id;
	/// Whether the row can be chosen.
	bool enabled = true;
	/// Check state of the row, nothing when the row has no check mark.
	std::optional<bool> checked;
	/// Whether the row is a title: shown in the header colour, never chosen.
	bool header = false;
	/// Whether choosing the row keeps the menu open.
	bool keepOpen = false;
	/// Rows of the submenu this row opens, shared with the level showing them; null or empty for none.
	shared<std::vector<UiMenuRow>> items;
	/// Width of the submenu this row opens, in viewport pixels; 0 fits it to its rows.
	float width = 0.f;
};

/// Inner margin of a popup row on each side, in viewport pixels.
inline constexpr float popupRowPadding = 6.f;

/**
 * @brief
 *  The popup list shared by the drop-down widgets and the menus a script opens.
 *
 * Only one popup is open per scene. While it is open it takes the mouse and the navigation before the windows and the
 * widgets. Its rows are `items`, a row is enabled unless `enabledItems` says otherwise, and the list scrolls to keep
 * `hover` in view. The owner, when there is one, is the drop-down that opened it: the popup closes when the owner is
 * gone, hidden or disabled. A script menu has no owner and calls `callback` with the row chosen.
 */
struct OWL_API UiPopup {
	/// Whether the popup is open.
	bool open = false;
	/// Text of each row.
	std::vector<std::string> items;
	/// Whether each row is enabled, by index; empty when every row is enabled.
	std::vector<bool> enabledItems;
	/// Row under the mouse or the keyboard, -1 for none.
	int32_t hover = -1;
	/// First row shown.
	int32_t scroll = 0;
	/// Number of rows shown at once.
	int32_t maxVisible = 8;
	/// Top left corner of the popup, in Y-down viewport pixels.
	math::vec2 position{0.f, 0.f};
	/// Size of the popup, in viewport pixels.
	math::vec2 size{0.f, 0.f};
	/// Height of one row, in viewport pixels.
	float rowHeight = 24.f;
	/// Font size of the rows, in pixels.
	float fontSize = 14.f;
	/// Colour of the background.
	math::vec4 backgroundColor{0.12f, 0.12f, 0.14f, 0.98f};
	/// Colour of the row under the mouse or the keyboard.
	math::vec4 hoverColor{0.2f, 0.36f, 0.62f, 1.f};
	/// Colour of the text of an enabled row.
	math::vec4 textColor{1.f, 1.f, 1.f, 1.f};
	/// Colour of the text of a disabled row.
	math::vec4 disabledTextColor{0.5f, 0.5f, 0.5f, 1.f};
	/// Colour of the text of a header row and of its underline.
	math::vec4 headerColor{0.7f, 0.85f, 1.f, 1.f};
	/// Colour of the check mark of a checked row.
	math::vec4 checkColor{0.4f, 0.8f, 1.f, 1.f};
	/// Colour of the 1 pixel frame around the popup, none when its alpha is 0.
	math::vec4 borderColor{0.f, 0.f, 0.f, 0.f};
	/// Drop-down that opened the popup (`entt::null` for a script menu).
	entt::entity owner = entt::null;
	/// Whether `owner` belongs to the HUD asset rather than to the scene.
	bool ownerInHud = false;
	/// Lua function a script menu calls with the row chosen (`_menu_index`, `_menu_text`).
	std::string callback;
	/// Entity whose script opened the menu, its script is asked for `callback` first (0 for a scene script).
	core::UUID caller{0};
	/// Rows of a script menu, same order as `items`; empty for a drop-down.
	std::vector<UiMenuRow> rows;
	/// Submenus open over this popup, outermost first; only the root popup holds them.
	std::vector<UiPopup> submenus;
};

/**
 * @brief
 *  Place a popup under an anchor, or above it when it does not fit below, kept inside the viewport.
 * @param[in] iAnchorPosition Top left corner of the anchor, in Y-down viewport pixels.
 * @param[in] iAnchorSize Size of the anchor, in viewport pixels.
 * @param[in] iPopupSize Size of the popup, in viewport pixels.
 * @param[in] iViewport Size of the viewport, in pixels.
 * @return Top left corner of the popup, in Y-down viewport pixels.
 */
OWL_API auto placePopup(const math::vec2& iAnchorPosition, const math::vec2& iAnchorSize, const math::vec2& iPopupSize,
						const math::vec2& iViewport) -> math::vec2;

/**
 * @brief
 *  Whether a row of a popup can be chosen.
 * @param[in] iPopup The popup.
 * @param[in] iRow The row, 0 based.
 * @return False when the row is out of range or disabled.
 */
OWL_API auto isPopupRowEnabled(const UiPopup& iPopup, size_t iRow) -> bool;

/**
 * @brief
 *  Find the row shown under a point.
 * @param[in] iPopup The popup.
 * @param[in] iPoint A point in Y-down viewport pixels.
 * @return The row, 0 based, or nothing when the point is outside the rows shown (disabled rows included).
 */
OWL_API auto popupRowAt(const UiPopup& iPopup, const math::vec2& iPoint) -> std::optional<size_t>;

/**
 * @brief
 *  Move the hover to the next enabled row in a direction, wrapping at the ends, and scroll to keep it in view.
 * @param[in,out] ioPopup The popup.
 * @param[in] iStep Direction: negative to move up, positive to move down (only its sign is used).
 */
OWL_API void movePopupHover(UiPopup& ioPopup, int32_t iStep);

/**
 * @brief
 *  Fill the rows of a popup, and its items and enabled flags from them.
 *
 * A header row is never enabled.
 * @param[in,out] ioPopup The popup.
 * @param[in] iRows The rows, in display order.
 */
OWL_API void setPopupRows(UiPopup& ioPopup, std::vector<UiMenuRow> iRows);

/**
 * @brief
 *  Whether a row of a popup opens a submenu.
 * @param[in] iPopup The popup.
 * @param[in] iRow The row, 0 based.
 * @return False when the row is out of range or has no items.
 */
OWL_API auto hasSubmenu(const UiPopup& iPopup, size_t iRow) -> bool;

/**
 * @brief
 *  Left edge of the text of the rows of a popup, from the left edge of a row: the padding and the check slot.
 * @param[in] iPopup The popup; its check slot is kept when one of its rows is checked.
 * @return The offset of the text, in viewport pixels.
 */
OWL_API auto popupTextLeft(const UiPopup& iPopup) -> float;

/**
 * @brief
 *  Width that fits the longest row of a popup: its text, the check slot, and the submenu arrow of the rows opening one.
 *
 * The text is measured with the default font at the font size of the popup, half an em per character without one.
 * @param[in] iPopup The popup, its rows, font size and row height set.
 * @return The width, in viewport pixels, without any minimum or maximum.
 */
OWL_API auto fittedPopupWidth(const UiPopup& iPopup) -> float;

/**
 * @brief
 *  Open the submenu of a row of a level of the popup, and close the levels deeper than that row's level.
 *
 * Level 0 is the root popup, level n is `submenus[n - 1]`. Opening the submenu already open for the row keeps it.
 * The submenu is as wide as the row's `width` when it has one, else as wide as its rows need, and never narrower than
 * the popup holding the row; a known viewport bounds it.
 * @param[in,out] ioRoot The root popup.
 * @param[in] iLevel The level holding the row.
 * @param[in] iRow The row, 0 based.
 * @param[in] iViewport Size of the viewport, in pixels; placement is not clamped when it is empty.
 * @return False, and nothing changes, when the level does not exist or the row is disabled or has no items.
 */
OWL_API auto openSubmenu(UiPopup& ioRoot, size_t iLevel, size_t iRow, const math::vec2& iViewport) -> bool;

/**
 * @brief
 *  Close the levels deeper than a level of the popup.
 * @param[in,out] ioRoot The root popup.
 * @param[in] iLevel The level left open, 0 for the root.
 */
OWL_API void closeSubmenus(UiPopup& ioRoot, size_t iLevel);

/**
 * @brief
 *  The deepest open level of the popup, the one that takes the keyboard.
 * @param[in,out] ioRoot The root popup.
 * @return The last submenu, or the root when none is open.
 */
OWL_API auto activePopup(UiPopup& ioRoot) -> UiPopup&;

}// namespace owl::scene::ui
