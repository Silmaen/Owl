/**
 * @file Light2D.cpp
 * @author Silmaen
 * @date 22/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"
#include "scene/component/Light2D.h"

#include <algorithm>
#include <string>

namespace owl::scene::component {

void Light2D::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// Light2D
	out << core::yaml::Key << "type" << core::yaml::Value << std::string(magic_enum::enum_name(type));
	out << core::yaml::Key << "enabled" << core::yaml::Value << enabled;
	out << core::yaml::Key << "color" << core::yaml::Value << color;
	out << core::yaml::Key << "intensity" << core::yaml::Value << intensity;
	out << core::yaml::Key << "radius" << core::yaml::Value << radius;
	out << core::yaml::Key << "falloff" << core::yaml::Value << falloff;
	out << core::yaml::Key << "height" << core::yaml::Value << height;
	out << core::yaml::Key << "innerAngle" << core::yaml::Value << innerAngle;
	out << core::yaml::Key << "outerAngle" << core::yaml::Value << outerAngle;
	out << core::yaml::Key << "castShadows" << core::yaml::Value << castShadows;
	out << core::yaml::Key << "shadowSoftness" << core::yaml::Value << shadowSoftness;
	out << core::yaml::EndMap;// Light2D
}

void Light2D::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["type"]) {
		if (const auto parsed = magic_enum::enum_cast<Type>(node["type"].as<std::string>()); parsed.has_value())
			type = parsed.value();
	}
	if (node["enabled"])
		enabled = node["enabled"].as<bool>();
	if (node["color"])
		color = node["color"].as<math::vec3>();
	if (node["intensity"])
		intensity = std::max(node["intensity"].as<float>(), 0.f);
	if (node["radius"])
		radius = std::max(node["radius"].as<float>(), 0.01f);
	if (node["falloff"])
		falloff = std::clamp(node["falloff"].as<float>(), 0.1f, 8.f);
	if (node["height"])
		height = std::max(node["height"].as<float>(), 0.f);
	if (node["innerAngle"])
		innerAngle = node["innerAngle"].as<float>();
	if (node["outerAngle"])
		outerAngle = node["outerAngle"].as<float>();
	if (node["castShadows"])
		castShadows = node["castShadows"].as<bool>();
	if (node["shadowSoftness"])
		shadowSoftness = std::clamp(node["shadowSoftness"].as<float>(), 0.f, 4.f);
}

}// namespace owl::scene::component
