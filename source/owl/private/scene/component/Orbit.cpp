/**
 * @file Orbit.cpp
 * @author Silmaen
 * @date 13/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "scene/component/Orbit.h"

#include <cstdint>
#include <numbers>

namespace owl::scene::component {

namespace {

constexpr double g_DegreesToRadians = std::numbers::pi / 180.0;

}// namespace

auto Orbit::getElements() const -> math::OrbitElements {
	return {.semiMajorAxis = semiMajorAxis,
			.eccentricity = eccentricity,
			.inclination = inclination * g_DegreesToRadians,
			.ascendingNode = ascendingNode * g_DegreesToRadians,
			.periapsisArgument = periapsisArgument * g_DegreesToRadians,
			.meanAnomaly = meanAnomaly * g_DegreesToRadians};
}

void Orbit::setElements(const math::OrbitElements& iElements) {
	semiMajorAxis = iElements.semiMajorAxis;
	eccentricity = iElements.eccentricity;
	inclination = iElements.inclination / g_DegreesToRadians;
	ascendingNode = iElements.ascendingNode / g_DegreesToRadians;
	periapsisArgument = iElements.periapsisArgument / g_DegreesToRadians;
	meanAnomaly = iElements.meanAnomaly / g_DegreesToRadians;
}

void Orbit::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// Orbit
	out << core::yaml::Key << "enabled" << core::yaml::Value << enabled;
	out << core::yaml::Key << "parent" << core::yaml::Value << static_cast<uint64_t>(parent);
	out << core::yaml::Key << "semiMajorAxis" << core::yaml::Value << semiMajorAxis;
	out << core::yaml::Key << "eccentricity" << core::yaml::Value << eccentricity;
	out << core::yaml::Key << "inclination" << core::yaml::Value << inclination;
	out << core::yaml::Key << "ascendingNode" << core::yaml::Value << ascendingNode;
	out << core::yaml::Key << "periapsisArgument" << core::yaml::Value << periapsisArgument;
	out << core::yaml::Key << "meanAnomaly" << core::yaml::Value << meanAnomaly;
	out << core::yaml::EndMap;// Orbit
}

void Orbit::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	enabled = node["enabled"].as<bool>(enabled);
	parent = core::UUID{node["parent"].as<uint64_t>(static_cast<uint64_t>(parent))};
	semiMajorAxis = node["semiMajorAxis"].as<double>(semiMajorAxis);
	eccentricity = node["eccentricity"].as<double>(eccentricity);
	inclination = node["inclination"].as<double>(inclination);
	ascendingNode = node["ascendingNode"].as<double>(ascendingNode);
	periapsisArgument = node["periapsisArgument"].as<double>(periapsisArgument);
	meanAnomaly = node["meanAnomaly"].as<double>(meanAnomaly);
	m_placed = false;
}

}// namespace owl::scene::component
