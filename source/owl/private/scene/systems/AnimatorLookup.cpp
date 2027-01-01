/**
 * @file AnimatorLookup.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "EngineSystems.h"
#include "scene/Entity.h"
#include "scene/Scene.h"
#include "scene/component/components.h"

namespace owl::scene::systems {

auto findAnimator(const Scene& iScene, const Entity& iEntity) -> component::Animator* {
	if (iEntity.hasComponent<component::Animator>())
		return &iEntity.getComponent<component::Animator>();
	for (const auto child: iEntity.getComponent<component::Hierarchy>().childrenIds) {
		if (const auto entity = iScene.findEntityByUUID(child); entity && entity.hasComponent<component::Animator>())
			return &entity.getComponent<component::Animator>();
	}
	return nullptr;
}

}// namespace owl::scene::systems
