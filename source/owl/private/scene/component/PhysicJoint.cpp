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
#include <cstdint>
#include <string>

namespace owl::scene::component {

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
	out << core::yaml::Key << "springFrequency" << core::yaml::Value << joint.springFrequency;
	out << core::yaml::Key << "springDamping" << core::yaml::Value << joint.springDamping;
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
	if (node["springFrequency"])
		joint.springFrequency = node["springFrequency"].as<float>();
	if (node["springDamping"])
		joint.springDamping = node["springDamping"].as<float>();
	if (node["breakForce"])
		joint.breakForce = std::max(node["breakForce"].as<float>(), 0.f);
	if (node["breakTorque"])
		joint.breakTorque = std::max(node["breakTorque"].as<float>(), 0.f);
}

}// namespace owl::scene::component
