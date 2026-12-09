/**
 * @file EntityLink.cpp
 * @author Silmaen
 * @date 1/29/25
 * Copyright (c) 2025 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "scene/component/EntityLink.h"

#include <cstdint>

namespace owl::scene::component {

void EntityLink::serialize(const core::Serializer& iOut) const {
	iOut.getImpl()->emitter << core::yaml::Key << key();
	iOut.getImpl()->emitter << core::yaml::BeginMap;// Tag
	if (linkedEntityId != core::UUID{0})
		iOut.getImpl()->emitter << core::yaml::Key << "linkedEntityId" << core::yaml::Value
								<< static_cast<uint64_t>(linkedEntityId);
	iOut.getImpl()->emitter << core::yaml::Key << "linkedEntityName" << core::yaml::Value << linkedEntityName;
	iOut.getImpl()->emitter << core::yaml::EndMap;// Tag
}

void EntityLink::deserialize(const core::Serializer& iNode) {
	if (iNode.getImpl()->node["linkedEntityId"])
		linkedEntityId = core::UUID{iNode.getImpl()->node["linkedEntityId"].as<uint64_t>()};
	if (iNode.getImpl()->node["linkedEntityName"])
		linkedEntityName = iNode.getImpl()->node["linkedEntityName"].as<std::string>();
}

}// namespace owl::scene::component
