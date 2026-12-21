/**
 * @file Subspace.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "scene/component/Subspace.h"

#include <algorithm>
#include <cstdint>

namespace owl::scene::component {

void Subspace::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// Subspace
	out << core::yaml::Key << "id" << core::yaml::Value << id;
	if (player != noPlayer)
		out << core::yaml::Key << "player" << core::yaml::Value << player;
	out << core::yaml::EndMap;// Subspace
}

void Subspace::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["id"])
		id = std::min(node["id"].as<uint32_t>(), maxId);
	player = node["player"] ? node["player"].as<uint32_t>() : noPlayer;
}

}// namespace owl::scene::component
