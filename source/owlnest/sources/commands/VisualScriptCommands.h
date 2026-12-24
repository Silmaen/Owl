/**
 * @file VisualScriptCommands.h
 * @author Silmaen
 * @date 23/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <script/visual/VisualScript.h>

#include <string>
#include <string_view>

namespace owl::nest::commands {

class CommandRegistry;

/**
 * @brief
 *  A visual script open in an editor tab, as the `vs.*` commands edit it.
 */
class VisualScriptEditor {
public:
	VisualScriptEditor() = default;

	VisualScriptEditor(const VisualScriptEditor&) = default;

	VisualScriptEditor(VisualScriptEditor&&) = default;

	auto operator=(const VisualScriptEditor&) -> VisualScriptEditor& = default;

	auto operator=(VisualScriptEditor&&) -> VisualScriptEditor& = default;

	virtual ~VisualScriptEditor();

	/**
	 * @brief
	 *  The graph as it is.
	 * @return The graph.
	 */
	[[nodiscard]] virtual auto visualScript() const -> const script::visual::VisualScript& = 0;

	/**
	 * @brief
	 *  Replace the graph, as one undo entry.
	 * @param[in] iNext The graph after the edit.
	 * @param[in] iDescription Description of the undo entry.
	 * @param[in] iMerge Whether it merges with the previous entry of the same description (a drag, typing).
	 * @return False when nothing changes.
	 */
	virtual auto applyGraph(script::visual::VisualScript iNext, const std::string& iDescription, bool iMerge)
			-> bool = 0;

	/**
	 * @brief
	 *  Width of a text on the canvas at its base size, for the edits that frame or align nodes.
	 * @param[in] iText The text.
	 * @return Its width, canvas units.
	 */
	[[nodiscard]] virtual auto measureText(std::string_view iText) const -> float = 0;
};

/**
 * @brief
 *  Register the `vs.*` commands: create a visual script, add, move, link, set and remove its nodes, and its variables.
 * @param[in,out] ioRegistry The registry.
 */
void addVisualScriptCommands(CommandRegistry& ioRegistry);

}// namespace owl::nest::commands
