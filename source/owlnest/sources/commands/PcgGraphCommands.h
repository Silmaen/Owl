/**
 * @file PcgGraphCommands.h
 * @author Silmaen
 * @date 26/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <scene/pcg/PcgGraph.h>

#include <string>

namespace owl::nest::commands {

class CommandRegistry;

/**
 * @brief
 *  A PCG graph document (`.owlpcg`) as the `pcg.*` commands edit it.
 */
class PcgGraphEditor {
public:
	PcgGraphEditor() = default;

	PcgGraphEditor(const PcgGraphEditor&) = default;

	PcgGraphEditor(PcgGraphEditor&&) = default;

	auto operator=(const PcgGraphEditor&) -> PcgGraphEditor& = default;

	auto operator=(PcgGraphEditor&&) -> PcgGraphEditor& = default;

	virtual ~PcgGraphEditor();

	/**
	 * @brief
	 *  The graph of the document.
	 * @return The graph.
	 */
	[[nodiscard]] virtual auto pcgGraph() const -> const scene::pcg::Graph& = 0;

	/**
	 * @brief
	 *  Replace the graph as one undo entry.
	 * @param[in] iNext The new graph.
	 * @param[in] iDescription Description of the undo entry.
	 * @param[in] iMerge Whether it merges with the previous entry of the same description.
	 * @return True when the graph changed.
	 */
	virtual auto applyPcgGraph(scene::pcg::Graph iNext, const std::string& iDescription, bool iMerge) -> bool = 0;
};

/**
 * @brief
 *  The graph a new `.owlpcg` starts with: a noise, a threshold and a tile output, linked.
 * @return The graph.
 */
[[nodiscard]] auto pcgStarterGraph() -> scene::pcg::Graph;

/**
 * @brief
 *  Register the `pcg.*` commands: create a PCG graph, add, move, link, set and remove its nodes.
 * @param[in,out] ioRegistry The registry.
 */
void addPcgGraphCommands(CommandRegistry& ioRegistry);

}// namespace owl::nest::commands
