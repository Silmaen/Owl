/**
 * @file OrbitTransfer.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "math/Orbit.h"
#include "math/vectors.h"

#include <optional>

namespace owl::math {

/**
 * @brief
 *  Velocities of a transfer orbit joining two positions.
 */
struct OWL_API LambertSolution {
	/// Velocity at the departure point, in world units per second.
	vec3d departureVelocity{0.0, 0.0, 0.0};
	/// Velocity at the arrival point, in world units per second.
	vec3d arrivalVelocity{0.0, 0.0, 0.0};
};

/**
 * @brief
 *  Zero-revolution Lambert problem: the conic arc joining two positions in a given time, by universal variables.
 *
 * The transfer angle is the one from `iFrom` to `iTo` turning about the normal of their plane: below 180 degrees for
 * the short way, above it for the long way. The time
 * equation is solved by bisection, over arcs of less than one revolution; a time that needs more is refused.
 * @param[in] iFrom Position of the departure, relative to the attracting centre.
 * @param[in] iTo Position of the arrival, relative to the same centre.
 * @param[in] iSeconds Time of flight, in seconds.
 * @param[in] iGravitationalParameter Mass of the centre times the gravitational constant.
 * @param[in] iLongWay False for the transfer angle below 180 degrees, true for the one above.
 * @return The departure and arrival velocities; none when the time or the mass is not above 0, when a position is the
 *  centre, when the transfer angle is 0 or 180 degrees (the plane of the transfer is undefined), or when no
 *  zero-revolution arc matches the time.
 */
[[nodiscard]] OWL_API auto solveLambert(const vec3d& iFrom, const vec3d& iTo, double iSeconds,
										double iGravitationalParameter, bool iLongWay = false)
		-> std::optional<LambertSolution>;

/**
 * @brief
 *  Instant at which two bodies on orbits around the same centre come closest.
 */
struct OWL_API ClosestApproach {
	/// Time from the epoch of the states, in seconds.
	double seconds = 0.0;
	/// Distance between the two bodies at that time, in world units.
	double distance = 0.0;
};

/**
 * @brief
 *  Closest approach of two bodies on orbits around the same point mass, over a span of time.
 *
 * The distance is sampled at regular steps over the span, both ends included, then the best interval around the
 * smallest sample is refined by golden section search. Two minima closer together than one sample step are not told
 * apart.
 * @param[in] iStateA State of the first body, relative to the centre.
 * @param[in] iStateB State of the second body, relative to the same centre.
 * @param[in] iGravitationalParameter Mass of the centre times the gravitational constant.
 * @param[in] iSeconds Span of time from the epoch, in seconds; negative looks back.
 * @param[in] iSamples Number of steps of the sampling, at least 2.
 * @return The time and the distance of the closest approach; the epoch when the span is empty.
 */
[[nodiscard]] OWL_API auto findClosestApproach(const OrbitState& iStateA, const OrbitState& iStateB,
											   double iGravitationalParameter, double iSeconds, int iSamples)
		-> ClosestApproach;

/**
 * @brief
 *  First time at which a body comes to the distance of a sphere around a second orbiting body.
 *
 * The distance between the two bodies is sampled over the span; the first sign change (entering or leaving the sphere)
 * is then bisected. A pass through the sphere shorter than one sample step is missed.
 * @param[in] iState State of the body, relative to the centre of the orbits.
 * @param[in] iGravitationalParameter Mass of the centre times the gravitational constant.
 * @param[in] iBodyState State of the body the sphere is centred on, relative to the same centre.
 * @param[in] iSphereRadius Radius of the sphere, in world units, above 0.
 * @param[in] iSeconds Span of time from the epoch, in seconds, above 0.
 * @param[in] iSamples Number of steps of the sampling, at least 1.
 * @return The time of the first crossing of the sphere surface, from the epoch; none when the span is not above 0, the
 *  radius is not above 0, or no crossing happens in the span.
 */
[[nodiscard]] OWL_API auto findSphereCrossing(const OrbitState& iState, double iGravitationalParameter,
											  const OrbitState& iBodyState, double iSphereRadius, double iSeconds,
											  int iSamples) -> std::optional<double>;

}// namespace owl::math
