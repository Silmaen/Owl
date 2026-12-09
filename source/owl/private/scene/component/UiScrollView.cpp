/**
 * @file UiScrollView.cpp
 * @author Silmaen
 * @date 16/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"
#include "scene/component/UiScrollView.h"

#include "Vec2Yaml.h"

namespace owl::scene::component {

void UiScrollView::serialize(const core::Serializer& iOut) const {
	auto& emitter = iOut.getImpl()->emitter;
	emitter << core::yaml::Key << key();
	emitter << core::yaml::BeginMap;
	emitter << core::yaml::Key << "vertical" << core::yaml::Value << vertical;
	emitter << core::yaml::Key << "horizontal" << core::yaml::Value << horizontal;
	emitVec2(emitter, "contentSize", contentSize);
	emitVec2(emitter, "scrollOffset", scrollOffset);
	emitter << core::yaml::Key << "wheelStep" << core::yaml::Value << wheelStep;
	emitter << core::yaml::Key << "showScrollBar" << core::yaml::Value << showScrollBar;
	emitter << core::yaml::Key << "scrollBarWidth" << core::yaml::Value << scrollBarWidth;
	emitter << core::yaml::Key << "trackColor" << core::yaml::Value << trackColor;
	emitter << core::yaml::Key << "thumbColor" << core::yaml::Value << thumbColor;
	emitter << core::yaml::EndMap;
}

void UiScrollView::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["vertical"])
		vertical = node["vertical"].as<bool>();
	if (node["horizontal"])
		horizontal = node["horizontal"].as<bool>();
	readVec2(node, "contentSize", contentSize);
	readVec2(node, "scrollOffset", scrollOffset);
	if (node["wheelStep"])
		wheelStep = node["wheelStep"].as<float>();
	if (node["showScrollBar"])
		showScrollBar = node["showScrollBar"].as<bool>();
	if (node["scrollBarWidth"])
		scrollBarWidth = node["scrollBarWidth"].as<float>();
	if (node["trackColor"])
		trackColor = node["trackColor"].as<math::vec4>();
	if (node["thumbColor"])
		thumbColor = node["thumbColor"].as<math::vec4>();
}

}// namespace owl::scene::component
