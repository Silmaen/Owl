/**
 * @file CharacterController.cpp
 * @author Silmaen
 * @date 20/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "scene/component/CharacterController.h"

#include <algorithm>

namespace owl::scene::component {

void CharacterController::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// CharacterController
	out << core::yaml::Key << "enabled" << core::yaml::Value << enabled;
	out << core::yaml::Key << "radius" << core::yaml::Value << radius;
	out << core::yaml::Key << "height" << core::yaml::Value << height;
	out << core::yaml::Key << "maxSlope" << core::yaml::Value << maxSlope;
	out << core::yaml::Key << "stepHeight" << core::yaml::Value << stepHeight;
	out << core::yaml::Key << "walkSpeed" << core::yaml::Value << walkSpeed;
	out << core::yaml::Key << "jumpSpeed" << core::yaml::Value << jumpSpeed;
	out << core::yaml::Key << "mass" << core::yaml::Value << mass;
	out << core::yaml::Key << "gravityScale" << core::yaml::Value << gravityScale;
	if (freeFloat)
		out << core::yaml::Key << "freeFloat" << core::yaml::Value << freeFloat;
	out << core::yaml::EndMap;// CharacterController
}

void CharacterController::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["enabled"])
		enabled = node["enabled"].as<bool>();
	if (node["radius"])
		radius = std::clamp(node["radius"].as<float>(), 0.05f, 50.f);
	if (node["height"])
		height = std::clamp(node["height"].as<float>(), 0.1f, 100.f);
	if (node["maxSlope"])
		maxSlope = std::clamp(node["maxSlope"].as<float>(), 0.f, 89.f);
	if (node["stepHeight"])
		stepHeight = std::clamp(node["stepHeight"].as<float>(), 0.f, 10.f);
	if (node["walkSpeed"])
		walkSpeed = std::clamp(node["walkSpeed"].as<float>(), 0.f, 1000.f);
	if (node["jumpSpeed"])
		jumpSpeed = std::clamp(node["jumpSpeed"].as<float>(), 0.f, 1000.f);
	if (node["mass"])
		mass = std::clamp(node["mass"].as<float>(), 0.1f, 1.e6f);
	if (node["gravityScale"])
		gravityScale = std::clamp(node["gravityScale"].as<float>(), 0.f, 100.f);
	freeFloat = node["freeFloat"] ? node["freeFloat"].as<bool>() : false;
	m_moveInput = {0.f, 0.f};
	m_jump = false;
	m_velocity = {0.f, 0.f, 0.f};
	m_up = {0.f, 1.f, 0.f};
	m_grounded = false;
	m_characterId = 0;
}

}// namespace owl::scene::component
