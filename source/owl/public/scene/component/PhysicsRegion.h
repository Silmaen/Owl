/**
 * @file PhysicsRegion.h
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
 *  Puts the body of the entity in a named physics region: one Jolt world and one origin per group of entities far
 *  apart (`PhysicsSettings::regionRadius`).
 *
 * Every entity with the same `region` above 0 shares a world whose origin is the first of them; 0 leaves the choice to
 * the distance: the body goes to the region of the entities near it, or opens a new one when it is farther than the
 * region radius from all of them. Changing `region` moves the body to the other world at the next step. The bodies of
 * a region keep the precision of a float next to their own origin however far the region is from the scene origin.
 * @ingroup experimental
 */
struct OWL_API PhysicsRegion {
	/// Authored region of the body, 1 to 1023; 0 for the automatic choice by distance.
	uint32_t region = 0;

	/// Highest authored region.
	static constexpr uint32_t maxAuthoredRegion = 1023;

	/**
	 * @brief
	 *  Get the display name for this component.
	 * @return The display name.
	 */
	static auto name() -> const char* { return "Physics Region"; }

	/**
	 * @brief
	 *  Get the YAML key for this component.
	 * @return The YAML key.
	 */
	static auto key() -> const char* { return "PhysicsRegion"; }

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
