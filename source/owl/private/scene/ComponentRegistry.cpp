/**
 * @file ComponentRegistry.cpp
 * @author Silmaen
 * @date 08/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "scene/ComponentRegistry.h"

#include "scene/Scene.h"
#include "scene/component/components.h"

#include <algorithm>
#include <functional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace owl::scene {

namespace {

template<typename... Components>
void describeEngineComponents(std::vector<ComponentDescriptor>& oList, const std::tuple<Components...>& /*iList*/) {
	const auto describeOne = [&oList]<typename Component>() -> void {
		constexpr auto traits = component::traitsOf<Component>();
		if constexpr (traits.serializable) {
			auto desc = ComponentRegistry::describe<Component>(traits.optional, traits.copiable);
			desc.builtin = true;
			desc.hasAny = [](const entt::registry& iRegistry) -> bool {
				const auto* components = iRegistry.template storage<Component>();
				return components != nullptr && !components->empty();
			};
			oList.push_back(std::move(desc));
		}
	};
	(describeOne.template operator()<Components>(), ...);
}

auto storage() -> std::vector<ComponentDescriptor>& {
	static std::vector<ComponentDescriptor> descriptors = []() -> std::vector<ComponentDescriptor> {
		std::vector<ComponentDescriptor> list;
		describeEngineComponents(list, component::EngineComponents{});
		// A kept component the entity now has for real (its pack mounted since) is written by that component only.
		if (auto found = std::ranges::find(list, component::UnknownComponents::key(), &ComponentDescriptor::key);
			found != list.end())
			found->serialize = [](const Entity& iEntity, const core::Serializer& iOut) -> void {
				if (!iEntity.hasComponent<component::UnknownComponents>())
					return;
				iEntity.getComponent<component::UnknownComponents>().serializeExcept(
						iOut, [&iEntity](const std::string_view iKey) -> bool {
							const auto* desc = ComponentRegistry::find(std::string{iKey});
							return desc != nullptr && desc->key == iKey && desc->has(iEntity);
						});
			};
		return list;
	}();
	return descriptors;
}

// The keys of the registered components, sorted; rebuilt when the registry changes.
auto keyIndex() -> std::vector<std::string>& {
	static std::vector<std::string> keys = []() -> std::vector<std::string> {
		std::vector<std::string> list;
		for (const auto& desc: storage()) list.push_back(desc.key);
		std::ranges::sort(list);
		return list;
	}();
	return keys;
}

void rebuildKeyIndex() {
	auto& keys = keyIndex();
	keys.clear();
	for (const auto& desc: storage()) keys.push_back(desc.key);
	std::ranges::sort(keys);
}

auto isComplete(const ComponentDescriptor& iDesc) -> bool {
	return !iDesc.key.empty() && !iDesc.name.empty() && iDesc.has && iDesc.add && iDesc.remove && iDesc.serialize &&
		   iDesc.deserialize && iDesc.copy && iDesc.copyAll;
}

}// namespace

void bindEngineContext(const core::Serializer& iNode, const Entity& iEntity) {
	const auto* scene = iEntity.getScene();
	iNode.setEngineContext(scene != nullptr ? scene->getEngineContext() : nullptr);
}

auto ComponentRegistry::registerDescriptor(ComponentDescriptor iDescriptor) -> bool {
	if (!isComplete(iDescriptor)) {
		OWL_CORE_WARN("ComponentRegistry: Component '{}' not registered, its descriptor is incomplete.",
					  iDescriptor.key)
		return false;
	}
	if (find(iDescriptor.key) != nullptr || find(iDescriptor.name) != nullptr) {
		OWL_CORE_WARN("ComponentRegistry: Component '{}' ({}) not registered, its key or name is already used.",
					  iDescriptor.key, iDescriptor.name)
		return false;
	}
	iDescriptor.builtin = false;
	storage().push_back(std::move(iDescriptor));
	rebuildKeyIndex();
	return true;
}

auto ComponentRegistry::unregisterComponent(const std::string& iKey) -> bool {
	auto& list = storage();
	const auto it = std::ranges::find(list, iKey, &ComponentDescriptor::key);
	if (it == list.end() || it->builtin) {
		OWL_CORE_WARN("ComponentRegistry: Component '{}' not unregistered (unknown, or an engine component).", iKey)
		return false;
	}
	list.erase(it);
	rebuildKeyIndex();
	return true;
}

auto ComponentRegistry::getAll() -> const std::vector<ComponentDescriptor>& { return storage(); }

auto ComponentRegistry::hasKey(const std::string_view iKey) -> bool {
	return std::ranges::binary_search(keyIndex(), iKey, std::less<>{});
}

auto ComponentRegistry::find(const std::string& iKeyOrName) -> const ComponentDescriptor* {
	const auto& list = storage();
	const auto it = std::ranges::find_if(list, [&iKeyOrName](const ComponentDescriptor& iDesc) -> bool {
		return iDesc.key == iKeyOrName || iDesc.name == iKeyOrName;
	});
	return it != list.end() ? &*it : nullptr;
}

}// namespace owl::scene
