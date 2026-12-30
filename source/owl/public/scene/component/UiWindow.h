/**
 * @file UiWindow.h
 * @author Silmaen
 * @date 15/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Serializer.h"
#include "math/vectors.h"
#include "scene/component/UiStyle.h"

#include <string>

namespace owl::scene::component {
/**
 * @brief
 *  HUD window: a panel with a title bar that the player drags, raises by clicking, resizes, folds and closes.
 *
 * The window rectangle (`UiRect`) includes the title bar. Its children are laid out in the content area under the bar
 * and clipped to it. A window stays inside the screen, blocks the mouse for the world and the widgets under it, and is
 * drawn after the windows below it (its rank in the `Renderer2D` sort key), so it covers their text. Closing hides the entity (`Visibility`); a script
 * shows it again with `ui.set_visible`. A modal window, while shown, keeps the focus and lets the mouse reach nothing
 * outside it, the other windows included.
 */
struct OWL_API UiWindow {
	/// Text of the title bar.
	std::string title = "Window";
	/// Height of the title bar, in reference pixels.
	float titleBarHeight = 24.f;
	/// Font size of the title, in reference pixels.
	float titleFontSize = 14.f;
	/// Colour of the window body.
	math::vec4 bodyColor{0.12f, 0.13f, 0.16f, 0.95f};
	/// Colour of the title bar.
	math::vec4 titleColor{0.20f, 0.30f, 0.50f, 1.f};
	/// Colour of the title text and of the close mark.
	math::vec4 titleTextColor{1.f, 1.f, 1.f, 1.f};
	/// Look of the box: rounded corners, gradient, border, shadow, nine-slice texture.
	UiBox box;
	/// Style of the HUD theme the widget follows.
	UiStyleRef style;
	/// Whether the title bar drags the window.
	bool draggable = true;
	/// Whether the title bar shows a close button.
	bool closable = true;
	/// Whether a grip in the bottom-right corner resizes the window.
	bool resizable = false;
	/// Smallest size the grip gives the window, in reference pixels (never less than the title bar).
	math::vec2 minSize{120.f, 60.f};
	/// Whether the title bar shows a button folding the window to its bar.
	bool collapsible = false;
	/// Whether the window is folded: only its title bar shows, its children are neither drawn nor reached.
	bool collapsed = false;
	/// Whether the window, while shown, is a dialog: the mouse and the focus reach nothing else.
	bool modal = false;
	/// Lua function called when the close button is pressed (before the window is hidden).
	std::string onCloseCallback;
	/// Lua function called when a drag of the title bar ends, with the place in `_window_x` and `_window_y`.
	std::string onMoveCallback;
	/// Lua function called when a drag of the grip ends, with the size in `_window_width` and `_window_height`.
	std::string onResizeCallback;
	/// Lua function called when the fold button is pressed, with the new state in `_window_collapsed`.
	std::string onCollapseCallback;

	/**
	 * @brief
	 *  Get the class title.
	 * @return The class title.
	 */
	static auto name() noexcept -> const char* { return "UI Window"; }

	/**
	 * @brief
	 *  Get the YAML key for this component.
	 * @return The YAML key.
	 */
	static auto key() noexcept -> const char* { return "UiWindow"; }

	/**
	 * @brief
	 *  Write this component to a YAML context.
	 * @param[in] iOut The YAML context.
	 */
	void serialize(const core::Serializer& iOut) const;

	/**
	 * @brief
	 *  Read this component from YAML node.
	 * @param[in] iNode The YAML node to read.
	 */
	void deserialize(const core::Serializer& iNode);
};

}// namespace owl::scene::component
