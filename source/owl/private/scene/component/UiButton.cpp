/**
 * @file UiButton.cpp
 * @author Silmaen
 * @date 10/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "UiStyleYaml.h"
#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"
#include "scene/component/UiButton.h"

namespace owl::scene::component {

void UiButton::serialize(const core::Serializer& iOut) const {
	iOut.getImpl()->emitter << core::yaml::Key << key();
	iOut.getImpl()->emitter << core::yaml::BeginMap;
	iOut.getImpl()->emitter << core::yaml::Key << "normalColor" << core::yaml::Value << normalColor;
	iOut.getImpl()->emitter << core::yaml::Key << "hoverColor" << core::yaml::Value << hoverColor;
	iOut.getImpl()->emitter << core::yaml::Key << "pressedColor" << core::yaml::Value << pressedColor;
	iOut.getImpl()->emitter << core::yaml::Key << "disabledColor" << core::yaml::Value << disabledColor;
	iOut.getImpl()->emitter << core::yaml::Key << "onClickCallback" << core::yaml::Value << onClickCallback;
	iOut.getImpl()->emitter << core::yaml::Key << "clickSound" << core::yaml::Value << clickSound;
	utils::emitBox(iOut.getImpl()->emitter, box);
	utils::emitStyleRef(iOut.getImpl()->emitter, style);
	iOut.getImpl()->emitter << core::yaml::EndMap;
}

void UiButton::deserialize(const core::Serializer& iNode) {
	if (iNode.getImpl()->node["normalColor"])
		normalColor = iNode.getImpl()->node["normalColor"].as<math::vec4>();
	if (iNode.getImpl()->node["hoverColor"])
		hoverColor = iNode.getImpl()->node["hoverColor"].as<math::vec4>();
	if (iNode.getImpl()->node["pressedColor"])
		pressedColor = iNode.getImpl()->node["pressedColor"].as<math::vec4>();
	if (iNode.getImpl()->node["disabledColor"])
		disabledColor = iNode.getImpl()->node["disabledColor"].as<math::vec4>();
	if (iNode.getImpl()->node["onClickCallback"])
		onClickCallback = iNode.getImpl()->node["onClickCallback"].as<std::string>();
	if (iNode.getImpl()->node["clickSound"])
		clickSound = iNode.getImpl()->node["clickSound"].as<std::string>();
	state = State::Normal;
	utils::readBox(iNode.getImpl()->node, box);
	utils::readStyleRef(iNode.getImpl()->node, style);
}

}// namespace owl::scene::component
