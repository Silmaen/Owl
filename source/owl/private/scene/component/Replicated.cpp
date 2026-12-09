/**
 * @file Replicated.cpp
 * @author Silmaen
 * @date 15/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "scene/component/Replicated.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace owl::scene::component {

void Replicated::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// Replicated
	out << core::yaml::Key << "authority" << core::yaml::Value << std::string(magic_enum::enum_name(authority));
	out << core::yaml::Key << "owner" << core::yaml::Value << owner;
	out << core::yaml::Key << "transform" << core::yaml::Value << transform;
	if (!components.empty())
		out << core::yaml::Key << "components" << core::yaml::Value << core::yaml::Flow << components;
	out << core::yaml::Key << "interpolate" << core::yaml::Value << interpolate;
	out << core::yaml::Key << "predict" << core::yaml::Value << predict;
	out << core::yaml::Key << "relevance" << core::yaml::Value << relevance;
	out << core::yaml::Key << "priority" << core::yaml::Value << priority;
	out << core::yaml::Key << "hitRadius" << core::yaml::Value << hitRadius;
	out << core::yaml::EndMap;// Replicated
}

void Replicated::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["authority"]) {
		if (const auto parsed = magic_enum::enum_cast<Authority>(node["authority"].as<std::string>());
			parsed.has_value())
			authority = parsed.value();
	}
	if (node["owner"])
		owner = node["owner"].as<uint32_t>();
	if (node["transform"])
		transform = node["transform"].as<bool>();
	components.clear();
	if (const auto list = node["components"]; list.isSequence()) {
		for (const auto item: list) components.push_back(item.as<std::string>());
	}
	if (node["interpolate"])
		interpolate = node["interpolate"].as<bool>();
	if (node["predict"])
		predict = node["predict"].as<bool>();
	if (node["relevance"])
		relevance = std::max(0.f, node["relevance"].as<float>());
	if (node["priority"])
		priority = std::max(0.f, node["priority"].as<float>());
	if (node["hitRadius"])
		hitRadius = std::max(0.f, node["hitRadius"].as<float>());
}

}// namespace owl::scene::component
