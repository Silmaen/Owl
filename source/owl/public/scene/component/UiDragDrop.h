/**
 * @file UiDragDrop.h
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "ComponentTraits.h"
#include "core/Serializer.h"
#include "math/vectors.h"

#include <string>

namespace owl::scene::component {

/**
 * @brief
 *  Drag and drop between HUD elements: a widget the mouse picks up (`dragSource`), a widget that receives what is
 *  dropped on it (`dropTarget`), or both.
 *
 * A press on a source followed by a move of a few pixels starts a drag; the HUD draws the `payload` text at the mouse
 * until the button is released. Released over a target that `accepts` the payload, `onDropCallback` of the target runs
 * and reads `_drop_source` (the widget dragged), `_drop_target`, `_drop_payload` (the text), `_drag_row` (the row of
 * the source list picked up, 1-based, 0 without one) and `_drop_row` (the row of the target list under the mouse,
 * 1-based, 0 without one). A `UiList` source drags its row under the mouse, a plain widget itself. Releasing over no
 * target does nothing; `ui.drag_cancel` cancels a drag.
 */
struct OWL_API UiDragDrop {
	/// Whether the mouse can pick the widget up.
	bool dragSource = false;
	/// Whether something can be dropped on the widget.
	bool dropTarget = false;
	/// Text carried by a drag from this widget and drawn at the mouse; the name of the widget when empty.
	std::string payload;
	/// Payload a target takes; a target with none takes every payload.
	std::string accepts;
	/// Lua function called on a target when a drag is dropped on it.
	std::string onDropCallback;
	/// Colour of the box drawn at the mouse during a drag.
	math::vec4 ghostColor{0.2f, 0.36f, 0.62f, 0.9f};

	/**
	 * @brief
	 *  Whether a target takes a payload.
	 * @param[in] iPayload The payload of the drag.
	 * @return True when the target accepts every payload or this one.
	 */
	[[nodiscard]] auto accepting(const std::string& iPayload) const -> bool {
		return dropTarget && (accepts.empty() || accepts == iPayload);
	}

	/**
	 * @brief
	 *  Get the class title.
	 * @return The class title.
	 */
	static auto name() noexcept -> const char* { return "UI Drag Drop"; }

	/**
	 * @brief
	 *  Get the YAML key for this component.
	 * @return The YAML key.
	 */
	static auto key() noexcept -> const char* { return "UiDragDrop"; }

	/**
	 * @brief
	 *  Write the component.
	 * @param[in] iOut The serializer.
	 */
	void serialize(const core::Serializer& iOut) const;

	/**
	 * @brief
	 *  Read the component.
	 * @param[in] iNode The serializer.
	 */
	void deserialize(const core::Serializer& iNode);
};

}// namespace owl::scene::component
