/**
 * @file ThermalPart.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "scene/component/ThermalPart.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace owl::scene::component {

void ThermalPart::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// ThermalPart
	out << core::yaml::Key << "enabled" << core::yaml::Value << enabled;
	out << core::yaml::Key << "temperature" << core::yaml::Value << temperature;
	out << core::yaml::Key << "capacity" << core::yaml::Value << capacity;
	out << core::yaml::Key << "conductance" << core::yaml::Value << conductance;
	out << core::yaml::Key << "link" << core::yaml::Value << static_cast<uint64_t>(link);
	out << core::yaml::Key << "linkConductance" << core::yaml::Value << linkConductance;
	out << core::yaml::Key << "emissivity" << core::yaml::Value << emissivity;
	out << core::yaml::Key << "radiatingArea" << core::yaml::Value << radiatingArea;
	out << core::yaml::Key << "airTransfer" << core::yaml::Value << airTransfer;
	out << core::yaml::Key << "power" << core::yaml::Value << power;
	out << core::yaml::EndMap;// ThermalPart
}

void ThermalPart::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["enabled"])
		enabled = node["enabled"].as<bool>();
	if (node["temperature"])
		if (const auto read = node["temperature"].as<double>(); std::isfinite(read))
			temperature = std::clamp(read, 0.0, maxTemperature);
	if (node["capacity"])
		capacity = std::max(node["capacity"].as<float>(), minCapacity);
	if (node["conductance"])
		conductance = std::max(node["conductance"].as<float>(), 0.f);
	if (node["link"])
		link = core::UUID{node["link"].as<uint64_t>()};
	if (node["linkConductance"])
		linkConductance = std::max(node["linkConductance"].as<float>(), 0.f);
	if (node["emissivity"])
		emissivity = std::clamp(node["emissivity"].as<float>(), 0.f, 1.f);
	if (node["radiatingArea"])
		radiatingArea = std::max(node["radiatingArea"].as<float>(), 0.f);
	if (node["airTransfer"])
		airTransfer = std::clamp(node["airTransfer"].as<float>(), 0.f, 1.f);
	if (node["power"])
		if (const auto read = node["power"].as<float>(); std::isfinite(read))
			power = read;
}

}// namespace owl::scene::component
