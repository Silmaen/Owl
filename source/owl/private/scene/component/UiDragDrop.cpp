/**
 * @file UiDragDrop.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "scene/component/UiDragDrop.h"

#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"

#include <string>

namespace owl::scene::component {

void UiDragDrop::serialize(const core::Serializer& iOut) const {
	auto& emitter = iOut.getImpl()->emitter;
	emitter << core::yaml::Key << key();
	emitter << core::yaml::BeginMap;
	emitter << core::yaml::Key << "dragSource" << core::yaml::Value << dragSource;
	emitter << core::yaml::Key << "dropTarget" << core::yaml::Value << dropTarget;
	emitter << core::yaml::Key << "payload" << core::yaml::Value << payload;
	emitter << core::yaml::Key << "accepts" << core::yaml::Value << accepts;
	emitter << core::yaml::Key << "onDropCallback" << core::yaml::Value << onDropCallback;
	emitter << core::yaml::Key << "ghostColor" << core::yaml::Value << ghostColor;
	emitter << core::yaml::EndMap;
}

void UiDragDrop::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["dragSource"])
		dragSource = node["dragSource"].as<bool>();
	if (node["dropTarget"])
		dropTarget = node["dropTarget"].as<bool>();
	if (node["payload"])
		payload = node["payload"].as<std::string>();
	if (node["accepts"])
		accepts = node["accepts"].as<std::string>();
	if (node["onDropCallback"])
		onDropCallback = node["onDropCallback"].as<std::string>();
	if (node["ghostColor"])
		ghostColor = node["ghostColor"].as<math::vec4>();
}

}// namespace owl::scene::component
