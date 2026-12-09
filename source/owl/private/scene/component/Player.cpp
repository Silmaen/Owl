/**
 * @file Player.cpp
 * @author Silmaen
 * @date 1/29/25
 * Copyright (c) 2025 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"
#include "scene/component/Player.h"

namespace owl::scene::component {

void Player::serialize(const core::Serializer& iOut) const {
	iOut.getImpl()->emitter << core::yaml::Key << key();
	iOut.getImpl()->emitter << core::yaml::BeginMap;
	iOut.getImpl()->emitter << core::yaml::Key << "primary" << core::yaml::Value << primary;
	iOut.getImpl()->emitter << core::yaml::Key << "linearImpulse" << core::yaml::Value << player.linearImpulse;
	iOut.getImpl()->emitter << core::yaml::Key << "jumpImpulse" << core::yaml::Value << player.jumpImpulse;
	iOut.getImpl()->emitter << core::yaml::Key << "canJump" << core::yaml::Value << player.canJump;
	iOut.getImpl()->emitter << core::yaml::EndMap;
}

void Player::deserialize(const core::Serializer& iNode) {
	if (iNode.getImpl()->node["primary"])
		primary = iNode.getImpl()->node["primary"].as<bool>();
	if (iNode.getImpl()->node["linearImpulse"]) {
		player.linearImpulse = iNode.getImpl()->node["linearImpulse"].as<float>();
	}
	if (iNode.getImpl()->node["jumpImpulse"]) {
		player.jumpImpulse = iNode.getImpl()->node["jumpImpulse"].as<float>();
	}
	if (iNode.getImpl()->node["canJump"]) {
		player.canJump = iNode.getImpl()->node["canJump"].as<bool>();
	}
}

}// namespace owl::scene::component
