/**
 * @file Fluid.h
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "core/Serializer.h"
#include "math/vectors.h"

#include <cstdint>

namespace owl::scene::component {

/**
 * @brief
 *  A volume of liquid: a pond, a sea, the ocean of a planet. `PhysicCommand::getFluidAt` reads its density and its
 *  surface, and a body with a `SceneBody::buoyancy` floats in it.
 *
 * A `Box` fills the box of `size` (in the frame of the entity, so its scale and rotation apply) and its surface is
 * the top face. A `Sphere` fills the ball of `radius` around the entity (0: the `radius` of its `GravitySource`, the
 * sea level of a planet) and its surface is the sphere. A body inside is pushed up, against the gravity at its
 * position, by the weight of the fluid it displaces, and slowed by the fluid with its drag area.
 * @ingroup experimental
 */
struct OWL_API Fluid {
	/// The shape of the volume.
	enum struct Shape : uint8_t {
		Box,///< The box of `size`, its surface the top face.
		Sphere///< The ball of `radius`, its surface the sphere: the ocean of a planet.
	};

	/// Whether the fluid is there.
	bool enabled = true;
	/// The shape of the volume.
	Shape shape = Shape::Box;
	/// Density, in kilograms per cubic metre (1000 for fresh water).
	float density = 1000.f;
	/// Box: the size along X, Y and Z of the entity's frame, before its scale.
	math::vec3f size{10.f, 5.f, 10.f};
	/// Sphere: the radius in metres; 0 takes the radius of the `GravitySource` of the entity.
	float radius = 0.f;

	/**
	 * @brief
	 *  Get the display name for this component.
	 * @return The display name.
	 */
	static auto name() -> const char* { return "Fluid"; }

	/**
	 * @brief
	 *  Get the YAML key for this component.
	 * @return The YAML key.
	 */
	static auto key() -> const char* { return "Fluid"; }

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
