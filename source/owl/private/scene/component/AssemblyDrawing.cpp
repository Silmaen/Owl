/**
 * @file AssemblyDrawing.cpp
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "scene/component/AssemblyDrawing.h"

namespace owl::scene::component {

void AssemblyDrawing::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// AssemblyDrawing
	out << core::yaml::Key << "merge" << core::yaml::Value << merge;
	out << core::yaml::Key << "impostor" << core::yaml::Value << impostor;
	out << core::yaml::EndMap;// AssemblyDrawing
}

void AssemblyDrawing::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	merge = node["merge"] ? node["merge"].as<bool>() : true;
	impostor = node["impostor"] && node["impostor"].as<bool>();
}

}// namespace owl::scene::component
