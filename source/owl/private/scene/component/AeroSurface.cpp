/**
 * @file AeroSurface.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"
#include "math/elementaryFunctions.h"
#include "math/trigonometry.h"
#include "scene/SpeedCurveYaml.h"
#include "scene/component/AeroSurface.h"

#include <algorithm>

namespace owl::scene::component {

namespace {

// Largest coefficient and area read from a file.
constexpr float g_MaxFactor = 1.e6f;

auto factor(const math::Curve& iCurve, const float iAt) -> float { return iCurve.empty() ? 1.f : iCurve.evaluate(iAt); }

}// namespace

auto AeroSurface::getDragCoefficient(const float iAngle, const float iMach) const -> float {
	return std::max(drag * factor(dragByAngle, iAngle) * factor(dragByMach, iMach), 0.f);
}

auto AeroSurface::getLiftCoefficient(const float iAngle, const float iMach) const -> float {
	const float byAngle = liftByAngle.empty() ? math::sin(2.f * math::radians(iAngle)) : liftByAngle.evaluate(iAngle);
	return lift * byAngle * factor(liftByMach, iMach);
}

void AeroSurface::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// AeroSurface
	out << core::yaml::Key << "enabled" << core::yaml::Value << enabled;
	out << core::yaml::Key << "drag" << core::yaml::Value << drag;
	out << core::yaml::Key << "lift" << core::yaml::Value << lift;
	out << core::yaml::Key << "liftArea" << core::yaml::Value << liftArea;
	out << core::yaml::Key << "normal" << core::yaml::Value << normal;
	out << core::yaml::Key << "centre" << core::yaml::Value << centre;
	emitCurve(out, "dragByAngle", dragByAngle);
	emitCurve(out, "liftByAngle", liftByAngle);
	emitCurve(out, "dragByMach", dragByMach);
	emitCurve(out, "liftByMach", liftByMach);
	out << core::yaml::EndMap;// AeroSurface
}

void AeroSurface::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["enabled"])
		enabled = node["enabled"].as<bool>();
	if (node["drag"])
		drag = std::clamp(node["drag"].as<float>(), 0.f, g_MaxFactor);
	if (node["lift"])
		lift = std::clamp(node["lift"].as<float>(), -g_MaxFactor, g_MaxFactor);
	if (node["liftArea"])
		liftArea = std::clamp(node["liftArea"].as<float>(), 0.f, g_MaxFactor);
	if (node["normal"])
		normal = node["normal"].as<math::vec3f>();
	if (node["centre"])
		centre = node["centre"].as<math::vec3f>();
	if (node["dragByAngle"])
		readSpeedCurve(node["dragByAngle"], dragByAngle);
	if (node["liftByAngle"])
		readSpeedCurve(node["liftByAngle"], liftByAngle);
	if (node["dragByMach"])
		readSpeedCurve(node["dragByMach"], dragByMach);
	if (node["liftByMach"])
		readSpeedCurve(node["liftByMach"], liftByMach);
}

}// namespace owl::scene::component
