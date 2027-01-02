/**
 * @file componentsSerialization.h
 * @author Silmaen
 * @date 1/29/25
 * Copyright (c) 2025 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Serializer.h"
#include "core/SerializerImpl.h"
#include "core/YamlEmitter.h"
#include "scene/ComponentRegistry.h"
#include "scene/Entity.h"
#include "scene/RegistryAccess.h"
#include "scene/Scene.h"
#include "scene/component/components.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace owl::scene::component {

/**
 * @brief
 *  The registered components at least one entity of a scene has, in registry order: what a pass over many entities asks
 *  each of them for.
 * @param[in] iScene The scene.
 * @return The descriptors, valid until the registry changes.
 */
inline auto getPresentComponents(const Scene& iScene) -> std::vector<const ComponentDescriptor*> {
	const auto& registry = RegistryAccess::get(iScene);
	std::vector<const ComponentDescriptor*> present;
	for (const auto& desc: ComponentRegistry::getAll())
		if (!desc.hasAny || desc.hasAny(registry))
			present.push_back(&desc);
	return present;
}

/**
 * @brief
 *  Serialize every registered component of an entity, in registry order.
 * @param[in] iEntity The Entity to serialize.
 * @param[in] iOut The YAML context (inside the entity map).
 */
inline void serializeComponents(const Entity& iEntity, const core::Serializer& iOut) {
	for (const auto& desc: ComponentRegistry::getAll()) desc.serialize(iEntity, iOut);
}

/**
 * @brief
 *  Serialize an entity as a map: its id, then its components among some, in their order.
 * @param[in] iEntity The Entity to serialize.
 * @param[in] iComponents The components to ask for.
 * @param[in] iOut The YAML context.
 */
inline void serializeEntity(const Entity& iEntity, const std::span<const ComponentDescriptor* const> iComponents,
							const core::Serializer& iOut) {
	auto& emitter = iOut.getImpl()->emitter;
	emitter << core::yaml::BeginMap;
	emitter << core::yaml::Key << "Entity" << core::yaml::Value << iEntity.getUUID();
	for (const auto* desc: iComponents) desc->serialize(iEntity, iOut);
	emitter << core::yaml::EndMap;
}

/**
 * @brief
 *  Keep the keys of an entity node no registered component has (the components of a pack that is not mounted) in
 *  its `UnknownComponents`, written back unchanged; the entity loses the component when there are none.
 * @param[in,out] ioEntity The Entity.
 * @param[in] iEntityNode The YAML entity node.
 */
inline void keepUnknownComponents(Entity& ioEntity, const core::YamlNode& iEntityNode) {
	const auto isUnknown = [](const std::string_view iKey) -> bool {
		return iKey != "Entity" && !ComponentRegistry::hasKey(iKey);
	};
	// Almost every entity has none: the emitter is only built for one that does.
	bool any = false;
	for (const auto child: iEntityNode) {
		if (isUnknown(child.getKey())) {
			any = true;
			break;
		}
	}
	if (!any) {
		if (ioEntity.hasComponent<UnknownComponents>())
			ioEntity.removeComponent<UnknownComponents>();
		return;
	}
	core::YamlEmitter unknown;
	unknown << core::yaml::BeginMap;
	for (const auto child: iEntityNode)
		if (const auto key = child.getKey(); isUnknown(key))
			unknown << core::yaml::Key << key << core::yaml::Value << child;
	unknown << core::yaml::EndMap;
	const core::Serializer node;
	node.getImpl()->node = unknown.getRoot();
	ioEntity.addOrReplaceComponent<UnknownComponents>().deserialize(node);
}

/**
 * @brief
 *  Deserialize the components of an entity node: the mandatory ones (Transform, Visibility, Hierarchy) when present,
 *  then every optional registered component found, in registry order.
 * @param[in,out] ioEntity The Entity to fill.
 * @param[in] iEntityNode The YAML entity node (a map of component keys).
 * @param[in] iScratch Serializer whose `node` is pointed at each component value in turn (reused across calls).
 * @param[in] iMandatory Also read the mandatory components.
 */
inline void deserializeComponents(Entity& ioEntity, const core::YamlNode& iEntityNode, const core::Serializer& iScratch,
								  const bool iMandatory) {
	static constexpr size_t g_maxKeys = 64;
	std::array<core::YamlNode, g_maxKeys> values;
	std::array<std::string_view, g_maxKeys> keys;
	size_t count = 0;
	for (const auto child: iEntityNode) {
		if (count == g_maxKeys)
			break;
		keys[count] = child.getKey();
		values[count++] = child;
	}
	const auto lookup = [&](const std::string_view iKey) -> const core::YamlNode* {
		for (size_t i = 0; i < count; ++i)
			if (keys[i] == iKey)
				return &values[i];
		return nullptr;
	};
	auto& slot = iScratch.getImpl()->node;
	if (iMandatory) {
		if (const auto* value = lookup(Transform::key()); value != nullptr) {
			slot = *value;
			ioEntity.getComponent<Transform>().deserialize(iScratch);
		}
		if (const auto* value = lookup(Visibility::key()); value != nullptr) {
			slot = *value;
			ioEntity.getComponent<Visibility>().deserialize(iScratch);
		}
		if (const auto* value = lookup(Hierarchy::key()); value != nullptr) {
			slot = *value;
			ioEntity.getComponent<Hierarchy>().deserialize(iScratch);
		}
		// An entity holding components always belongs to a scene.
		ioEntity.getScene()->markVisibilityChanged();
	}
	for (const auto& desc: ComponentRegistry::getAll()) {
		if (!desc.optional)
			continue;
		if (const auto* value = lookup(desc.key); value != nullptr) {
			slot = *value;
			desc.deserialize(ioEntity, iScratch);
		}
	}
	slot = {};
	keepUnknownComponents(ioEntity, iEntityNode);
}

}// namespace owl::scene::component
