/**
 * @file UiTooltip.cpp
 * @author Silmaen
 * @date 15/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"
#include "scene/component/UiTooltip.h"

#include "Vec2Yaml.h"

namespace owl::scene::component {

void UiTooltip::serialize(const core::Serializer& iOut) const {
	auto& emitter = iOut.getImpl()->emitter;
	emitter << core::yaml::Key << key();
	emitter << core::yaml::BeginMap;
	emitter << core::yaml::Key << "text" << core::yaml::Value << text;
	emitter << core::yaml::Key << "delay" << core::yaml::Value << delay;
	emitter << core::yaml::Key << "fontSize" << core::yaml::Value << fontSize;
	emitter << core::yaml::Key << "padding" << core::yaml::Value << padding;
	emitVec2(emitter, "offset", offset);
	emitter << core::yaml::Key << "backgroundColor" << core::yaml::Value << backgroundColor;
	emitter << core::yaml::Key << "textColor" << core::yaml::Value << textColor;
	emitter << core::yaml::EndMap;
}

void UiTooltip::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["text"])
		text = node["text"].as<std::string>();
	if (node["delay"])
		delay = node["delay"].as<float>();
	if (node["fontSize"])
		fontSize = node["fontSize"].as<float>();
	if (node["padding"])
		padding = node["padding"].as<float>();
	readVec2(node, "offset", offset);
	if (node["backgroundColor"])
		backgroundColor = node["backgroundColor"].as<math::vec4>();
	if (node["textColor"])
		textColor = node["textColor"].as<math::vec4>();
}

}// namespace owl::scene::component
