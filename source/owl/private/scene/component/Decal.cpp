/**
 * @file Decal.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"
#include "scene/component/Decal.h"

#include <algorithm>
#include <string>

namespace owl::scene::component {

void Decal::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// Decal
	out << core::yaml::Key << "enabled" << core::yaml::Value << enabled;
	if (texture)
		out << core::yaml::Key << "texture" << core::yaml::Value << texture->getSerializeString();
	out << core::yaml::Key << "tint" << core::yaml::Value << tint;
	out << core::yaml::Key << "depthFade" << core::yaml::Value << depthFade;
	out << core::yaml::Key << "angleFade" << core::yaml::Value << angleFade;
	out << core::yaml::EndMap;// Decal
}

void Decal::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["enabled"])
		enabled = node["enabled"].as<bool>();
	if (node["texture"])
		texture =
				renderer::gpu::Texture2D::createFromSerializedForDeserialize(iNode, node["texture"].as<std::string>());
	if (node["tint"])
		tint = node["tint"].as<math::vec4>();
	if (node["depthFade"])
		depthFade = std::clamp(node["depthFade"].as<float>(), 0.f, 1.f);
	if (node["angleFade"])
		angleFade = std::clamp(node["angleFade"].as<float>(), 0.f, 1.f);
}

}// namespace owl::scene::component
