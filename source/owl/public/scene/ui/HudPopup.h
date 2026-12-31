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
	/// Drop-down that opened the popup (`entt::null` for a script menu).
	entt::entity owner = entt::null;
	/// Whether `owner` belongs to the HUD asset rather than to the scene.
	bool ownerInHud = false;
	/// Lua function a script menu calls with the row chosen (`_menu_index`, `_menu_text`).
	std::string callback;
	/// Entity whose script opened the menu, its script is asked for `callback` first (0 for a scene script).
	core::UUID caller{0};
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

}// namespace owl::scene::ui
