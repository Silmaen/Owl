/**
 * @file YamlGraph.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include "core/UUID.h"
#include "core/YamlEmitter.h"
#include "core/YamlNode.h"

#include <array>
#include <map>
#include <string>
#include <vector>

namespace owl::core {

/**
 * @brief
 *  Emit one node of a graph as a block map: `id`, `type`, `position` and the `values` when not empty.
 * @param[in,out] ioOut Emitter positioned where a sequence item starts.
 * @param[in] iId Identifier of the node.
 * @param[in] iType Identifier of its node type.
 * @param[in] iPosition Top-left corner on the canvas.
 * @param[in] iValues Settings and unlinked input values by name.
 */
void emitGraphNode(YamlEmitter& ioOut, UUID iId, const std::string& iType, const std::array<float, 2>& iPosition,
				   const std::map<std::string, std::string>& iValues);

/**
 * @brief
 *  Emit the four keys of a link: `from`, `fromPin`, `to` and `toPin`.
 * @param[in,out] ioOut Emitter positioned inside the flow map of the link.
 * @param[in] iFromNode Source node.
 * @param[in] iFromPin Output pin name on the source node.
 * @param[in] iToNode Destination node.
 * @param[in] iToPin Input pin name on the destination node.
 */
void emitGraphLinkEnds(YamlEmitter& ioOut, UUID iFromNode, const std::string& iFromPin, UUID iToNode,
					   const std::string& iToPin);

/**
 * @brief
 *  Emit the `waypoints` key of a link, nothing when the list is empty.
 * @param[in,out] ioOut Emitter positioned inside the flow map of the link.
 * @param[in] iWaypoints Points the link passes through, canvas units.
 */
void emitGraphWaypoints(YamlEmitter& ioOut, const std::vector<std::array<float, 2>>& iWaypoints);

/**
 * @brief
 *  Read the `position` of a node, `{0, 0}` when absent or malformed.
 * @param[in] iNode YAML map of the node.
 * @return The top-left corner on the canvas.
 */
auto parseGraphPosition(const YamlNode& iNode) -> std::array<float, 2>;

/**
 * @brief
 *  Read the `waypoints` of a link, skipping the points that are not two numbers.
 * @param[in] iLink YAML map of the link.
 * @return The points, from the output to the input.
 */
auto parseGraphWaypoints(const YamlNode& iLink) -> std::vector<std::array<float, 2>>;

}// namespace owl::core
