/**
 * @file orbitThrust.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "math/Orbit.h"
#include "math/vectors.h"

namespace owl::math {

/**
 * @brief
 *  A vector given in the axes of an orbit, in the axes of the world.
 * @param[in] iState The state on the orbit, relative to its centre.
 * @param[in] iVector The vector: along the velocity, along the angular momentum (the normal of the orbit), then away
 *  from the centre, across the velocity in the plane of the orbit.
 * @return The world vector; only its part along the velocity when the state has no orbital plane, zero at rest.
 */
[[nodiscard]] auto fromOrbitAxes(const OrbitState& iState, const vec3d& iVector) -> vec3d;

/**
 * @brief
 *  Duration of a step of `propagateThrust` small enough for the turn of the orbit and for the thrust: about a sixtieth
 *  of a circular orbit, less near the centre.
 * @param[in] iState The state at the start of the step.
 * @param[in] iGravitationalParameter Mass of the centre times the gravitational constant, above 0.
 * @param[in] iThrust The acceleration in the axes of the orbit (`fromOrbitAxes`).
 * @return The duration, in seconds, above 0.
 */
[[nodiscard]] auto getThrustStep(const OrbitState& iState, double iGravitationalParameter, const vec3d& iThrust)
		-> double;

/**
 * @brief
 *  One step of an orbit under a constant acceleration in its own axes: half of the push, the exact conic arc, the other
 *  half. Without a push the step is the conic itself, so the error follows the thrust and never the gravity.
 * @param[in] iState The state at the start of the step.
 * @param[in] iGravitationalParameter Mass of the centre times the gravitational constant.
 * @param[in] iThrust The acceleration in the axes of the orbit (`fromOrbitAxes`), in world units per second squared.
 * @param[in] iSeconds Duration, at most the one of `getThrustStep`.
 * @return The state at the end of the step.
 */
[[nodiscard]] auto propagateThrust(const OrbitState& iState, double iGravitationalParameter, const vec3d& iThrust,
								   double iSeconds) -> OrbitState;

}// namespace owl::math
