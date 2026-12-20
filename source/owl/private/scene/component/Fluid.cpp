/**
 * @file Fluid.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "scene/component/Fluid.h"

#include <algorithm>
#include <magic_enum/magic_enum.hpp>

namespace owl::scene::component {

void Fluid::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// Fluid
	out << core::yaml::Key << "enabled" << core::yaml::Value << enabled;
	out << core::yaml::Key << "shape" << core::yaml::Value << std::string(magic_enum::enum_name(shape));
	out << core::yaml::Key << "density" << core::yaml::Value << density;
	out << core::yaml::Key << "size" << core::yaml::Value << size;
	out << core::yaml::Key << "radius" << core::yaml::Value << radius;
	out << core::yaml::EndMap;// Fluid
}

void Fluid::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["enabled"])
		enabled = node["enabled"].as<bool>();
	if (node["shape"])
		shape = magic_enum::enum_cast<Shape>(node["shape"].as<std::string>()).value_or(shape);
	if (node["density"])
		density = std::clamp(node["density"].as<float>(), 0.f, 1.e6f);
	if (node["size"]) {
		size = node["size"].as<math::vec3f>();
		size = {std::max(size.x(), 0.f), std::max(size.y(), 0.f), std::max(size.z(), 0.f)};
	}
	if (node["radius"])
		radius = std::max(node["radius"].as<float>(), 0.f);
}

}// namespace owl::scene::component
