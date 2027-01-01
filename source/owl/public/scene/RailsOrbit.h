/**
 * @file RailsOrbit.h
 * @author Silmaen
 * @date 20/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "core/UUID.h"
#include "math/Orbit.h"
#include "math/vectors.h"

#include <limits>

namespace owl::scene {

/**
 * @brief
 *  An orbit without a body: a craft far from the player kept as elements around a reference entity and carried
 *  along its arc by the clock of the scene alone (`PhysicCommand::setRailsOrbit`).
 *
 * The elements hold at `epoch`, a time of the rails clock of the scene (`Scene::getRailsTime()`); the state at any
 * other time is the closed-form arc, so a time warp costs nothing and an orbit does not drift. The records are saved
 * with the scene.
 *
 * An engine may burn on rails: a constant acceleration in the axes of the orbit. The elements then change; they are
 * integrated by steps whose ends depend on the record alone, so the orbit is the same bits whatever the frame rate and
 * whatever the times it is read at. The `owl.orbits` system moves the record from step to step.
 */
struct OWL_API RailsOrbit {
	/// Entity orbited, with an enabled `GravitySource` that gives the gravitational parameter (0: none).
	core::UUID reference{0};
	/// The elements at `epoch`, in the Y-up frame (`math::OrbitFrame`), angles in radians.
	math::OrbitElements elements;
	/// Time of the rails clock the elements hold at, in seconds.
	double epoch = 0.0;
	/**
	 * Acceleration from `epoch` on, in world units per second squared, in the axes of the orbit: along the velocity
	 * (prograde), along the normal of the orbit, and away from the centre across the velocity; zero follows the conic.
	 */
	math::vec3d thrust{0.0, 0.0, 0.0};
	/// Time of the rails clock the thrust stops at, in seconds.
	double thrustEnd = std::numeric_limits<double>::infinity();

	/**
	 * @brief
	 *  Whether an engine burns from `epoch` on.
	 * @return True with a thrust.
	 */
	[[nodiscard]] auto isThrusting() const -> bool { return thrust.normSq() > 0.0; }

	/**
	 * @brief
	 *  Move the record to the last step of its burn that ends at or before a time; the thrust is cleared once the burn is
	 *  over. The orbit read at any later time stays the same.
	 * @param[in] iGravitationalParameter Gravitational parameter of the reference.
	 * @param[in] iTime The time of the rails clock, in seconds.
	 */
	void advanceThrust(double iGravitationalParameter, double iTime);

	/**
	 * @brief
	 *  The elements at a time of the rails clock, the burn included; before `epoch` the conic is followed back without
	 *  thrust.
	 * @param[in] iGravitationalParameter Gravitational parameter of the reference.
	 * @param[in] iTime The time of the rails clock, in seconds.
	 * @return The elements.
	 */
	[[nodiscard]] auto getElementsAt(double iGravitationalParameter, double iTime) const -> math::OrbitElements;
};

}// namespace owl::scene
