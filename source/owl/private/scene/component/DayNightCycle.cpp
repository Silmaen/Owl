/**
 * @file DayNightCycle.cpp
 * @author Silmaen
 * @date 22/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"
#include "math/elementaryFunctions.h"
#include "scene/component/DayNightCycle.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace owl::scene::component {

auto DayNightCycle::getSunDirection() const -> math::vec3 {
	constexpr float pi = std::numbers::pi_v<float>;
	const float hour = (timeOfDay - 6.f) / 24.f * 2.f * pi;
	const float elevation = std::clamp(maxElevation, 1.f, 90.f) * pi / 180.f;
	const float east = math::cos(hour);
	const float up = math::sin(hour) * math::sin(elevation);
	const float south = math::sin(hour) * math::cos(elevation);
	const float heading = azimuth * pi / 180.f;
	const math::vec3 rise{math::sin(heading), 0.f, -math::cos(heading)};
	const math::vec3 noon{-rise.z(), 0.f, rise.x()};
	return math::vec3{rise.x() * east + noon.x() * south, up, rise.z() * east + noon.z() * south}.normalized();
}

void DayNightCycle::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// DayNightCycle
	out << core::yaml::Key << "enabled" << core::yaml::Value << enabled;
	out << core::yaml::Key << "timeOfDay" << core::yaml::Value << timeOfDay;
	out << core::yaml::Key << "dayLength" << core::yaml::Value << dayLength;
	out << core::yaml::Key << "azimuth" << core::yaml::Value << azimuth;
	out << core::yaml::Key << "maxElevation" << core::yaml::Value << maxElevation;
	out << core::yaml::Key << "sun" << core::yaml::Value << static_cast<uint64_t>(sun);
	out << core::yaml::Key << "sunIlluminance" << core::yaml::Value << sunIlluminance;
	out << core::yaml::Key << "sunColor" << core::yaml::Value << sunColor;
	out << core::yaml::Key << "sunsetColor" << core::yaml::Value << sunsetColor;
	out << core::yaml::Key << "moonIlluminance" << core::yaml::Value << moonIlluminance;
	out << core::yaml::Key << "moonColor" << core::yaml::Value << moonColor;
	out << core::yaml::Key << "nightExposure" << core::yaml::Value << nightExposure;
	out << core::yaml::EndMap;// DayNightCycle
}

void DayNightCycle::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["enabled"])
		enabled = node["enabled"].as<bool>();
	if (node["timeOfDay"])
		timeOfDay = std::fmod(std::fmod(node["timeOfDay"].as<float>(), 24.f) + 24.f, 24.f);
	if (node["dayLength"])
		dayLength = std::max(node["dayLength"].as<float>(), 1.f);
	if (node["azimuth"])
		azimuth = node["azimuth"].as<float>();
	if (node["maxElevation"])
		maxElevation = std::clamp(node["maxElevation"].as<float>(), 1.f, 90.f);
	if (node["sun"])
		sun = core::UUID{node["sun"].as<uint64_t>()};
	if (node["sunIlluminance"])
		sunIlluminance = std::max(node["sunIlluminance"].as<float>(), 0.f);
	if (node["sunColor"])
		sunColor = node["sunColor"].as<math::vec3>();
	if (node["sunsetColor"])
		sunsetColor = node["sunsetColor"].as<math::vec3>();
	if (node["moonIlluminance"])
		moonIlluminance = std::max(node["moonIlluminance"].as<float>(), 0.f);
	if (node["moonColor"])
		moonColor = node["moonColor"].as<math::vec3>();
	if (node["nightExposure"])
		nightExposure = std::clamp(node["nightExposure"].as<float>(), -10.f, 10.f);
	m_appliedExposure = 0.f;
}

}// namespace owl::scene::component
