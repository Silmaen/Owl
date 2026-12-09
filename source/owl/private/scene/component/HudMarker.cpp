/**
 * @file HudMarker.cpp
 * @author Silmaen
 * @date 31/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"
#include "scene/component/HudMarker.h"

#include "Vec2Yaml.h"

namespace owl::scene::component {

void HudMarker::serialize(const core::Serializer& iOut) const {
	auto& emitter = iOut.getImpl()->emitter;
	emitter << core::yaml::Key << key();
	emitter << core::yaml::BeginMap;
	emitter << core::yaml::Key << "enabled" << core::yaml::Value << enabled;
	if (icon)
		emitter << core::yaml::Key << "icon" << core::yaml::Value << icon->getSerializeString();
	emitter << core::yaml::Key << "color" << core::yaml::Value << color;
	emitVec2(emitter, "size", size);
	emitter << core::yaml::Key << "offset" << core::yaml::Value << offset;
	if (!label.empty())
		emitter << core::yaml::Key << "label" << core::yaml::Value << label;
	emitter << core::yaml::Key << "labelColor" << core::yaml::Value << labelColor;
	emitter << core::yaml::Key << "fontSize" << core::yaml::Value << fontSize;
	emitter << core::yaml::Key << "showDistance" << core::yaml::Value << showDistance;
	emitter << core::yaml::Key << "maxDistance" << core::yaml::Value << maxDistance;
	emitter << core::yaml::Key << "offscreenIndicator" << core::yaml::Value << offscreenIndicator;
	emitter << core::yaml::Key << "edgeMargin" << core::yaml::Value << edgeMargin;
	if (arrow)
		emitter << core::yaml::Key << "arrow" << core::yaml::Value << arrow->getSerializeString();
	emitter << core::yaml::EndMap;
}

void HudMarker::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["enabled"])
		enabled = node["enabled"].as<bool>();
	if (node["icon"])
		icon = renderer::gpu::Texture2D::createFromSerializedForDeserialize(iNode, node["icon"].as<std::string>());
	if (node["color"])
		color = node["color"].as<math::vec4>();
	readVec2(node, "size", size);
	if (node["offset"])
		offset = node["offset"].as<math::vec3>();
	if (node["label"])
		label = node["label"].as<std::string>();
	if (node["labelColor"])
		labelColor = node["labelColor"].as<math::vec4>();
	if (node["fontSize"])
		fontSize = node["fontSize"].as<float>();
	if (node["showDistance"])
		showDistance = node["showDistance"].as<bool>();
	if (node["maxDistance"])
		maxDistance = node["maxDistance"].as<float>();
	if (node["offscreenIndicator"])
		offscreenIndicator = node["offscreenIndicator"].as<bool>();
	if (node["edgeMargin"])
		edgeMargin = node["edgeMargin"].as<float>();
	if (node["arrow"])
		arrow = renderer::gpu::Texture2D::createFromSerializedForDeserialize(iNode, node["arrow"].as<std::string>());
}

}// namespace owl::scene::component
