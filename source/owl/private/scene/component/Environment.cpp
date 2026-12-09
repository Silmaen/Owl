/**
 * @file Environment.cpp
 * @author Silmaen
 * @date 21/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "data/assets/AssetReference.h"
#include "scene/component/Environment.h"

#include <string>

namespace owl::scene::component {

void Environment::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// Environment
	out << core::yaml::Key << "hdri" << core::yaml::Value << data::assets::toAssetReference(hdri.generic_string());
	out << core::yaml::Key << "intensity" << core::yaml::Value << intensity;
	out << core::yaml::Key << "ambient" << core::yaml::Value << core::yaml::Flow << core::yaml::BeginSeq << ambient.x()
		<< ambient.y() << ambient.z() << core::yaml::EndSeq;
	out << core::yaml::Key << "rotation" << core::yaml::Value << rotation;
	out << core::yaml::Key << "showSky" << core::yaml::Value << showSky;
	out << core::yaml::EndMap;// Environment
}

void Environment::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["hdri"])
		hdri = data::assets::toAssetPath(node["hdri"].as<std::string>());
	if (node["intensity"])
		intensity = node["intensity"].as<float>();
	if (const auto color = node["ambient"]; color && color.isSequence() && color.size() >= 3)
		ambient = math::vec3{color[0].as<float>(), color[1].as<float>(), color[2].as<float>()};
	if (node["rotation"])
		rotation = node["rotation"].as<float>();
	if (node["showSky"])
		showSky = node["showSky"].as<bool>();
}

}// namespace owl::scene::component
