/**
 * @file UiCheckbox.h
 * @author Silmaen
 * @date 31/12/2026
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
 *  UI check box widget component.
 *
 * A box with a label, checked or unchecked by a click or by `ui_accept` while focused. With a `group` it is a radio
 * button: checking it unchecks the other check boxes of the same group in the scene. The Lua callback receives the
 * entity and the new state.
 */
struct OWL_API UiCheckbox {
	/// Text shown right of the box.
	std::string label;
	/// Whether the box is checked.
	bool checked = false;
	/// Whether the box takes clicks and the focus.
	bool enabled = true;
	/// Radio group name, empty for an independent check box.
	std::string group;
	/// Side of the box, in reference pixels.
	float boxSize = 18.f;
	/// Gap between the box and the label, in reference pixels.
	float spacing = 8.f;
	/// Font size of the label, in reference pixels.
	float fontSize = 14.f;
	/// Colour of the box when unchecked.
	math::vec4 boxColor{0.2f, 0.2f, 0.2f, 1.f};
	/// Colour of the box when unchecked and under the mouse.
	math::vec4 hoverColor{0.3f, 0.3f, 0.3f, 1.f};
	/// Colour of the box when checked.
	math::vec4 checkedColor{0.2f, 0.45f, 0.8f, 1.f};
	/// Colour of the mark inside a checked box.
	math::vec4 markColor{1.f, 1.f, 1.f, 1.f};
	/// Colour of the label.
	math::vec4 textColor{1.f, 1.f, 1.f, 1.f};
	/// Multiplier of the box and label colours while the box is disabled.
	math::vec4 disabledTint{0.5f, 0.5f, 0.5f, 1.f};
	/// Look of the box: rounded corners, gradient, border, shadow, nine-slice texture.
	UiBox box;
	/// Style of the HUD theme the widget follows.
	UiStyleRef style;
	/// Lua callback name, called with `_checkbox_entity` and `_checkbox_checked` when the state changes.
	std::string onChangeCallback;
	/// Whether the mouse is over the box this frame (runtime only, not saved).
	bool hovered = false;

	/**
	 * @brief
	 *  Get the class title.
	 * @return The display name of the component.
	 */
	static auto name() noexcept -> const char* { return "UI Checkbox"; }

	/**
	 * @brief
	 *  Get the YAML key.
	 * @return The YAML serialization key.
	 */
	static auto key() noexcept -> const char* { return "UiCheckbox"; }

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
