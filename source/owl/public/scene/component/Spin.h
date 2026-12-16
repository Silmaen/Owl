/**
 * @file Spin.h
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "ComponentTraits.h"
#include "core/Core.h"
#include "core/Serializer.h"
#include "math/vectors.h"

namespace owl::scene {
class Entity;
class Scene;
}// namespace owl::scene

namespace owl::scene::component {

/**
 * @brief
 *  Turns an entity on itself at a steady rate: a planet on its axis, its day.
 *
 * The `owl.orbits` system runs on the fixed tick before the physics: it advances `angle` by the tick (warped durations
 * included) and writes the rotation of the entity, whose +Y axis (the pole) points along `axis` and which turns about
 * it by `angle`. Between two ticks the entity is drawn turned as the physics bodies are drawn, blended by the same
 * fraction of a tick, and the exact angle comes back before the next ticks. The rotation is kept in double: the frame of a `Planet` (its terrain, its collision patches, its
 * drawing) is read from it, not from the float rotation of the `Transform`. The bodies resting on a spinning planet
 * turn with it, and its `Atmosphere` turns with it. The entity is a root of the hierarchy.
 * @ingroup experimental
 */
struct OWL_API Spin {
	/// Whether the entity turns; off leaves its rotation as it is.
	bool enabled = true;
	/// World direction of the pole, the axis the entity turns about (normalised when read).
	math::vec3 axis{0.f, 1.f, 0.f};
	/// Time of one turn, in seconds (a sidereal day); negative turns the other way.
	double period = 21'600.0;
	/// Angle turned about the axis, in degrees; advanced by the `owl.orbits` system in Play.
	double angle = 0.0;

	/// Runtime: the angle after the last tick, exact (`angle` is blended between the last two ticks for drawing).
	double m_angle = 0.0;
	/// Runtime: the angle before the last tick.
	double m_previousAngle = 0.0;
	/// Runtime: the entity was turned by a tick once.
	bool m_ticked = false;

	/// Shortest accepted period, in seconds.
	static constexpr double minPeriod = 1.0;

	/**
	 * @brief
	 *  The unit pole, +Y when `axis` is null.
	 * @return The pole.
	 */
	[[nodiscard]] auto getPole() const -> math::vec3d;

	/**
	 * @brief
	 *  The angular velocity, about the pole.
	 * @return The angular velocity, in radians per second; null when switched off.
	 */
	[[nodiscard]] auto getAngularVelocity() const -> math::vec3d;

	/**
	 * @brief
	 *  The axes of the entity turned by `angle`: its +Y along the pole.
	 * @param[out] oAxisX World direction of the entity's X axis.
	 * @param[out] oAxisY World direction of the entity's Y axis.
	 * @param[out] oAxisZ World direction of the entity's Z axis.
	 */
	void getAxes(math::vec3d& oAxisX, math::vec3d& oAxisY, math::vec3d& oAxisZ) const;

	/**
	 * @brief
	 *  The rotation as Euler angles, in radians, in the order `math::Transform` composes them.
	 * @return The Euler angles.
	 */
	[[nodiscard]] auto getEulerAngles() const -> math::vec3;

	/**
	 * @brief
	 *  Get the display name for this component.
	 * @return The display name.
	 */
	static auto name() -> const char* { return "Spin"; }

	/**
	 * @brief
	 *  Get the YAML key for this component.
	 * @return The YAML key.
	 */
	static auto key() -> const char* { return "Spin"; }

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

/**
 * @brief
 *  Velocity of a point carried by an entity: its `Orbit` velocity plus the turn of its `Spin` about its centre. The
 *  ground of a planet moves at that velocity, and so does a body resting on it.
 * @param[in] iScene The scene of the entity.
 * @param[in] iEntity The entity carrying the point.
 * @param[in] iPoint The point, in world coordinates.
 * @return The world velocity of the point; null for an invalid entity or one that does not move.
 * @ingroup experimental
 */
[[nodiscard]] OWL_API auto getCarriedVelocity(const Scene& iScene, const Entity& iEntity, const math::vec3d& iPoint)
		-> math::vec3d;

}// namespace owl::scene::component
