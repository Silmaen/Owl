/**
 * @file ComponentTraits.h
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/UUID.h"

#include <array>
#include <cstddef>

namespace owl::scene::component {

/**
 * @brief
 *  How the engine treats a component type: declared by the component itself as a `static constexpr ComponentTraits
 *  traits` member, the defaults otherwise.
 */
struct ComponentTraits {
	/// Written to and read from the scene files (and so known to `scene::ComponentRegistry`).
	bool serializable = true;
	/// Added and removed by the user; a component every entity carries is not optional.
	bool optional = true;
	/// Copied by duplication, prefab instantiation and the Play copy of the scene.
	bool copiable = true;
};

/**
 * @brief
 *  The traits a component type declares, or the default ones.
 * @tparam Component The component type.
 * @return The traits of the component.
 */
template<typename Component>
constexpr auto traitsOf() -> ComponentTraits {
	if constexpr (requires { Component::traits; })
		return Component::traits;
	else
		return {};
}

/**
 * @brief
 *  The fields of a component that hold the UUID of another entity: a component returns them from a
 *  `static constexpr auto entityRefs() -> EntityRefs<Component, N>`, and the registry points them at the copies when
 *  a subtree is duplicated or a prefab instantiated.
 * @tparam Component The component type.
 * @tparam Count The number of fields.
 */
template<typename Component, size_t Count>
using EntityRefs = std::array<core::UUID Component::*, Count>;

/**
 * @brief
 *  Concept that a component declares the fields referencing other entities.
 */
template<typename Component>
concept hasEntityRefs = requires {
	{ Component::entityRefs() };
};

}// namespace owl::scene::component
