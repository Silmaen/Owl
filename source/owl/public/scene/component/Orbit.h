/**
 * @file Orbit.h
 * @author Silmaen
 * @date 13/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "ComponentTraits.h"
#include "core/Core.h"
#include "core/Serializer.h"
#include "core/UUID.h"
#include "math/Orbit.h"

namespace owl::scene::component {

/**
 * @brief
 *  Moves an entity along a Keplerian orbit around another one: a moon around its planet, a planet around its star.
 *
 * The `owl.orbits` system runs on the fixed tick before the physics: it advances the mean anomaly by the tick (warped
 * durations included), then places the entity at the world position of `parent` plus the position on the orbit, in
 * double (`WorldPosition`, added when missing). The gravitational parameter is the one of the `GravitySource` of the
 * parent; without one the entity stays where the orbit put it. A parent with an `Orbit` of its own is moved first,
 * so a moon follows its planet around the star. The orbit is drawn in the Owl Nest viewport when the entity is
 * selected. The entity is a root of the hierarchy and carries no dynamic physics body.
 * @ingroup experimental
 */
struct OWL_API Orbit {
	/// Whether the entity orbits; off leaves it where it is.
	bool enabled = true;
	/// Entity orbited, with a `GravitySource` (0: none).
	core::UUID parent{0};
	/// Semi-major axis, in world units: positive on an ellipse, negative on a hyperbola.
	double semiMajorAxis = 1000.0;
	/// Eccentricity: 0 for a circle, below 1 for an ellipse, above 1 for a hyperbola.
	double eccentricity = 0.0;
	/// Inclination over the XZ plane, in degrees; above 90 the orbit is retrograde.
	double inclination = 0.0;
	/// Longitude of the ascending node, from +X, in degrees.
	double ascendingNode = 0.0;
	/// Argument of periapsis, from the ascending node, in degrees.
	double periapsisArgument = 0.0;
	/// Mean anomaly, in degrees: where the entity is on its orbit; advanced by the `owl.orbits` system in Play.
	double meanAnomaly = 0.0;

	/// Runtime: world position of the entity after the last tick, exact (it is drawn blended between two ticks).
	math::vec3d m_position{0.0, 0.0, 0.0};
	/// Runtime: world velocity of the entity at the last tick, its parent's included.
	math::vec3d m_velocity{0.0, 0.0, 0.0};
	/// Runtime: world position of the entity before the last tick.
	math::vec3d m_previousPosition{0.0, 0.0, 0.0};
	/// Runtime: world velocity of the entity before the last tick.
	math::vec3d m_previousVelocity{0.0, 0.0, 0.0};
	/// Runtime: the entity was placed on its orbit once.
	bool m_placed = false;

	/**
	 * @brief
	 *  The orbital elements, angles in radians.
	 * @return The elements.
	 */
	[[nodiscard]] auto getElements() const -> math::OrbitElements;

	/**
	 * @brief
	 *  Set the orbital elements, angles in radians.
	 * @param[in] iElements The elements.
	 */
	void setElements(const math::OrbitElements& iElements);

	/**
	 * @brief
	 *  Get the display name for this component.
	 * @return The display name.
	 */
	static auto name() -> const char* { return "Orbit"; }

	/**
	 * @brief
	 *  Get the YAML key for this component.
	 * @return The YAML key.
	 */
	static auto key() -> const char* { return "Orbit"; }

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

	/**
	 * @brief
	 *  The fields referencing other entities, pointed at the copies when a subtree is duplicated.
	 * @return The pointers to those fields.
	 */
	static constexpr auto entityRefs() -> EntityRefs<Orbit, 1> { return {&Orbit::parent}; }
};

}// namespace owl::scene::component
