/**
 * @file Frame.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"
#include "scene/component/Frame.h"

#include <algorithm>
#include <cmath>

namespace owl::scene::component {

void Frame::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// Frame
	out << core::yaml::Key << "enabled" << core::yaml::Value << enabled;
	out << core::yaml::Key << "origin" << core::yaml::Value << core::yaml::Flow << core::yaml::BeginSeq << origin.x()
		<< origin.y() << origin.z() << core::yaml::EndSeq;
	out << core::yaml::Key << "radius" << core::yaml::Value << radius;
	out << core::yaml::EndMap;// Frame
}

void Frame::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["enabled"])
		enabled = node["enabled"].as<bool>();
	if (node["origin"])
		origin = node["origin"].as<math::vec3d>();
	if (node["radius"])
		radius = std::max(node["radius"].as<double>(), 0.0);
}

}// namespace owl::scene::component
