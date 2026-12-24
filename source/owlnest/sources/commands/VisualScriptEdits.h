/**
 * @file VisualScriptEdits.h
 * @author Silmaen
 * @date 23/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "VisualScriptLayout.h"

#include <script/visual/VisualScript.h>

#include <array>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

/**
 * @brief
 *  Edits of a visual script graph the `vs.*` commands make: each changes the graph given, nothing else.
 *
 * A function returning a flag or a count returns false or 0 when the graph is unchanged.
 */
namespace owl::nest::vsedit {

/**
 * @brief
 *  Add a function or a macro, its entry linked to its return.
 * @param[in,out] ioScript The graph.
 * @param[in] iMacro Whether it is a macro (two exits).
 * @param[in] iCenter Canvas point the two nodes surround.
 * @return Its free name and its entry node.
 */
auto addFunction(script::visual::VisualScript& ioScript, bool iMacro, std::array<float, 2> iCenter)
		-> std::pair<std::string, core::UUID>;

/**
 * @brief
 *  Remove a function and the nodes of its body markers and calls.
 * @param[in,out] ioScript The graph.
 * @param[in] iName The function.
 * @return Whether it was there.
 */
auto removeFunction(script::visual::VisualScript& ioScript, const std::string& iName) -> bool;

/**
 * @brief
 *  Rename a function, its nodes following it.
 * @param[in,out] ioScript The graph.
 * @param[in] iName The function.
 * @param[in] iNewName Its new name, free.
 * @return Whether it changed.
 */
auto renameFunction(script::visual::VisualScript& ioScript, const std::string& iName, const std::string& iNewName)
		-> bool;

/**
 * @brief
 *  Replace the parameters, results and exits of a function: a pin renamed in place keeps its links.
 * @param[in,out] ioScript The graph.
 * @param[in] iName The function.
 * @param[in] iFunction Its new definition (its name is ignored).
 * @return Whether the function is there.
 */
auto setFunction(script::visual::VisualScript& ioScript, const std::string& iName,
				 script::visual::GraphFunction iFunction) -> bool;

/**
 * @brief
 *  Make a function pure or not: its calls change type, the links of execution pins they lose go.
 * @param[in,out] ioScript The graph.
 * @param[in] iName The function, not a macro.
 * @param[in] iPure Whether it is pure.
 * @return Whether the function is there.
 */
auto setFunctionPure(script::visual::VisualScript& ioScript, const std::string& iName, bool iPure) -> bool;

/**
 * @brief
 *  Add a Lua custom node and one call of it.
 * @param[in,out] ioScript The graph.
 * @param[in] iCenter Canvas point near the call.
 * @return Its free name and its call node.
 */
auto addCustomNode(script::visual::VisualScript& ioScript, std::array<float, 2> iCenter)
		-> std::pair<std::string, core::UUID>;

/**
 * @brief
 *  Remove a custom node and its calls.
 * @param[in,out] ioScript The graph.
 * @param[in] iName The custom node.
 * @return Whether it was there.
 */
auto removeCustomNode(script::visual::VisualScript& ioScript, const std::string& iName) -> bool;

/**
 * @brief
 *  Rename a custom node, its calls following it.
 * @param[in,out] ioScript The graph.
 * @param[in] iName The custom node.
 * @param[in] iNewName Its new name, free among the custom nodes and the functions.
 * @return Whether it changed.
 */
auto renameCustomNode(script::visual::VisualScript& ioScript, const std::string& iName, const std::string& iNewName)
		-> bool;

/**
 * @brief
 *  Replace the definition of a custom node: a pin renamed in place keeps its links and its value.
 * @param[in,out] ioScript The graph.
 * @param[in] iName The custom node.
 * @param[in] iCustom Its new definition (its name is ignored).
 * @return Whether the custom node is there.
 */
auto setCustomNode(script::visual::VisualScript& ioScript, const std::string& iName, script::visual::CustomNode iCustom)
		-> bool;

/**
 * @brief
 *  Frame nodes in a new group.
 * @param[in,out] ioScript The graph.
 * @param[in] iNodes The nodes.
 * @param[in] iTitle Title of the group.
 * @param[in] iMeasure Text width, for the size of the nodes.
 * @return The group, 0 when no node is in the graph.
 */
auto groupNodes(script::visual::VisualScript& ioScript, std::span<const core::UUID> iNodes, const std::string& iTitle,
				const TextMeasure& iMeasure) -> core::UUID;

/**
 * @brief
 *  Remove a group, with the nodes it frames or not.
 * @param[in,out] ioScript The graph.
 * @param[in] iGroup The group.
 * @param[in] iWithNodes Whether its nodes go too.
 * @return Whether it was there.
 */
auto removeGroup(script::visual::VisualScript& ioScript, core::UUID iGroup, bool iWithNodes) -> bool;

/**
 * @brief
 *  Move nodes up or down to straighten the first link of each, left to right.
 * @param[in,out] ioScript The graph.
 * @param[in] iNodes The nodes.
 * @param[in] iMeasure Text width, for the place of the pins.
 * @return Number of nodes moved.
 */
auto straightenNodes(script::visual::VisualScript& ioScript, std::span<const core::UUID> iNodes,
					 const TextMeasure& iMeasure) -> size_t;

/**
 * @brief
 *  Frame each event, custom event and function entry outside a group with the nodes it runs, in a coloured group.
 * @param[in,out] ioScript The graph.
 * @param[in] iMeasure Text width, for the size of the nodes.
 * @return Number of groups made.
 */
auto groupEvents(script::visual::VisualScript& ioScript, const TextMeasure& iMeasure) -> size_t;

/**
 * @brief
 *  Move nodes into a new function, called where they were.
 * @param[in,out] ioScript The graph.
 * @param[in] iNodes The nodes: no event nor function marker, one execution entry and one exit at most.
 * @param[in] iMeasure Text width, for the size of the nodes.
 * @return The function and its call node; nothing when the nodes cannot go into a function.
 */
auto collapseToFunction(script::visual::VisualScript& ioScript, std::span<const core::UUID> iNodes,
						const TextMeasure& iMeasure) -> std::optional<std::pair<std::string, core::UUID>>;

/**
 * @brief
 *  Move a function and its body to a library script, written at once; its calls name the library.
 * @param[in,out] ioScript The graph.
 * @param[in] iName The function, not a macro.
 * @param[in] iAssetDirectory Asset folder of the library.
 * @param[in] iLibrary Library script, relative to that folder; created when it does not exist.
 * @return Whether it moved.
 */
auto moveFunctionToLibrary(script::visual::VisualScript& ioScript, const std::string& iName,
						   const std::filesystem::path& iAssetDirectory, const std::string& iLibrary) -> bool;

/**
 * @brief
 *  Split a grouped pin into its components or recombine them; the value follows, the links of the old pins go.
 * @param[in,out] ioScript The graph.
 * @param[in] iNode The node.
 * @param[in] iGroup The grouped pin.
 * @param[in] iSplit Whether it splits.
 * @return Whether the node is there.
 */
auto setPinSplit(script::visual::VisualScript& ioScript, core::UUID iNode, const std::string& iGroup, bool iSplit)
		-> bool;

/**
 * @brief
 *  Set the number of items of a list node; the links and values of the items gone go.
 * @param[in,out] ioScript The graph.
 * @param[in] iNode The node.
 * @param[in] iCount The number, clamped to `g_MaxListItems`.
 * @return Whether the node is there.
 */
auto setListItemCount(script::visual::VisualScript& ioScript, core::UUID iNode, size_t iCount) -> bool;

/**
 * @brief
 *  Paste nodes copied as a graph text: fresh identifiers, the links between them and their missing variables.
 * @param[in,out] ioScript The graph.
 * @param[in] iText The graph text.
 * @param[in] iOffset Shift of the pasted nodes.
 * @return The pasted nodes, none when the text holds none.
 */
auto pasteNodes(script::visual::VisualScript& ioScript, const std::string& iText, std::array<float, 2> iOffset)
		-> std::vector<core::UUID>;

/**
 * @brief
 *  Cut a link with a reroute node: the link feeds the node, a new one leaves it.
 * @param[in,out] ioScript The graph.
 * @param[in] iLink Index of the link.
 * @param[in] iPosition Top-left corner of the node.
 * @return The node.
 */
auto insertReroute(script::visual::VisualScript& ioScript, size_t iLink, std::array<float, 2> iPosition) -> core::UUID;

/**
 * @brief
 *  The pins a grouped pin of a node stands for, whether it is split or not.
 * @param[in] iScript The graph.
 * @param[in] iNode The node.
 * @param[in] iGroup The grouped pin.
 * @return Their names.
 */
auto componentNames(const script::visual::VisualScript& iScript, const script::visual::GraphNode& iNode,
					const std::string& iGroup) -> std::vector<std::string>;

}// namespace owl::nest::vsedit
