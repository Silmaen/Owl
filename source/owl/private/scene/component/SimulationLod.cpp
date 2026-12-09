/**
 * @file SimulationLod.cpp
 * @author Silmaen
 * @date 06/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "scene/component/SimulationLod.h"

#include <algorithm>
#include <cstdint>

namespace owl::scene::component {

void SimulationLod::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// SimulationLod
	out << core::yaml::Key << "enabled" << core::yaml::Value << enabled;
	out << core::yaml::Key << "radius" << core::yaml::Value << radius;
	out << core::yaml::Key << "hysteresis" << core::yaml::Value << hysteresis;
	out << core::yaml::Key << "coarseInterval" << core::yaml::Value << coarseInterval;
	out << core::yaml::Key << "model" << core::yaml::Value << std::string(magic_enum::enum_name(model));
	out << core::yaml::EndMap;// SimulationLod
}

void SimulationLod::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["enabled"])
		enabled = node["enabled"].as<bool>();
	if (node["radius"])
		radius = std::max(node["radius"].as<float>(), 0.f);
	if (node["hysteresis"])
		hysteresis = std::max(node["hysteresis"].as<float>(), 0.f);
	if (node["coarseInterval"])
		coarseInterval = std::clamp(node["coarseInterval"].as<uint32_t>(), 1u, maxCoarseInterval);
	if (node["model"])
		model = magic_enum::enum_cast<Model>(node["model"].as<std::string>()).value_or(Model::Rails);
	m_demoted = false;
	m_coarseCountdown = 0;
	m_velocity = {0.f, 0.f, 0.f};
}

}// namespace owl::scene::component
