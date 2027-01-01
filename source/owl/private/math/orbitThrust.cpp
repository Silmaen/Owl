/**
 * @file orbitThrust.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "math/orbitThrust.h"

#include <algorithm>
#include <cmath>

namespace owl::math {

namespace {

// Share of the time scale of the motion in one step: 63 steps per circular orbit.
constexpr double g_StepShare = 0.1;
constexpr double g_MinThrustStep = 1e-3;
// Sine of the angle between position and velocity under which the orbit has no plane.
constexpr double g_RadialSine = 1e-12;

// The push over a duration, its direction read halfway since it turns with the velocity.
auto push(const OrbitState& iState, const vec3d& iThrust, const double iSeconds) -> OrbitState {
	const OrbitState halfway{.position = iState.position,
							 .velocity = iState.velocity + fromOrbitAxes(iState, iThrust) * (0.5 * iSeconds)};
	return {.position = iState.position, .velocity = iState.velocity + fromOrbitAxes(halfway, iThrust) * iSeconds};
}

}// namespace

auto fromOrbitAxes(const OrbitState& iState, const vec3d& iVector) -> vec3d {
	const double speed = iState.velocity.norm();
	if (speed <= 0.0)
		return {0.0, 0.0, 0.0};
	const vec3d prograde = iState.velocity / speed;
	const vec3d momentum = iState.position ^ iState.velocity;
	const double length = momentum.norm();
	if (length <= g_RadialSine * iState.position.norm() * speed)
		return prograde * iVector.x();
	const vec3d normal = momentum / length;
	return prograde * iVector.x() + normal * iVector.y() + (prograde ^ normal) * iVector.z();
}

auto getThrustStep(const OrbitState& iState, const double iGravitationalParameter, const vec3d& iThrust) -> double {
	const double distance = iState.position.norm();
	double scale = std::sqrt(distance * distance * distance / iGravitationalParameter);
	if (const double speed = iState.velocity.norm(); speed > 0.0)
		scale = std::min(scale, distance / speed);
	if (const double acceleration = iThrust.norm(); acceleration > 0.0)
		scale = std::min(scale, std::sqrt(distance / acceleration));
	return std::max(g_StepShare * scale, g_MinThrustStep);
}

auto propagateThrust(const OrbitState& iState, const double iGravitationalParameter, const vec3d& iThrust,
					 const double iSeconds) -> OrbitState {
	const OrbitState pushed = push(iState, iThrust, 0.5 * iSeconds);
	return push(propagateKepler(pushed, iGravitationalParameter, iSeconds), iThrust, 0.5 * iSeconds);
}

}// namespace owl::math
