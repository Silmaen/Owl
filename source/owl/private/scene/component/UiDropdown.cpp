/**
 * @file UiDropdown.cpp
 * @author Silmaen
 * @date 31/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "UiStyleYaml.h"
#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"
#include "scene/component/UiDropdown.h"

#include <cstdint>

namespace owl::scene::component {

void UiDropdown::serialize(const core::Serializer& iOut) const {
	auto& emitter = iOut.getImpl()->emitter;
	emitter << core::yaml::Key << key();
	emitter << core::yaml::BeginMap;
	emitter << core::yaml::Key << "options" << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& option: options) emitter << option;
	emitter << core::yaml::EndSeq;
	emitter << core::yaml::Key << "selectedIndex" << core::yaml::Value << selectedIndex;
	emitter << core::yaml::Key << "placeholder" << core::yaml::Value << placeholder;
	emitter << core::yaml::Key << "enabled" << core::yaml::Value << enabled;
	emitter << core::yaml::Key << "maxVisible" << core::yaml::Value << maxVisible;
	emitter << core::yaml::Key << "fontSize" << core::yaml::Value << fontSize;
	emitter << core::yaml::Key << "backgroundColor" << core::yaml::Value << backgroundColor;
	emitter << core::yaml::Key << "hoverColor" << core::yaml::Value << hoverColor;
	emitter << core::yaml::Key << "textColor" << core::yaml::Value << textColor;
	emitter << core::yaml::Key << "listColor" << core::yaml::Value << listColor;
	emitter << core::yaml::Key << "listHoverColor" << core::yaml::Value << listHoverColor;
	emitter << core::yaml::Key << "disabledTint" << core::yaml::Value << disabledTint;
	emitter << core::yaml::Key << "onChangeCallback" << core::yaml::Value << onChangeCallback;
	utils::emitBox(emitter, box);
	utils::emitStyleRef(emitter, style);
	emitter << core::yaml::EndMap;
}

void UiDropdown::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (const auto list = node["options"]; list && list.isSequence()) {
		options.clear();
		for (const auto item: list) options.push_back(item.as<std::string>());
	}
	if (node["selectedIndex"])
		selectedIndex = node["selectedIndex"].as<int32_t>();
	if (node["placeholder"])
		placeholder = node["placeholder"].as<std::string>();
	if (node["enabled"])
		enabled = node["enabled"].as<bool>();
	if (node["maxVisible"])
		maxVisible = node["maxVisible"].as<int32_t>();
	if (node["fontSize"])
		fontSize = node["fontSize"].as<float>();
	if (node["backgroundColor"])
		backgroundColor = node["backgroundColor"].as<math::vec4>();
	if (node["hoverColor"])
		hoverColor = node["hoverColor"].as<math::vec4>();
	if (node["textColor"])
		textColor = node["textColor"].as<math::vec4>();
	if (node["listColor"])
		listColor = node["listColor"].as<math::vec4>();
	if (node["listHoverColor"])
		listHoverColor = node["listHoverColor"].as<math::vec4>();
	if (node["disabledTint"])
		disabledTint = node["disabledTint"].as<math::vec4>();
	if (node["onChangeCallback"])
		onChangeCallback = node["onChangeCallback"].as<std::string>();
	utils::readBox(node, box);
	utils::readStyleRef(node, style);
}

}// namespace owl::scene::component
