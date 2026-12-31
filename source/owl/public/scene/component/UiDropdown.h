/**
 * @file UiDropdown.h
 * @author Silmaen
 * @date 31/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Serializer.h"
#include "math/vectors.h"
#include "scene/component/UiStyle.h"

#include <cstdint>
#include <string>
#include <vector>

namespace owl::scene::component {
/**
 * @brief
 *  UI drop-down list widget component.
 *
 * Closed, it shows the selected option, or the placeholder, and a mark pointing down. A click or `ui_accept` while it
 * is focused opens its list under the box, on the selected option; choosing a row selects it and runs the Lua callback.
 * The selection is 0 based (-1 for none); Lua reads it 1 based, like a `UiList`.
 */
struct OWL_API UiDropdown {
	/// Texts of the options, in order.
	std::vector<std::string> options;
	/// Selected option, 0 based (-1 for none).
	int32_t selectedIndex = -1;
	/// Text shown when no option is selected.
	std::string placeholder = "Select...";
	/// Whether the drop-down takes clicks and the focus.
	bool enabled = true;
	/// Number of options shown at once in the list; the list scrolls past them.
	int32_t maxVisible = 8;
	/// Font size of the texts, in reference pixels.
	float fontSize = 14.f;
	/// Colour of the box.
	math::vec4 backgroundColor{0.2f, 0.2f, 0.2f, 1.f};
	/// Colour of the box under the mouse.
	math::vec4 hoverColor{0.3f, 0.3f, 0.3f, 1.f};
	/// Colour of the selected text and of the mark.
	math::vec4 textColor{1.f, 1.f, 1.f, 1.f};
	/// Colour of the background of the list.
	math::vec4 listColor{0.12f, 0.12f, 0.14f, 0.98f};
	/// Colour of the row of the list under the mouse or the keyboard.
	math::vec4 listHoverColor{0.2f, 0.36f, 0.62f, 1.f};
	/// Multiplier of the box and text colours while the drop-down is disabled.
	math::vec4 disabledTint{0.5f, 0.5f, 0.5f, 1.f};
	/// Look of the box: rounded corners, gradient, border, shadow, nine-slice texture.
	UiBox box;
	/// Style of the HUD theme the widget follows.
	UiStyleRef style;
	/// Lua callback name, called with `_dropdown_entity`, `_dropdown_index` (1 based) and `_dropdown_text`.
	std::string onChangeCallback;
	/// Whether the mouse is over the box this frame (runtime only, not saved).
	bool hovered = false;

	/**
	 * @brief
	 *  Get the class title.
	 * @return The display name of the component.
	 */
	static auto name() noexcept -> const char* { return "UI Dropdown"; }

	/**
	 * @brief
	 *  Get the YAML key.
	 * @return The YAML serialization key.
	 */
	static auto key() noexcept -> const char* { return "UiDropdown"; }

	/**
	 * @brief
	 *  Write this component to a YAML context.
	 * @param[in] iOut The serializer used as output.
	 */
	void serialize(const core::Serializer& iOut) const;

	/**
	 * @brief
	 *  Read this component from YAML node.
	 * @param[in] iNode The serializer wrapping the source YAML node.
	 */
	void deserialize(const core::Serializer& iNode);
};

}// namespace owl::scene::component
