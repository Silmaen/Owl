/**
 * @file UnknownComponents.cpp
 * @author Silmaen
 * @date 22/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "core/YamlEmitter.h"
#include "core/YamlNode.h"
#include "scene/component/UnknownComponents.h"

#include <algorithm>
#include <exception>
#include <functional>
#include <string>
#include <string_view>

namespace owl::scene::component {

void UnknownComponents::serialize(const core::Serializer& iOut) const { serializeExcept(iOut, {}); }

void UnknownComponents::serializeExcept(const core::Serializer& iOut,
										const std::function<bool(std::string_view)>& iSkip) const {
	auto& out = iOut.getImpl()->emitter;
	for (const auto& entry: entries) {
		if (iSkip && iSkip(entry.key))
			continue;
		try {
			const core::YamlDocument document{entry.yaml};
			out << core::yaml::Key << entry.key << core::yaml::Value << document.getRoot()[entry.key];
		} catch (const std::exception& iError) {
			OWL_CORE_WARN("Scene: Unknown component '{}' not written back, its text does not parse ({}).", entry.key,
						  iError.what())
		}
	}
}

void UnknownComponents::deserialize(const core::Serializer& iNode) {
	entries.clear();
	const auto& node = iNode.getImpl()->node;
	if (!node.isMap())
		return;
	for (const auto child: node) {
		core::YamlEmitter out;
		out << core::yaml::BeginMap << core::yaml::Key << child.getKey() << core::yaml::Value << child
			<< core::yaml::EndMap;
		entries.push_back({.key = std::string{child.getKey()}, .yaml = out.str()});
	}
}

auto UnknownComponents::find(const std::string_view iKey) const -> const Entry* {
	const auto found = std::ranges::find(entries, iKey, &Entry::key);
	return found == entries.end() ? nullptr : &*found;
}

}// namespace owl::scene::component
