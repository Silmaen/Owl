/**
 * @file WorldPosition.cpp
 * @author Silmaen
 * @date 26/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"
#include "scene/component/WorldPosition.h"

#include <cstdint>

namespace owl::scene::component {

void WorldPosition::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// WorldPosition
	out << core::yaml::Key << "position" << core::yaml::Value << core::yaml::Flow << core::yaml::BeginSeq
		<< position.x() << position.y() << position.z() << core::yaml::EndSeq;
	if (frame != core::UUID{0})
		out << core::yaml::Key << "frame" << core::yaml::Value << static_cast<uint64_t>(frame);
	out << core::yaml::EndMap;// WorldPosition
}

void WorldPosition::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["position"])
		position = node["position"].as<math::vec3d>();
	frame = core::UUID{node["frame"] ? node["frame"].as<uint64_t>() : 0};
	m_synced = false;
}

}// namespace owl::scene::component
