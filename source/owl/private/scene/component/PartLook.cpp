/**
 * @file PartLook.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "scene/component/PartLook.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>

namespace owl::scene::component {

namespace {
void emitChanged(core::YamlEmitter& ioOut, const char* iKey, const float iValue, const float iDefault) {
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

auto PartLook::glowAt(const double iTemperature) const -> float {
	const auto start = static_cast<double>(glowStart);
	if (iTemperature <= start)
		return 0.f;
	const double range = static_cast<double>(glowFull) - start;
	return range > 0.0 ? static_cast<float>(std::min((iTemperature - start) / range, 1.0)) : 1.f;
}

void PartLook::serialize(const core::Serializer& iOut) const {
	const PartLook defaults;
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// PartLook
	emitChanged(out, "glow", glow, defaults.glow);
	emitChanged(out, "soot", soot, defaults.soot);
	emitChanged(out, "frost", frost, defaults.frost);
	if (heatGlow)
		out << core::yaml::Key << "heatGlow" << core::yaml::Value << heatGlow;
	emitChanged(out, "glowStart", glowStart, defaults.glowStart);
	emitChanged(out, "glowFull", glowFull, defaults.glowFull);
	out << core::yaml::EndMap;// PartLook
}

void PartLook::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	const PartLook defaults;
	constexpr float anyTemperature = std::numeric_limits<float>::max();
	glow = readBounded(node["glow"], defaults.glow, 1.f);
	soot = readBounded(node["soot"], defaults.soot, 1.f);
	frost = readBounded(node["frost"], defaults.frost, 1.f);
	heatGlow = node["heatGlow"] && node["heatGlow"].as<bool>();
	glowStart = readBounded(node["glowStart"], defaults.glowStart, anyTemperature);
	glowFull = readBounded(node["glowFull"], defaults.glowFull, anyTemperature);
}

}// namespace owl::scene::component
