/**
 * @file Subspace.h
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "core/Serializer.h"

#include <cstdint>

namespace owl::scene::component {

/**
 * @brief
 *  Puts the entity in a subspace: a part of the world with its own simulation clock, whose time can run at another
 *  rate than the others (`Scene::setSubspaceRate`), in a network session too.
 *
 * An entity without `Subspace` is in subspace 0, the base one, which runs at the scene's own rate. Each subspace ticks
 * on a clock of its own: the systems that split per subspace (the scripts, the orbits and the physics, whose bodies
 * live in a physics region of the subspace) only visit its entities, the others run with the base subspace. The
 * children of an entity do not follow it: give each one its own component.
 * @ingroup experimental
 */
struct OWL_API Subspace {
	/// Highest authored subspace.
	static constexpr uint32_t maxId = 1023;
	/// Value of `id` of an entity moving between two subspaces: no clock simulates it.
	static constexpr uint32_t transit = maxId + 1;
	/// Value of `player` for none.
	static constexpr uint32_t noPlayer = 0xFFFFFFFFU;

	/// Subspace of the entity, 0 for the base one.
	uint32_t id = 0;
	/// Player the entity follows when that player moves to another subspace, none for an entity staying where it is.
	uint32_t player = noPlayer;

	/**
	 * @brief
	 *  Get the display name for this component.
	 * @return The display name.
	 */
	static auto name() -> const char* { return "Subspace"; }

	/**
	 * @brief
	 *  Get the YAML key for this component.
	 * @return The YAML key.
	 */
	static auto key() -> const char* { return "Subspace"; }

	/**
	 * @brief
	 *  Write this component to a YAML context.
	 * @param[in] iOut The YAML context.
	 */
	void serialize(const core::Serializer& iOut) const;

	/**
	 * @brief
	 *  Read this component from a YAML node.
	 * @param[in] iNode The YAML node to read.
	 */
	void deserialize(const core::Serializer& iNode);
};

}// namespace owl::scene::component
