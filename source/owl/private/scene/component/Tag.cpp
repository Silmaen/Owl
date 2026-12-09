/**
 * @file Tag.cpp
 * @author Silmaen
 * @date 1/29/25
 * Copyright (c) 2025 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"
#include "scene/component/Tag.h"

namespace owl::scene::component {

void Tag::serialize(const core::Serializer& iOut) const {
	iOut.getImpl()->emitter << core::yaml::Key << key();
	iOut.getImpl()->emitter << core::yaml::BeginMap;// Tag
	iOut.getImpl()->emitter << core::yaml::Key << "tag" << core::yaml::Value << tag;
	iOut.getImpl()->emitter << core::yaml::EndMap;// Tag
}

void Tag::deserialize(const core::Serializer& iNode) {
	if (iNode.getImpl()->node["tag"])
		tag = iNode.getImpl()->node["tag"].as<std::string>();
}

}// namespace owl::scene::component
