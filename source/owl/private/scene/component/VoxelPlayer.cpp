/**
 * @file VoxelPlayer.cpp
 * @author Silmaen
 * @date 08/06/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "scene/component/VoxelPlayer.h"

#include <cstdint>

namespace owl::scene::component {

void VoxelPlayer::serialize(const core::Serializer& iOut) const {
	auto& emitter = iOut.getImpl()->emitter;
	emitter << core::yaml::Key << key();
	emitter << core::yaml::BeginMap;// VoxelPlayer
	emitter << core::yaml::Key << "WalkSpeed" << core::yaml::Value << walkSpeed;
	emitter << core::yaml::Key << "RunSpeed" << core::yaml::Value << runSpeed;
	emitter << core::yaml::Key << "JumpSpeed" << core::yaml::Value << jumpSpeed;
	emitter << core::yaml::Key << "Gravity" << core::yaml::Value << gravity;
	emitter << core::yaml::Key << "LookSpeed" << core::yaml::Value << lookSpeed;
	emitter << core::yaml::Key << "MouseSensitivity" << core::yaml::Value << mouseSensitivity;
	emitter << core::yaml::Key << "FlySpeed" << core::yaml::Value << flySpeed;
	emitter << core::yaml::Key << "SuperSpeedMultiplier" << core::yaml::Value << superSpeedMultiplier;
	emitter << core::yaml::Key << "HalfExtents" << core::yaml::Value << core::yaml::Flow << core::yaml::BeginSeq
			<< halfExtents.x() << halfExtents.y() << halfExtents.z() << core::yaml::EndSeq;
	emitter << core::yaml::Key << "Reach" << core::yaml::Value << reach;
	emitter << core::yaml::Key << "PlaceBlock" << core::yaml::Value << static_cast<uint32_t>(placeBlock);
	emitter << core::yaml::Key << "CaptureCursor" << core::yaml::Value << captureCursor;
	if (!canFly)
		emitter << core::yaml::Key << "CanFly" << core::yaml::Value << false;
	emitter << core::yaml::EndMap;// VoxelPlayer
}

void VoxelPlayer::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["WalkSpeed"])
		walkSpeed = node["WalkSpeed"].as<float>();
	if (node["RunSpeed"])
		runSpeed = node["RunSpeed"].as<float>();
	if (node["JumpSpeed"])
		jumpSpeed = node["JumpSpeed"].as<float>();
	if (node["Gravity"])
		gravity = node["Gravity"].as<float>();
	if (node["LookSpeed"])
		lookSpeed = node["LookSpeed"].as<float>();
	if (node["MouseSensitivity"])
		mouseSensitivity = node["MouseSensitivity"].as<float>();
	if (node["FlySpeed"])
		flySpeed = node["FlySpeed"].as<float>();
	if (node["SuperSpeedMultiplier"])
		superSpeedMultiplier = node["SuperSpeedMultiplier"].as<float>();
	if (const auto he = node["HalfExtents"]; he && he.isSequence() && he.size() >= 3)
		halfExtents = math::vec3{he[0].as<float>(), he[1].as<float>(), he[2].as<float>()};
	if (node["Reach"])
		reach = node["Reach"].as<float>();
	if (node["PlaceBlock"])
		placeBlock = static_cast<data::voxel::BlockId>(node["PlaceBlock"].as<uint32_t>());
	if (node["CaptureCursor"])
		captureCursor = node["CaptureCursor"].as<bool>();
	canFly = node["CanFly"] ? node["CanFly"].as<bool>() : true;
}

}// namespace owl::scene::component
