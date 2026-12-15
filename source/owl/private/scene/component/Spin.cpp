/**
 * @file Spin.cpp
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"
#include "math/elementaryFunctions.h"
#include "scene/Entity.h"
#include "scene/Scene.h"
#include "scene/component/Orbit.h"
#include "scene/component/Spin.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace owl::scene::component {

namespace {

constexpr double g_DegreesToRadians = std::numbers::pi / 180.0;
// Below this the cosine of the Euler Y angle is taken for null (the pole along the world X axis).
constexpr double g_GimbalEpsilon = 1e-9;

// A vector perpendicular to the pole turned about it by an angle (the pole is a unit vector).
auto turned(const math::vec3d& iVector, const math::vec3d& iPole, const double iCos, const double iSin) -> math::vec3d {
	return iVector * iCos + (iPole ^ iVector) * iSin;
}

}// namespace

auto Spin::getPole() const -> math::vec3d {
	const math::vec3d pole{static_cast<double>(axis.x()), static_cast<double>(axis.y()), static_cast<double>(axis.z())};
	const double norm = pole.norm();
	if (norm <= 0.0 || !std::isfinite(norm))
		return {0.0, 1.0, 0.0};
	return pole / norm;
}

auto Spin::getAngularVelocity() const -> math::vec3d {
	if (!enabled || !std::isfinite(period) || std::abs(period) < minPeriod)
		return {0.0, 0.0, 0.0};
	return getPole() * (2.0 * std::numbers::pi / period);
}

void Spin::getAxes(math::vec3d& oAxisX, math::vec3d& oAxisY, math::vec3d& oAxisZ) const {
	const math::vec3d pole = getPole();
	// The shortest rotation taking +Y to the pole, then the turn about the pole.
	math::vec3d baseX{1.0, 0.0, 0.0};
	math::vec3d baseZ{0.0, 0.0, 1.0};
	if (const double up = pole.y(); up < 1.0 - g_GimbalEpsilon) {
		if (up <= -1.0 + g_GimbalEpsilon) {
			baseZ = {0.0, 0.0, -1.0};
		} else {
			math::vec3d hinge = math::vec3d{0.0, 1.0, 0.0} ^ pole;
			hinge /= hinge.norm();
			const double tilt = math::acos(up);
			const double c = math::cos(tilt);
			const double s = math::sin(tilt);
			const auto tiltOf = [&](const math::vec3d& iVector) -> math::vec3d {
				return iVector * c + (hinge ^ iVector) * s + hinge * ((hinge * iVector) * (1.0 - c));
			};
			baseX = tiltOf(baseX);
			baseZ = tiltOf(baseZ);
		}
	}
	const double radians = angle * g_DegreesToRadians;
	const double c = math::cos(radians);
	const double s = math::sin(radians);
	oAxisX = turned(baseX, pole, c, s);
	oAxisY = pole;
	oAxisZ = turned(baseZ, pole, c, s);
}

auto Spin::getEulerAngles() const -> math::vec3 {
	math::vec3d axisX;
	math::vec3d axisY;
	math::vec3d axisZ;
	getAxes(axisX, axisY, axisZ);
	// The columns of Rz * Ry * Rx, as `math::Transform` composes them.
	const double y = -math::asin(std::clamp(axisX.z(), -1.0, 1.0));
	double x = 0.0;
	double z = 0.0;
	if (std::abs(math::cos(y)) > g_GimbalEpsilon) {
		x = math::atan2(axisY.z(), axisZ.z());
		z = math::atan2(axisX.y(), axisX.x());
	} else {
		x = math::atan2(-axisZ.y(), axisY.y());
	}
	return {static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)};
}

void Spin::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// Spin
	out << core::yaml::Key << "enabled" << core::yaml::Value << enabled;
	out << core::yaml::Key << "axis" << core::yaml::Value << axis;
	out << core::yaml::Key << "period" << core::yaml::Value << period;
	out << core::yaml::Key << "angle" << core::yaml::Value << angle;
	out << core::yaml::EndMap;// Spin
}

void Spin::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	enabled = node["enabled"].as<bool>(enabled);
	if (node["axis"])
		axis = node["axis"].as<math::vec3>();
	period = node["period"].as<double>(period);
	if (!std::isfinite(period) || std::abs(period) < minPeriod)
		period = period < 0.0 ? -minPeriod : minPeriod;
	angle = node["angle"].as<double>(angle);
	m_ticked = false;
}

auto getCarriedVelocity(const Scene& iScene, const Entity& iEntity, const math::vec3d& iPoint) -> math::vec3d {
	math::vec3d velocity{0.0, 0.0, 0.0};
	if (!iEntity)
		return velocity;
	if (iEntity.hasComponent<Orbit>())
		if (const auto& orbit = iEntity.getComponent<Orbit>(); orbit.enabled && orbit.m_placed)
			velocity = orbit.m_velocity;
	if (iEntity.hasComponent<Spin>())
		velocity +=
				iEntity.getComponent<Spin>().getAngularVelocity() ^ (iPoint - iScene.getEntityWorldPosition(iEntity));
	return velocity;
}

}// namespace owl::scene::component
