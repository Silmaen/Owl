/**
 * @file ShipController.cpp
 * @author Silmaen
 * @date 01/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "scene/component/ShipController.h"

#include <algorithm>

namespace owl::scene::component {

void ShipController::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// ShipController
	out << core::yaml::Key << "enabled" << core::yaml::Value << enabled;
	out << core::yaml::Key << "thrust" << core::yaml::Value << thrust;
	out << core::yaml::Key << "strafeThrust" << core::yaml::Value << strafeThrust;
	out << core::yaml::Key << "maxSpeed" << core::yaml::Value << maxSpeed;
	out << core::yaml::Key << "turnRate" << core::yaml::Value << turnRate;
	out << core::yaml::Key << "rollRate" << core::yaml::Value << rollRate;
	out << core::yaml::Key << "mouseSensitivity" << core::yaml::Value << mouseSensitivity;
	out << core::yaml::Key << "angularResponse" << core::yaml::Value << angularResponse;
	out << core::yaml::Key << "assistDamping" << core::yaml::Value << assistDamping;
	out << core::yaml::Key << "flightAssist" << core::yaml::Value << flightAssist;
	out << core::yaml::Key << "captureCursor" << core::yaml::Value << captureCursor;
	if (!mouseSteer)
		out << core::yaml::Key << "mouseSteer" << core::yaml::Value << mouseSteer;
	if (invertPitch)
		out << core::yaml::Key << "invertPitch" << core::yaml::Value << invertPitch;
	if (levelRate > 0.f)
		out << core::yaml::Key << "levelRate" << core::yaml::Value << levelRate;
	if (maxPitch > 0.f)
		out << core::yaml::Key << "maxPitch" << core::yaml::Value << maxPitch;
	if (throttleRate > 0.f) {
		out << core::yaml::Key << "throttleRate" << core::yaml::Value << throttleRate;
		out << core::yaml::Key << "minThrottle" << core::yaml::Value << minThrottle;
	}
	out << core::yaml::EndMap;// ShipController
}

void ShipController::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["enabled"])
		enabled = node["enabled"].as<bool>();
	if (node["thrust"])
		thrust = std::clamp(node["thrust"].as<float>(), 0.f, 10000.f);
	if (node["strafeThrust"])
		strafeThrust = std::clamp(node["strafeThrust"].as<float>(), 0.f, 10000.f);
	if (node["maxSpeed"])
		maxSpeed = std::clamp(node["maxSpeed"].as<float>(), 0.f, 1.e6f);
	if (node["turnRate"])
		turnRate = std::clamp(node["turnRate"].as<float>(), 0.f, 20.f);
	if (node["rollRate"])
		rollRate = std::clamp(node["rollRate"].as<float>(), 0.f, 20.f);
	if (node["mouseSensitivity"])
		mouseSensitivity = std::clamp(node["mouseSensitivity"].as<float>(), 0.0001f, 0.05f);
	if (node["angularResponse"])
		angularResponse = std::clamp(node["angularResponse"].as<float>(), 0.f, 100.f);
	if (node["assistDamping"])
		assistDamping = std::clamp(node["assistDamping"].as<float>(), 0.f, 100.f);
	if (node["flightAssist"])
		flightAssist = node["flightAssist"].as<bool>();
	if (node["captureCursor"])
		captureCursor = node["captureCursor"].as<bool>();
	if (node["mouseSteer"])
		mouseSteer = node["mouseSteer"].as<bool>();
	if (node["invertPitch"])
		invertPitch = node["invertPitch"].as<bool>();
	if (node["levelRate"])
		levelRate = std::clamp(node["levelRate"].as<float>(), 0.f, 100.f);
	if (node["maxPitch"])
		maxPitch = std::clamp(node["maxPitch"].as<float>(), 0.f, 1.57f);
	if (node["throttleRate"])
		throttleRate = std::clamp(node["throttleRate"].as<float>(), 0.f, 100.f);
	if (node["minThrottle"])
		minThrottle = std::clamp(node["minThrottle"].as<float>(), -1.f, 0.f);
	m_velocity = {0.f, 0.f, 0.f};
	m_angularVelocity = {0.f, 0.f, 0.f};
	m_throttle = 0.f;
	m_turnInput = {0.f, 0.f};
	m_mouseValid = false;
}

}// namespace owl::scene::component
