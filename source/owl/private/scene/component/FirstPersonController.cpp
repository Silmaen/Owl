/**
 * @file FirstPersonController.cpp
 * @author Silmaen
 * @date 22/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "scene/component/FirstPersonController.h"

#include <algorithm>

namespace owl::scene::component {

void FirstPersonController::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// FirstPersonController
	out << core::yaml::Key << "enabled" << core::yaml::Value << enabled;
	out << core::yaml::Key << "walkSpeed" << core::yaml::Value << walkSpeed;
	out << core::yaml::Key << "runSpeed" << core::yaml::Value << runSpeed;
	out << core::yaml::Key << "lookSpeed" << core::yaml::Value << lookSpeed;
	out << core::yaml::Key << "mouseSensitivity" << core::yaml::Value << mouseSensitivity;
	out << core::yaml::Key << "captureCursor" << core::yaml::Value << captureCursor;
	out << core::yaml::Key << "eyeHeight" << core::yaml::Value << eyeHeight;
	out << core::yaml::Key << "height" << core::yaml::Value << height;
	out << core::yaml::Key << "radius" << core::yaml::Value << radius;
	out << core::yaml::Key << "stepHeight" << core::yaml::Value << stepHeight;
	out << core::yaml::Key << "gravity" << core::yaml::Value << gravity;
	out << core::yaml::Key << "jumpSpeed" << core::yaml::Value << jumpSpeed;
	out << core::yaml::Key << "reach" << core::yaml::Value << reach;
	out << core::yaml::EndMap;// FirstPersonController
}

void FirstPersonController::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["enabled"])
		enabled = node["enabled"].as<bool>();
	if (node["walkSpeed"])
		walkSpeed = std::clamp(node["walkSpeed"].as<float>(), 0.f, 50.f);
	if (node["runSpeed"])
		runSpeed = std::clamp(node["runSpeed"].as<float>(), 0.f, 50.f);
	if (node["lookSpeed"])
		lookSpeed = std::clamp(node["lookSpeed"].as<float>(), 0.f, 20.f);
	if (node["mouseSensitivity"])
		mouseSensitivity = std::clamp(node["mouseSensitivity"].as<float>(), 0.0001f, 0.05f);
	if (node["captureCursor"])
		captureCursor = node["captureCursor"].as<bool>();
	if (node["eyeHeight"])
		eyeHeight = std::clamp(node["eyeHeight"].as<float>(), 0.1f, 10.f);
	if (node["height"])
		height = std::clamp(node["height"].as<float>(), 0.2f, 10.f);
	if (node["radius"])
		radius = std::clamp(node["radius"].as<float>(), 0.05f, 5.f);
	if (node["stepHeight"])
		stepHeight = std::clamp(node["stepHeight"].as<float>(), 0.f, 2.f);
	if (node["gravity"])
		gravity = std::clamp(node["gravity"].as<float>(), 0.f, 100.f);
	if (node["jumpSpeed"])
		jumpSpeed = std::clamp(node["jumpSpeed"].as<float>(), 0.f, 50.f);
	if (node["reach"])
		reach = std::clamp(node["reach"].as<float>(), 0.f, 50.f);
	eyeHeight = std::min(eyeHeight, height);
	m_worldReady = false;
	m_target = core::UUID{0};
}

}// namespace owl::scene::component
