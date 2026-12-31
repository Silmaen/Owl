/**
 * @file UiCheckbox.cpp
 * @author Silmaen
 * @date 31/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "UiStyleYaml.h"
#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"
#include "scene/component/UiCheckbox.h"

namespace owl::scene::component {

void UiCheckbox::serialize(const core::Serializer& iOut) const {
	iOut.getImpl()->emitter << core::yaml::Key << key();
	iOut.getImpl()->emitter << core::yaml::BeginMap;
	iOut.getImpl()->emitter << core::yaml::Key << "label" << core::yaml::Value << label;
	iOut.getImpl()->emitter << core::yaml::Key << "checked" << core::yaml::Value << checked;
	iOut.getImpl()->emitter << core::yaml::Key << "enabled" << core::yaml::Value << enabled;
	iOut.getImpl()->emitter << core::yaml::Key << "group" << core::yaml::Value << group;
	iOut.getImpl()->emitter << core::yaml::Key << "boxSize" << core::yaml::Value << boxSize;
	iOut.getImpl()->emitter << core::yaml::Key << "spacing" << core::yaml::Value << spacing;
	iOut.getImpl()->emitter << core::yaml::Key << "fontSize" << core::yaml::Value << fontSize;
	iOut.getImpl()->emitter << core::yaml::Key << "boxColor" << core::yaml::Value << boxColor;
	iOut.getImpl()->emitter << core::yaml::Key << "hoverColor" << core::yaml::Value << hoverColor;
	iOut.getImpl()->emitter << core::yaml::Key << "checkedColor" << core::yaml::Value << checkedColor;
	iOut.getImpl()->emitter << core::yaml::Key << "markColor" << core::yaml::Value << markColor;
	iOut.getImpl()->emitter << core::yaml::Key << "textColor" << core::yaml::Value << textColor;
	iOut.getImpl()->emitter << core::yaml::Key << "disabledTint" << core::yaml::Value << disabledTint;
	iOut.getImpl()->emitter << core::yaml::Key << "onChangeCallback" << core::yaml::Value << onChangeCallback;
	utils::emitBox(iOut.getImpl()->emitter, box);
	utils::emitStyleRef(iOut.getImpl()->emitter, style);
	iOut.getImpl()->emitter << core::yaml::EndMap;
}

void UiCheckbox::deserialize(const core::Serializer& iNode) {
	if (iNode.getImpl()->node["label"])
		label = iNode.getImpl()->node["label"].as<std::string>();
	if (iNode.getImpl()->node["checked"])
		checked = iNode.getImpl()->node["checked"].as<bool>();
	if (iNode.getImpl()->node["enabled"])
		enabled = iNode.getImpl()->node["enabled"].as<bool>();
	if (iNode.getImpl()->node["group"])
		group = iNode.getImpl()->node["group"].as<std::string>();
	if (iNode.getImpl()->node["boxSize"])
		boxSize = iNode.getImpl()->node["boxSize"].as<float>();
	if (iNode.getImpl()->node["spacing"])
		spacing = iNode.getImpl()->node["spacing"].as<float>();
	if (iNode.getImpl()->node["fontSize"])
		fontSize = iNode.getImpl()->node["fontSize"].as<float>();
	if (iNode.getImpl()->node["boxColor"])
		boxColor = iNode.getImpl()->node["boxColor"].as<math::vec4>();
	if (iNode.getImpl()->node["hoverColor"])
		hoverColor = iNode.getImpl()->node["hoverColor"].as<math::vec4>();
	if (iNode.getImpl()->node["checkedColor"])
		checkedColor = iNode.getImpl()->node["checkedColor"].as<math::vec4>();
	if (iNode.getImpl()->node["markColor"])
		markColor = iNode.getImpl()->node["markColor"].as<math::vec4>();
	if (iNode.getImpl()->node["textColor"])
		textColor = iNode.getImpl()->node["textColor"].as<math::vec4>();
	if (iNode.getImpl()->node["disabledTint"])
		disabledTint = iNode.getImpl()->node["disabledTint"].as<math::vec4>();
	if (iNode.getImpl()->node["onChangeCallback"])
		onChangeCallback = iNode.getImpl()->node["onChangeCallback"].as<std::string>();
	utils::readBox(iNode.getImpl()->node, box);
	utils::readStyleRef(iNode.getImpl()->node, style);
}

}// namespace owl::scene::component
