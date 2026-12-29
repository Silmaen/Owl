/**
 * @file WheeledVehicle.cpp
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"
#include "scene/component/WheeledVehicle.h"

#include <algorithm>

namespace owl::scene::component {

namespace {

void writeWheel(core::YamlEmitter& ioOut, const WheeledVehicle::Wheel& iWheel) {
	ioOut << core::yaml::BeginMap;
	ioOut << core::yaml::Key << "attachment" << core::yaml::Value << iWheel.attachment;
	ioOut << core::yaml::Key << "radius" << core::yaml::Value << iWheel.radius;
	ioOut << core::yaml::Key << "width" << core::yaml::Value << iWheel.width;
	ioOut << core::yaml::Key << "suspensionLength" << core::yaml::Value << iWheel.suspensionLength;
	ioOut << core::yaml::Key << "suspensionTravel" << core::yaml::Value << iWheel.suspensionTravel;
	ioOut << core::yaml::Key << "suspensionFrequency" << core::yaml::Value << iWheel.suspensionFrequency;
	ioOut << core::yaml::Key << "suspensionDamping" << core::yaml::Value << iWheel.suspensionDamping;
	ioOut << core::yaml::Key << "steerable" << core::yaml::Value << iWheel.steerable;
	ioOut << core::yaml::Key << "driven" << core::yaml::Value << iWheel.driven;
	ioOut << core::yaml::Key << "braked" << core::yaml::Value << iWheel.braked;
	if (!iWheel.enabled)
		ioOut << core::yaml::Key << "enabled" << core::yaml::Value << iWheel.enabled;
	if (iWheel.friction < 1.f || iWheel.friction > 1.f)
		ioOut << core::yaml::Key << "friction" << core::yaml::Value << iWheel.friction;
	if (iWheel.brakeShare < 1.f)
		ioOut << core::yaml::Key << "brakeShare" << core::yaml::Value << iWheel.brakeShare;
	if (iWheel.steerShare < 1.f || iWheel.steerShare > 1.f)
		ioOut << core::yaml::Key << "steerShare" << core::yaml::Value << iWheel.steerShare;
	ioOut << core::yaml::EndMap;
}

auto readWheel(const core::YamlNode& iNode) -> WheeledVehicle::Wheel {
	WheeledVehicle::Wheel wheel;
	if (iNode["attachment"])
		wheel.attachment = iNode["attachment"].as<math::vec3f>();
	if (iNode["radius"])
		wheel.radius = std::max(iNode["radius"].as<float>(), 0.01f);
	if (iNode["width"])
		wheel.width = std::max(iNode["width"].as<float>(), 0.01f);
	if (iNode["suspensionLength"])
		wheel.suspensionLength = std::max(iNode["suspensionLength"].as<float>(), 0.02f);
	if (iNode["suspensionTravel"])
		wheel.suspensionTravel = std::max(iNode["suspensionTravel"].as<float>(), 0.01f);
	if (iNode["suspensionFrequency"])
		wheel.suspensionFrequency = std::max(iNode["suspensionFrequency"].as<float>(), 0.1f);
	if (iNode["suspensionDamping"])
		wheel.suspensionDamping = std::max(iNode["suspensionDamping"].as<float>(), 0.f);
	if (iNode["steerable"])
		wheel.steerable = iNode["steerable"].as<bool>();
	if (iNode["driven"])
		wheel.driven = iNode["driven"].as<bool>();
	if (iNode["braked"])
		wheel.braked = iNode["braked"].as<bool>();
	if (iNode["enabled"])
		wheel.enabled = iNode["enabled"].as<bool>();
	if (iNode["friction"])
		wheel.friction = std::max(iNode["friction"].as<float>(), 0.f);
	if (iNode["brakeShare"])
		wheel.brakeShare = std::clamp(iNode["brakeShare"].as<float>(), 0.f, 1.f);
	if (iNode["steerShare"])
		wheel.steerShare = std::clamp(iNode["steerShare"].as<float>(), -1.f, 1.f);
	return wheel;
}

}// namespace

void WheeledVehicle::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// WheeledVehicle
	out << core::yaml::Key << "up" << core::yaml::Value << up;
	out << core::yaml::Key << "forward" << core::yaml::Value << forward;
	out << core::yaml::Key << "engineTorque" << core::yaml::Value << engineTorque;
	out << core::yaml::Key << "brakeTorque" << core::yaml::Value << brakeTorque;
	out << core::yaml::Key << "maxSteerAngle" << core::yaml::Value << maxSteerAngle;
	out << core::yaml::Key << "wheels" << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& wheel: wheels) writeWheel(out, wheel);
	out << core::yaml::EndSeq;
	out << core::yaml::EndMap;// WheeledVehicle
}

void WheeledVehicle::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	*this = {};
	if (node["up"])
		up = node["up"].as<math::vec3f>();
	if (node["forward"])
		forward = node["forward"].as<math::vec3f>();
	if (node["engineTorque"])
		engineTorque = std::max(node["engineTorque"].as<float>(), 0.f);
	if (node["brakeTorque"])
		brakeTorque = std::max(node["brakeTorque"].as<float>(), 0.f);
	if (node["maxSteerAngle"])
		maxSteerAngle = std::clamp(node["maxSteerAngle"].as<float>(), 0.f, 89.f);
	if (const auto list = node["wheels"]; list.isSequence())
		for (const auto item: list) wheels.push_back(readWheel(item));
}

}// namespace owl::scene::component
