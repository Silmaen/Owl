/**
 * @file BehaviourTreeAgent.cpp
 * @author Silmaen
 * @date 10/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "scene/ai/BehaviourTreeInstance.h"
#include "scene/component/BehaviourTreeAgent.h"

#include <magic_enum/magic_enum.hpp>

#include <string>

namespace owl::scene::component {

void BehaviourTreeAgent::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// BehaviourTreeAgent
	out << core::yaml::Key << "enabled" << core::yaml::Value << enabled;
	out << core::yaml::Key << "tree" << core::yaml::Value << tree;
	if (!overrides.empty()) {
		out << core::yaml::Key << "overrides" << core::yaml::Value << core::yaml::BeginSeq;
		for (const auto& entry: overrides) {
			out << core::yaml::Flow << core::yaml::BeginMap;
			out << core::yaml::Key << "name" << core::yaml::Value << entry.name;
			out << core::yaml::Key << "type" << core::yaml::Value
				<< std::string{magic_enum::enum_name(ai::getBlackboardType(entry.value))};
			out << core::yaml::Key << "value" << core::yaml::Value << ai::toText(entry.value);
			out << core::yaml::EndMap;
		}
		out << core::yaml::EndSeq;
	}
	out << core::yaml::EndMap;// BehaviourTreeAgent
}

void BehaviourTreeAgent::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	enabled = node["enabled"].as<bool>(enabled);
	tree = node["tree"].as<std::string>(tree);
	overrides.clear();
	for (const auto entry: node["overrides"]) {
		const auto type = magic_enum::enum_cast<ai::BlackboardType>(entry["type"].as<std::string>("Number"));
		if (!type.has_value())
			continue;
		if (auto value = ai::parseValue(*type, entry["value"].as<std::string>("")); value.has_value())
			overrides.push_back(
					{.name = entry["name"].as<std::string>(""), .value = std::move(*value), .description = {}});
	}
	m_instance.reset();
	m_owner = core::UUID{0};
}

}// namespace owl::scene::component
