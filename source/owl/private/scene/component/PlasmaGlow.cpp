/**
 * @file PlasmaGlow.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "scene/component/PlasmaGlow.h"

#include <algorithm>
#include <cmath>
#include <functional>

namespace owl::scene::component {

namespace {
// Constant of Sutton and Graves for the air of the Earth, in square root of kilograms per metre.
constexpr double g_suttonGraves = 1.7415e-4;
// Largest heating and length read from a file.
constexpr float g_maxHeating = 1.e12f;
constexpr float g_maxLength = 100.f;
constexpr float g_maxStrength = 100.f;

template<typename T>
void emitChanged(core::YamlEmitter& ioOut, const char* iKey, const T& iValue, const T& iDefault) {
	if (std::not_equal_to<>{}(iValue, iDefault))
		ioOut << core::yaml::Key << iKey << core::yaml::Value << iValue;
}

auto readBounded(const core::YamlNode& iNode, const float iDefault, const float iMax) -> float {
	if (!iNode)
		return iDefault;
	const auto value = iNode.as<float>();
	return std::isfinite(value) ? std::clamp(value, 0.f, iMax) : iDefault;
}
}// namespace

auto PlasmaGlow::heatingOf(const double iDensity, const double iSpeed) -> double {
	return g_suttonGraves * std::sqrt(std::max(iDensity, 0.0)) * iSpeed * iSpeed * iSpeed;
}

auto PlasmaGlow::strengthIn(const double iDensity, const double iSpeed) const -> float {
	const double heating = heatingOf(iDensity, iSpeed);
	const double start = std::max(static_cast<double>(startHeating), 1e-9);
	if (heating <= start)
		return 0.f;
	const double full = std::max(static_cast<double>(fullHeating), start);
	if (heating >= full)
		return strength;
	return strength * static_cast<float>(std::log(heating / start) / std::log(full / start));
}

void PlasmaGlow::serialize(const core::Serializer& iOut) const {
	const PlasmaGlow defaults;
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// PlasmaGlow
	emitChanged(out, "enabled", enabled, defaults.enabled);
	emitChanged(out, "automatic", automatic, defaults.automatic);
	emitChanged(out, "strength", strength, defaults.strength);
	emitChanged(out, "heading", heading, defaults.heading);
	emitChanged(out, "startHeating", startHeating, defaults.startHeating);
	emitChanged(out, "fullHeating", fullHeating, defaults.fullHeating);
	emitChanged(out, "frontColor", look.frontColor, defaults.look.frontColor);
	emitChanged(out, "wakeColor", look.wakeColor, defaults.look.wakeColor);
	emitChanged(out, "standoff", look.standoff, defaults.look.standoff);
	emitChanged(out, "wakeLength", look.wakeLength, defaults.look.wakeLength);
	emitChanged(out, "turbulence", look.turbulence, defaults.look.turbulence);
	emitChanged(out, "preview", preview, defaults.preview);
	out << core::yaml::EndMap;// PlasmaGlow
}

void PlasmaGlow::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	const PlasmaGlow defaults;
	enabled = node["enabled"].as<bool>(defaults.enabled);
	automatic = node["automatic"].as<bool>(defaults.automatic);
	strength = readBounded(node["strength"], defaults.strength, g_maxStrength);
	heading = node["heading"].as<math::vec3>(defaults.heading);
	startHeating = readBounded(node["startHeating"], defaults.startHeating, g_maxHeating);
	fullHeating = readBounded(node["fullHeating"], defaults.fullHeating, g_maxHeating);
	look.frontColor = node["frontColor"].as<math::vec3>(defaults.look.frontColor);
	look.wakeColor = node["wakeColor"].as<math::vec3>(defaults.look.wakeColor);
	look.standoff = readBounded(node["standoff"], defaults.look.standoff, g_maxLength);
	look.wakeLength = readBounded(node["wakeLength"], defaults.look.wakeLength, g_maxLength);
	look.turbulence = readBounded(node["turbulence"], defaults.look.turbulence, 1.f);
	preview = node["preview"].as<bool>(defaults.preview);
}

}// namespace owl::scene::component
