/**
 * @file UiWindow.cpp
 * @author Silmaen
 * @date 15/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "UiStyleYaml.h"
#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"
#include "scene/component/UiWindow.h"

#include "Vec2Yaml.h"

namespace owl::scene::component {

void UiWindow::serialize(const core::Serializer& iOut) const {
	auto& emitter = iOut.getImpl()->emitter;
	emitter << core::yaml::Key << key();
	emitter << core::yaml::BeginMap;
	emitter << core::yaml::Key << "title" << core::yaml::Value << title;
	emitter << core::yaml::Key << "titleBarHeight" << core::yaml::Value << titleBarHeight;
	emitter << core::yaml::Key << "titleFontSize" << core::yaml::Value << titleFontSize;
	emitter << core::yaml::Key << "bodyColor" << core::yaml::Value << bodyColor;
	emitter << core::yaml::Key << "titleColor" << core::yaml::Value << titleColor;
	emitter << core::yaml::Key << "titleTextColor" << core::yaml::Value << titleTextColor;
	emitter << core::yaml::Key << "closeColor" << core::yaml::Value << closeColor;
	emitter << core::yaml::Key << "closeHoverColor" << core::yaml::Value << closeHoverColor;
	emitter << core::yaml::Key << "foldColor" << core::yaml::Value << foldColor;
	emitter << core::yaml::Key << "foldHoverColor" << core::yaml::Value << foldHoverColor;
	for (const auto& [name, icon]: {std::pair{"closeIcon", &closeIcon}, std::pair{"foldIcon", &foldIcon},
									std::pair{"unfoldIcon", &unfoldIcon}})
		if (*icon)
			emitter << core::yaml::Key << name << core::yaml::Value << (*icon)->getSerializeString();
	emitter << core::yaml::Key << "draggable" << core::yaml::Value << draggable;
	emitter << core::yaml::Key << "closable" << core::yaml::Value << closable;
	emitter << core::yaml::Key << "resizable" << core::yaml::Value << resizable;
	emitVec2(emitter, "minSize", minSize);
	emitter << core::yaml::Key << "collapsible" << core::yaml::Value << collapsible;
	emitter << core::yaml::Key << "collapsed" << core::yaml::Value << collapsed;
	emitter << core::yaml::Key << "modal" << core::yaml::Value << modal;
	emitter << core::yaml::Key << "onCloseCallback" << core::yaml::Value << onCloseCallback;
	emitter << core::yaml::Key << "onMoveCallback" << core::yaml::Value << onMoveCallback;
	emitter << core::yaml::Key << "onResizeCallback" << core::yaml::Value << onResizeCallback;
	emitter << core::yaml::Key << "onCollapseCallback" << core::yaml::Value << onCollapseCallback;
	utils::emitBox(iOut.getImpl()->emitter, box);
	utils::emitStyleRef(iOut.getImpl()->emitter, style);
	emitter << core::yaml::EndMap;
}

void UiWindow::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["title"])
		title = node["title"].as<std::string>();
	if (node["titleBarHeight"])
		titleBarHeight = node["titleBarHeight"].as<float>();
	if (node["titleFontSize"])
		titleFontSize = node["titleFontSize"].as<float>();
	if (node["bodyColor"])
		bodyColor = node["bodyColor"].as<math::vec4>();
	if (node["titleColor"])
		titleColor = node["titleColor"].as<math::vec4>();
	if (node["titleTextColor"])
		titleTextColor = node["titleTextColor"].as<math::vec4>();
	for (const auto& [name, color]: {std::pair{"closeColor", &closeColor}, std::pair{"closeHoverColor", &closeHoverColor},
									 std::pair{"foldColor", &foldColor}, std::pair{"foldHoverColor", &foldHoverColor}})
		if (node[name])
			*color = node[name].as<math::vec4>();
	for (const auto& [name, icon]: {std::pair{"closeIcon", &closeIcon}, std::pair{"foldIcon", &foldIcon},
									std::pair{"unfoldIcon", &unfoldIcon}})
		if (node[name])
			*icon = renderer::gpu::Texture2D::createFromSerializedForDeserialize(iNode, node[name].as<std::string>());
	if (node["draggable"])
		draggable = node["draggable"].as<bool>();
	if (node["closable"])
		closable = node["closable"].as<bool>();
	if (node["resizable"])
		resizable = node["resizable"].as<bool>();
	readVec2(node, "minSize", minSize);
	if (node["collapsible"])
		collapsible = node["collapsible"].as<bool>();
	if (node["collapsed"])
		collapsed = node["collapsed"].as<bool>();
	if (node["modal"])
		modal = node["modal"].as<bool>();
	if (node["onCloseCallback"])
		onCloseCallback = node["onCloseCallback"].as<std::string>();
	if (node["onMoveCallback"])
		onMoveCallback = node["onMoveCallback"].as<std::string>();
	if (node["onResizeCallback"])
		onResizeCallback = node["onResizeCallback"].as<std::string>();
	if (node["onCollapseCallback"])
		onCollapseCallback = node["onCollapseCallback"].as<std::string>();
	utils::readBox(iNode.getImpl()->node, box);
	utils::readStyleRef(iNode.getImpl()->node, style);
}

}// namespace owl::scene::component
