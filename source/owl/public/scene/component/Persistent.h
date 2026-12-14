/**
 * @file Persistent.h
 * @author Silmaen
 * @date 13/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include "core/Core.h"
#include "core/Serializer.h"

namespace owl::scene::component {

/**
 * @brief
 *  An entity, with its children, that the game keeps when it goes to another level: a carried player, a companion,
 *  an inventory.
 *
 * `LevelTransition::loadLevel` copies the subtree into the next level with its UUIDs, its components and its world
 * placement; an entity of the same UUID in that level is replaced by it, so a level that authors the entity does not
 * get it twice. Saves keep it like any entity of the level. The runtime state (velocities, script locals) starts
 * again in the next level.
 */
struct OWL_API Persistent {
	/// Whether the entity is carried to the next level.
	bool enabled = true;

	/**
	 * @brief
	 *  Get the display name for this component.
	 * @return The display name.
	 */
	static auto name() -> const char* { return "Persistent"; }

	/**
	 * @brief
	 *  Get the YAML key for this component.
	 * @return The YAML key.
	 */
	static auto key() -> const char* { return "Persistent"; }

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
