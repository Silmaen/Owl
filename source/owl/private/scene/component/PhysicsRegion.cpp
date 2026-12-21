/**
 * @file PhysicsRegion.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "scene/component/PhysicsRegion.h"

#include <algorithm>
#include <cstdint>

namespace owl::scene::component {

void PhysicsRegion::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// PhysicsRegion
	out << core::yaml::Key << "region" << core::yaml::Value << region;
	out << core::yaml::EndMap;// PhysicsRegion
}

void PhysicsRegion::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["region"])
		region = std::min(node["region"].as<uint32_t>(), maxAuthoredRegion);
}

}// namespace owl::scene::component
