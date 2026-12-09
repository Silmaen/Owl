/**
 * @file UiFocus.cpp
 * @author Silmaen
 * @date 16/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"
#include "scene/component/UiFocus.h"

#include <cstdint>

namespace owl::scene::component {

void UiFocus::serialize(const core::Serializer& iOut) const {
	auto& emitter = iOut.getImpl()->emitter;
	emitter << core::yaml::Key << key();
	emitter << core::yaml::BeginMap;
	emitter << core::yaml::Key << "focusable" << core::yaml::Value << focusable;
	emitter << core::yaml::Key << "initial" << core::yaml::Value << initial;
	emitter << core::yaml::Key << "up" << core::yaml::Value << static_cast<uint64_t>(up);
	emitter << core::yaml::Key << "down" << core::yaml::Value << static_cast<uint64_t>(down);
	emitter << core::yaml::Key << "left" << core::yaml::Value << static_cast<uint64_t>(left);
	emitter << core::yaml::Key << "right" << core::yaml::Value << static_cast<uint64_t>(right);
	emitter << core::yaml::Key << "onFocusCallback" << core::yaml::Value << onFocusCallback;
	emitter << core::yaml::Key << "highlightColor" << core::yaml::Value << highlightColor;
	emitter << core::yaml::Key << "highlightThickness" << core::yaml::Value << highlightThickness;
	emitter << core::yaml::EndMap;
}

void UiFocus::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["focusable"])
		focusable = node["focusable"].as<bool>();
	if (node["initial"])
		initial = node["initial"].as<bool>();
	if (node["up"])
		up = core::UUID{node["up"].as<uint64_t>()};
	if (node["down"])
		down = core::UUID{node["down"].as<uint64_t>()};
	if (node["left"])
		left = core::UUID{node["left"].as<uint64_t>()};
	if (node["right"])
		right = core::UUID{node["right"].as<uint64_t>()};
	if (node["onFocusCallback"])
		onFocusCallback = node["onFocusCallback"].as<std::string>();
	if (node["highlightColor"])
		highlightColor = node["highlightColor"].as<math::vec4>();
	if (node["highlightThickness"])
		highlightThickness = node["highlightThickness"].as<float>();
}

}// namespace owl::scene::component
