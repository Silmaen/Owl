/**
 * @file YamlGraph.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "core/YamlGraph.h"

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace owl::core {

void emitGraphNode(YamlEmitter& ioOut, const UUID iId, const std::string& iType, const std::array<float, 2>& iPosition,
				   const std::map<std::string, std::string>& iValues) {
	ioOut << yaml::BeginMap;
	ioOut << yaml::Key << "id" << yaml::Value << static_cast<uint64_t>(iId);
	ioOut << yaml::Key << "type" << yaml::Value << iType;
	ioOut << yaml::Key << "position" << yaml::Value << yaml::Flow << yaml::BeginSeq << iPosition[0] << iPosition[1]
		  << yaml::EndSeq;
	if (!iValues.empty()) {
		ioOut << yaml::Key << "values" << yaml::Value << yaml::BeginMap;
		for (const auto& [key, value]: iValues) ioOut << yaml::Key << key << yaml::Value << value;
		ioOut << yaml::EndMap;
	}
	ioOut << yaml::EndMap;
}

void emitGraphLinkEnds(YamlEmitter& ioOut, const UUID iFromNode, const std::string& iFromPin, const UUID iToNode,
					   const std::string& iToPin) {
	ioOut << yaml::Key << "from" << yaml::Value << static_cast<uint64_t>(iFromNode);
	ioOut << yaml::Key << "fromPin" << yaml::Value << iFromPin;
	ioOut << yaml::Key << "to" << yaml::Value << static_cast<uint64_t>(iToNode);
	ioOut << yaml::Key << "toPin" << yaml::Value << iToPin;
}

void emitGraphWaypoints(YamlEmitter& ioOut, const std::vector<std::array<float, 2>>& iWaypoints) {
	if (iWaypoints.empty())
		return;
	ioOut << yaml::Key << "waypoints" << yaml::Value << yaml::BeginSeq;
	for (const auto& [x, y]: iWaypoints) ioOut << yaml::BeginSeq << x << y << yaml::EndSeq;
	ioOut << yaml::EndSeq;
}

auto parseGraphPosition(const YamlNode& iNode) -> std::array<float, 2> {
	if (const auto pos = iNode["position"]; pos && pos.isSequence() && pos.size() >= 2)
		return {pos[0].as<float>(), pos[1].as<float>()};
	return {0.f, 0.f};
}

auto parseGraphWaypoints(const YamlNode& iLink) -> std::vector<std::array<float, 2>> {
	std::vector<std::array<float, 2>> waypoints;
	for (const auto point: iLink["waypoints"])
		if (point.isSequence() && point.size() == 2)
			waypoints.push_back({point[0].as<float>(), point[1].as<float>()});
	return waypoints;
}

}// namespace owl::core
