/**
 * @file PhysicJoint.cpp
 * @author Silmaen
 * @date 05/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"
#include "scene/component/PhysicJoint.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace owl::scene::component {

namespace {

void writeModes(core::YamlEmitter& ioOut, const char* iKey, const std::array<SceneJoint::AxisMode, 3>& iModes) {
	ioOut << core::yaml::Key << iKey << core::yaml::Value << core::yaml::Flow << core::yaml::BeginSeq;
	for (const auto mode: iModes) ioOut << std::string(magic_enum::enum_name(mode));
	ioOut << core::yaml::EndSeq;
}

void readModes(const core::YamlNode& iList, std::array<SceneJoint::AxisMode, 3>& oModes) {
	if (!iList.isSequence())
		return;
	size_t index = 0;
	for (const auto item: iList) {
		if (index >= oModes.size())
			break;
		oModes[index] = magic_enum::enum_cast<SceneJoint::AxisMode>(item.as<std::string>()).value_or(oModes[index]);
		++index;
	}
}

}// namespace

void PhysicJoint::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// PhysicJoint
	out << core::yaml::Key << "type" << core::yaml::Value << std::string(magic_enum::enum_name(joint.type));
	out << core::yaml::Key << "connected" << core::yaml::Value << static_cast<uint64_t>(joint.connected);
	out << core::yaml::Key << "anchor" << core::yaml::Value << joint.anchor;
	out << core::yaml::Key << "connectedAnchor" << core::yaml::Value << joint.connectedAnchor;
	out << core::yaml::Key << "axis" << core::yaml::Value << joint.axis;
	out << core::yaml::Key << "limited" << core::yaml::Value << joint.limited;
	out << core::yaml::Key << "lowerLimit" << core::yaml::Value << joint.lowerLimit;
	out << core::yaml::Key << "upperLimit" << core::yaml::Value << joint.upperLimit;
	out << core::yaml::Key << "motor" << core::yaml::Value << joint.motor;
	out << core::yaml::Key << "motorSpeed" << core::yaml::Value << joint.motorSpeed;
	out << core::yaml::Key << "motorForce" << core::yaml::Value << joint.motorForce;
	if (joint.motorMode != SceneJoint::MotorMode::Velocity) {
		out << core::yaml::Key << "motorMode" << core::yaml::Value
			<< std::string(magic_enum::enum_name(joint.motorMode));
		out << core::yaml::Key << "motorTarget" << core::yaml::Value << joint.motorTarget;
		out << core::yaml::Key << "motorGain" << core::yaml::Value << joint.motorGain;
	}
	out << core::yaml::Key << "springFrequency" << core::yaml::Value << joint.springFrequency;
	out << core::yaml::Key << "springDamping" << core::yaml::Value << joint.springDamping;
	if (joint.type == SceneJoint::Type::SixDof) {
		writeModes(out, "linearMode", joint.linearMode);
		out << core::yaml::Key << "linearLower" << core::yaml::Value << joint.linearLower;
		out << core::yaml::Key << "linearUpper" << core::yaml::Value << joint.linearUpper;
		writeModes(out, "angularMode", joint.angularMode);
		out << core::yaml::Key << "angularLower" << core::yaml::Value << joint.angularLower;
		out << core::yaml::Key << "angularUpper" << core::yaml::Value << joint.angularUpper;
	}
	if (joint.breakForce > 0.f)
		out << core::yaml::Key << "breakForce" << core::yaml::Value << joint.breakForce;
	if (joint.breakTorque > 0.f)
		out << core::yaml::Key << "breakTorque" << core::yaml::Value << joint.breakTorque;
	out << core::yaml::EndMap;// PhysicJoint
}

void PhysicJoint::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	joint = {};
	if (node["type"])
		joint.type = magic_enum::enum_cast<SceneJoint::Type>(node["type"].as<std::string>()).value_or(joint.type);
	if (node["connected"])
		joint.connected = core::UUID{node["connected"].as<uint64_t>()};
	if (node["anchor"])
		joint.anchor = node["anchor"].as<math::vec3f>();
	if (node["connectedAnchor"])
		joint.connectedAnchor = node["connectedAnchor"].as<math::vec3f>();
	if (node["axis"])
		joint.axis = node["axis"].as<math::vec3f>();
	if (node["limited"])
		joint.limited = node["limited"].as<bool>();
	if (node["lowerLimit"])
		joint.lowerLimit = node["lowerLimit"].as<float>();
	if (node["upperLimit"])
		joint.upperLimit = node["upperLimit"].as<float>();
	if (node["motor"])
		joint.motor = node["motor"].as<bool>();
	if (node["motorSpeed"])
		joint.motorSpeed = node["motorSpeed"].as<float>();
	if (node["motorForce"])
		joint.motorForce = node["motorForce"].as<float>();
	if (node["motorMode"])
		joint.motorMode = magic_enum::enum_cast<SceneJoint::MotorMode>(node["motorMode"].as<std::string>())
								  .value_or(joint.motorMode);
	if (node["motorTarget"])
		joint.motorTarget = node["motorTarget"].as<float>();
	if (node["motorGain"])
		joint.motorGain = std::clamp(node["motorGain"].as<float>(), 0.01f, 100.f);
	if (node["springFrequency"])
		joint.springFrequency = node["springFrequency"].as<float>();
	if (node["springDamping"])
		joint.springDamping = node["springDamping"].as<float>();
	readModes(node["linearMode"], joint.linearMode);
	readModes(node["angularMode"], joint.angularMode);
	if (node["linearLower"])
		joint.linearLower = node["linearLower"].as<math::vec3f>();
	if (node["linearUpper"])
		joint.linearUpper = node["linearUpper"].as<math::vec3f>();
	if (node["angularLower"])
		joint.angularLower = node["angularLower"].as<math::vec3f>();
	if (node["angularUpper"])
		joint.angularUpper = node["angularUpper"].as<math::vec3f>();
	if (node["breakForce"])
		joint.breakForce = std::max(node["breakForce"].as<float>(), 0.f);
	if (node["breakTorque"])
		joint.breakTorque = std::max(node["breakTorque"].as<float>(), 0.f);
}

}// namespace owl::scene::component
