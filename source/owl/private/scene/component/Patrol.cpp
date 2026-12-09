/**
 * @file Patrol.cpp
 * @author Silmaen
 * @date 22/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"
#include "scene/component/Patrol.h"

#include <string>

namespace owl::scene::component {

void Patrol::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// Patrol
	out << core::yaml::Key << "enabled" << core::yaml::Value << enabled;
	out << core::yaml::Key << "mode" << core::yaml::Value << std::string(magic_enum::enum_name(mode));
	out << core::yaml::Key << "speed" << core::yaml::Value << speed;
	out << core::yaml::Key << "waitTime" << core::yaml::Value << waitTime;
	out << core::yaml::Key << "wanderRadius" << core::yaml::Value << wanderRadius;
	out << core::yaml::Key << "seed" << core::yaml::Value << seed;
	out << core::yaml::Key << "faceDirection" << core::yaml::Value << faceDirection;
	out << core::yaml::Key << "hopHeight" << core::yaml::Value << hopHeight;
	out << core::yaml::Key << "hopRate" << core::yaml::Value << hopRate;
	out << core::yaml::Key << "waypoints" << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& waypoint: waypoints) out << waypoint;
	out << core::yaml::EndSeq;
	out << core::yaml::EndMap;// Patrol
}

void Patrol::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["enabled"])
		enabled = node["enabled"].as<bool>();
	if (node["mode"]) {
		if (const auto parsed = magic_enum::enum_cast<Mode>(node["mode"].as<std::string>()); parsed.has_value())
			mode = parsed.value();
	}
	if (node["speed"])
		speed = node["speed"].as<float>();
	if (node["waitTime"])
		waitTime = node["waitTime"].as<float>();
	if (node["wanderRadius"])
		wanderRadius = node["wanderRadius"].as<float>();
	if (node["seed"])
		seed = node["seed"].as<float>();
	if (node["faceDirection"])
		faceDirection = node["faceDirection"].as<bool>();
	if (node["hopHeight"])
		hopHeight = node["hopHeight"].as<float>();
	if (node["hopRate"])
		hopRate = node["hopRate"].as<float>();
	waypoints.clear();
	if (const auto list = node["waypoints"]; list.isSequence()) {
		for (const auto item: list) waypoints.push_back(item.as<math::vec3>());
	}
	m_captured = false;
}

}// namespace owl::scene::component
