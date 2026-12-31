/**
 * @file Polyline.cpp
 * @author Silmaen
 * @date 13/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "scene/component/Polyline.h"

#include <algorithm>
#include <cstdint>
#include <string>

namespace owl::scene::component {

auto Polyline::segmentCount() const -> uint32_t {
	const auto count = static_cast<uint32_t>(std::min<size_t>(points.size(), g_maxPoints));
	if (count < 2)
		return 0;
	return closed && count > 2 ? count : count - 1;
}

void Polyline::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key() << core::yaml::BeginMap;
	out << core::yaml::Key << "enabled" << core::yaml::Value << enabled;
	out << core::yaml::Key << "space" << core::yaml::Value << std::string{magic_enum::enum_name(space)};
	out << core::yaml::Key << "closed" << core::yaml::Value << closed;
	out << core::yaml::Key << "color" << core::yaml::Value << color;
	out << core::yaml::Key << "width" << core::yaml::Value << width;
	out << core::yaml::Key << "screenWidth" << core::yaml::Value << screenWidth;
	out << core::yaml::Key << "dashLength" << core::yaml::Value << dashLength;
	out << core::yaml::Key << "gapLength" << core::yaml::Value << gapLength;
	out << core::yaml::Key << "emissive" << core::yaml::Value << emissive;
	out << core::yaml::Key << "points" << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& point: points)
		out << core::yaml::Flow << core::yaml::BeginSeq << point.x() << point.y() << point.z() << core::yaml::EndSeq;
	out << core::yaml::EndSeq;
	out << core::yaml::EndMap;
}

void Polyline::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["enabled"])
		enabled = node["enabled"].as<bool>();
	if (node["space"]) {
		if (const auto parsed = magic_enum::enum_cast<Space>(node["space"].as<std::string>()); parsed.has_value())
			space = parsed.value();
	}
	if (node["closed"])
		closed = node["closed"].as<bool>();
	if (node["color"])
		color = node["color"].as<math::vec4>();
	if (node["width"])
		width = std::max(node["width"].as<float>(), 0.f);
	if (node["screenWidth"])
		screenWidth = node["screenWidth"].as<bool>();
	if (node["dashLength"])
		dashLength = std::max(node["dashLength"].as<float>(), 0.f);
	if (node["gapLength"])
		gapLength = std::max(node["gapLength"].as<float>(), 0.f);
	if (node["emissive"])
		emissive = std::max(node["emissive"].as<float>(), 0.f);
	points.clear();
	if (const auto list = node["points"]; list.isSequence()) {
		points.reserve(std::min<size_t>(list.size(), g_maxPoints));
		for (const auto item: list) {
			if (points.size() >= g_maxPoints)
				break;
			points.push_back(item.as<math::vec3d>());
		}
	}
}

}// namespace owl::scene::component
