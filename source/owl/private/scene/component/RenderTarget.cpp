/**
 * @file RenderTarget.cpp
 * @author Silmaen
 * @date 22/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"
#include "scene/component/RenderTarget.h"

#include <magic_enum/magic_enum.hpp>

#include <algorithm>
#include <cstdint>
#include <string>

namespace owl::scene::component {

void RenderTarget::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// RenderTarget
	out << core::yaml::Key << "enabled" << core::yaml::Value << enabled;
	if (update != Update::EveryFrame)
		out << core::yaml::Key << "update" << core::yaml::Value << std::string{magic_enum::enum_name(update)};
	out << core::yaml::Key << "targetName" << core::yaml::Value << targetName;
	out << core::yaml::Key << "size" << core::yaml::Value << core::yaml::Flow << core::yaml::BeginSeq << size.x()
		<< size.y() << core::yaml::EndSeq;
	out << core::yaml::Key << "clearColor" << core::yaml::Value << clearColor;
	if (!hiddenLayers.empty()) {
		out << core::yaml::Key << "hiddenLayers" << core::yaml::Value << core::yaml::Flow << core::yaml::BeginSeq;
		for (const auto& layer: hiddenLayers) out << layer;
		out << core::yaml::EndSeq;
	}
	if (!isolatedLayers.empty()) {
		out << core::yaml::Key << "isolatedLayers" << core::yaml::Value << core::yaml::Flow << core::yaml::BeginSeq;
		for (const auto& layer: isolatedLayers) out << layer;
		out << core::yaml::EndSeq;
	}
	out << core::yaml::EndMap;// RenderTarget
}

void RenderTarget::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["enabled"])
		enabled = node["enabled"].as<bool>();
	update = Update::EveryFrame;
	if (node["update"])
		update = magic_enum::enum_cast<Update>(node["update"].as<std::string>()).value_or(Update::EveryFrame);
	if (node["targetName"])
		targetName = node["targetName"].as<std::string>();
	if (const auto read = node["size"]; read.isSequence() && read.size() == 2)
		size = {std::clamp(read[0].as<uint32_t>(), 1u, 4096u), std::clamp(read[1].as<uint32_t>(), 1u, 4096u)};
	if (node["clearColor"])
		clearColor = node["clearColor"].as<math::vec4>();
	hiddenLayers.clear();
	if (const auto read = node["hiddenLayers"]; read.isSequence())
		for (const auto layer: read) hiddenLayers.push_back(layer.as<std::string>());
	isolatedLayers.clear();
	if (const auto read = node["isolatedLayers"]; read.isSequence())
		for (const auto layer: read) isolatedLayers.push_back(layer.as<std::string>());
	m_framebuffer.reset();
}

}// namespace owl::scene::component
