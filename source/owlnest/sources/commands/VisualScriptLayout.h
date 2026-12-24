/**
 * @file VisualScriptLayout.h
 * @author Silmaen
 * @date 23/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <script/visual/VisualScript.h>

#include <array>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace owl::nest {

/**
 * @brief
 *  Place of a node and of its pins, in canvas units, from its top-left corner.
 */
struct VisualScriptNodeLayout {
	/// Width and height.
	std::array<float, 2> size{0.f, 0.f};
	/// Height of the title bar.
	float headerHeight{0.f};
	/// Centre of each input pin, in the order of `getNodePins`.
	std::vector<std::array<float, 2>> inputs;
	/// Centre of each output pin, in the order of `getNodePins`.
	std::vector<std::array<float, 2>> outputs;
	/// Left edge and width of the inline value field of each input, width 0 when it has none.
	std::vector<std::array<float, 2>> fields;
};

/**
 * @brief
 *  Width of a text at the canvas base size.
 */
using TextMeasure = std::function<float(std::string_view)>;

/**
 * @brief
 *  Title of a node: `Get Position` for `transform.get_position`, `Set climbing` for a variable.
 * @param[in] iNode The node.
 * @param[in] iType Its type.
 * @return The title.
 */
[[nodiscard]] auto getNodeTitle(const script::visual::GraphNode& iNode, const script::visual::NodeType& iType)
		-> std::string;

/**
 * @brief
 *  Line under the title of a node: the binding table, `Event`, `Variable`.
 * @param[in] iType The node type.
 * @return The subtitle, empty when the title says enough.
 */
[[nodiscard]] auto getNodeSubtitle(const script::visual::NodeType& iType) -> std::string;

/**
 * @brief
 *  Place a node and its pins: one row per pin, inputs and outputs aligned row by row.
 * @param[in] iScript The graph holding the node.
 * @param[in] iNode The node.
 * @param[in] iMeasure Text width at the base size.
 * @return The layout.
 */
[[nodiscard]] auto layoutNode(const script::visual::VisualScript& iScript, const script::visual::GraphNode& iNode,
							  const TextMeasure& iMeasure) -> VisualScriptNodeLayout;

// Sizes of the node layout, canvas units, shared with the canvas that draws it.
namespace vslayout {

inline constexpr float g_headerHeight = 30.f;
inline constexpr float g_rowHeight = 26.f;
inline constexpr float g_bodyTop = 6.f;
inline constexpr float g_bodyBottom = 8.f;
inline constexpr float g_padding = 12.f;
inline constexpr float g_pinRadius = 5.f;
inline constexpr float g_pinSpace = 20.f;
inline constexpr float g_columnGap = 28.f;
inline constexpr float g_fieldGap = 6.f;
inline constexpr float g_minWidth = 140.f;
inline constexpr float g_glyphWidth = 22.f;
// Size of a reroute node, canvas units.
inline constexpr std::array g_rerouteSize{40.f, 22.f};

// `get_position` reads `Get Position`.
auto humanize(std::string_view iName) -> std::string;

// Whether a pin is the execution input or output every node of a chain has, drawn without its name.
auto isDefaultExec(const script::visual::PinSpec& iPin) -> bool;

// Width of the inline value field of an unlinked input, 0 for a type typed nowhere.
auto fieldWidth(script::visual::PinType iType) -> float;

}// namespace vslayout

}// namespace owl::nest
