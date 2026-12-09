/**
 * @file PrefabLink.cpp
 * @author Silmaen
 * @date 13/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "data/assets/AssetReference.h"
#include "scene/component/PrefabLink.h"

#include <cstdint>
#include <format>

namespace owl::scene::component {

auto PrefabLink::overrideKey(const uint64_t iCanonicalUuid, const std::string& iComponentKey) -> std::string {
	return std::format("{}:{}", iCanonicalUuid, iComponentKey);
}

auto PrefabLink::findCanonicalUuid(const uint64_t iInstanceUuid) const -> std::optional<uint64_t> {
	const auto it = std::ranges::find(uuidMapping, iInstanceUuid, &UuidMapEntry::instanceUuid);
	if (it == uuidMapping.end())
		return std::nullopt;
	return it->canonicalUuid;
}

auto PrefabLink::isOverridden(const uint64_t iCanonicalUuid, const std::string& iComponentKey) const -> bool {
	return std::ranges::find(overriddenComponents, overrideKey(iCanonicalUuid, iComponentKey)) !=
		   overriddenComponents.end();
}

auto PrefabLink::setOverridden(const uint64_t iCanonicalUuid, const std::string& iComponentKey) -> bool {
	if (isOverridden(iCanonicalUuid, iComponentKey))
		return false;
	overriddenComponents.push_back(overrideKey(iCanonicalUuid, iComponentKey));
	return true;
}

auto PrefabLink::clearOverride(const uint64_t iCanonicalUuid, const std::string& iComponentKey) -> bool {
	return std::erase(overriddenComponents, overrideKey(iCanonicalUuid, iComponentKey)) > 0;
}

void PrefabLink::serialize(const core::Serializer& iOut) const {
	iOut.getImpl()->emitter << core::yaml::Key << key();
	iOut.getImpl()->emitter << core::yaml::BeginMap;// PrefabLink
	iOut.getImpl()->emitter << core::yaml::Key << "prefabAssetPath" << core::yaml::Value
							<< data::assets::toAssetReference(prefabAssetPath);
	iOut.getImpl()->emitter << core::yaml::Key << "syncedVersion" << core::yaml::Value << syncedVersion;
	if (!uuidMapping.empty()) {
		iOut.getImpl()->emitter << core::yaml::Key << "uuidMapping" << core::yaml::Value << core::yaml::BeginSeq;
		for (const auto& [instanceUuid, canonicalUuid]: uuidMapping) {
			iOut.getImpl()->emitter << core::yaml::BeginMap;
			iOut.getImpl()->emitter << core::yaml::Key << "inst" << core::yaml::Value << instanceUuid;
			iOut.getImpl()->emitter << core::yaml::Key << "canon" << core::yaml::Value << canonicalUuid;
			iOut.getImpl()->emitter << core::yaml::EndMap;
		}
		iOut.getImpl()->emitter << core::yaml::EndSeq;
	}
	if (!overriddenComponents.empty()) {
		iOut.getImpl()->emitter << core::yaml::Key << "overrides" << core::yaml::Value << core::yaml::BeginSeq;
		for (const auto& overrideKey: overriddenComponents) iOut.getImpl()->emitter << overrideKey;
		iOut.getImpl()->emitter << core::yaml::EndSeq;
	}
	iOut.getImpl()->emitter << core::yaml::EndMap;// PrefabLink
}

void PrefabLink::deserialize(const core::Serializer& iNode) {
	if (iNode.getImpl()->node["prefabAssetPath"])
		prefabAssetPath = data::assets::toAssetPath(iNode.getImpl()->node["prefabAssetPath"].as<std::string>());
	if (iNode.getImpl()->node["syncedVersion"])
		syncedVersion = iNode.getImpl()->node["syncedVersion"].as<uint32_t>();
	if (auto mappingNode = iNode.getImpl()->node["uuidMapping"]; mappingNode) {
		uuidMapping.clear();
		for (const auto entry: mappingNode) {
			uuidMapping.push_back({
					.instanceUuid = entry["inst"].as<uint64_t>(),
					.canonicalUuid = entry["canon"].as<uint64_t>(),
			});
		}
	}
	if (auto overridesNode = iNode.getImpl()->node["overrides"]; overridesNode) {
		overriddenComponents.clear();
		for (const auto entry: overridesNode) overriddenComponents.push_back(entry.as<std::string>());
	}
}

}// namespace owl::scene::component
