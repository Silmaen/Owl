/**
 * @file Orbit.h
 * @author Silmaen
 * @date 06/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "math/vectors.h"

/**
 * @brief
 *  Namespace for mathematical functions.
 */
namespace owl::math {

/**
 * @brief
 *  Position and velocity of a body relative to the centre it falls toward.
 * @ingroup experimental
 */
struct OWL_API OrbitState {
	/// Position, in world units.
	vec3d position{0.0, 0.0, 0.0};
	/// Velocity, in world units per second.
	vec3d velocity{0.0, 0.0, 0.0};
};

/**
 * @brief
 *  Carry a body along its conic arc (ellipse, parabola or hyperbola) around a point mass, in closed form.
 *
 * Kepler's problem in universal variables: the result does not drift with the duration, a body on an ellipse comes back
 * to the same point every period. The maths are the deterministic `math::sin`, `cos` and `exp`: the same bits on every
 * target.
 * @param[in] iState The state relative to the centre.
 * @param[in] iGravitationalParameter Mass of the centre times the gravitational constant (`GravitySource`
 *  `getGravitationalParameter()`); 0 or less moves the body in a straight line.
 * @param[in] iSeconds Duration, in seconds; negative goes back in time.
 * @return The state after the duration; the straight line when the arc cannot be computed (body at the centre, an
 *  overflowing hyperbola).
 * @ingroup experimental
 */
[[nodiscard]] OWL_API auto propagateKepler(const OrbitState& iState, double iGravitationalParameter, double iSeconds)
		-> OrbitState;

/**
 * @brief
 *  Carry a body along its parabola under a constant acceleration, in closed form.
 * @param[in] iState The state.
 * @param[in] iAcceleration The acceleration, in world units per second squared.
 * @param[in] iSeconds Duration, in seconds.
 * @return The state after the duration.
 * @ingroup experimental
 */
[[nodiscard]] OWL_API auto propagateUniform(const OrbitState& iState, const vec3d& iAcceleration, double iSeconds)
		-> OrbitState;

/**
 * @brief
 *  Axes the orbital elements are measured from: the reference direction (ascending node at 0) and the pole (the
 *  north of the equatorial plane, inclination 0).
 *
 * The default is the Y-up world of the 3D scenes: the equatorial plane is XZ, an orbit of inclination 0 turns
 * counter-clockwise seen from +Y. A 2D scene uses `{.reference = {1, 0, 0}, .pole = {0, 0, 1}}`.
 * @ingroup experimental
 */
struct OWL_API OrbitFrame {
	/// Reference direction, in the equatorial plane; normalised when read.
	vec3d reference{1.0, 0.0, 0.0};
	/// North pole of the equatorial plane, orthogonal to `reference`; normalised when read.
	vec3d pole{0.0, 1.0, 0.0};
};

/**
 * @brief
 *  Keplerian elements of a conic orbit around a point mass.
 *
 * An ellipse has `eccentricity` below 1 and a positive `semiMajorAxis`; a hyperbola has `eccentricity` above 1 and
 * a negative `semiMajorAxis`. A parabola (`eccentricity` exactly 1) has no semi-major axis and is not represented.
 * Angles are in radians.
 * @ingroup experimental
 */
struct OWL_API OrbitElements {
	/// Semi-major axis, in world units: positive on an ellipse, negative on a hyperbola.
	double semiMajorAxis = 1.0;
	/// Eccentricity: 0 for a circle, below 1 for an ellipse, above 1 for a hyperbola.
	double eccentricity = 0.0;
	/// Angle between the orbital plane and the equatorial plane, 0 to pi; above pi / 2 the orbit is retrograde.
	double inclination = 0.0;
	/// Longitude of the ascending node, from the reference direction, 0 to 2 pi.
	double ascendingNode = 0.0;
	/// Argument of periapsis, from the ascending node in the direction of motion, 0 to 2 pi.
	double periapsisArgument = 0.0;
	/// Mean anomaly: 0 at periapsis, growing linearly with time (hyperbolic mean anomaly on a hyperbola).
	double meanAnomaly = 0.0;

	/**
	 * @brief
	 *  Whether the orbit is an ellipse: the body comes back.
	 * @return True when the eccentricity is below 1.
	 */
	[[nodiscard]] auto isClosed() const -> bool { return eccentricity < 1.0; }

	/**
	 * @brief
	 *  Distance from the centre at the closest point.
	 * @return The periapsis distance, in world units.
	 */
	[[nodiscard]] auto getPeriapsis() const -> double;

	/**
	 * @brief
	 *  Distance from the centre at the farthest point.
	 * @return The apoapsis distance, in world units; infinity on an open orbit.
	 */
	[[nodiscard]] auto getApoapsis() const -> double;

	/**
	 * @brief
	 *  Time to go once around.
	 * @param[in] iGravitationalParameter Mass of the centre times the gravitational constant.
	 * @return The period, in seconds; infinity on an open orbit or without a mass.
	 */
	[[nodiscard]] auto getPeriod(double iGravitationalParameter) const -> double;

	/**
	 * @brief
	 *  Rate at which the mean anomaly grows.
	 * @param[in] iGravitationalParameter Mass of the centre times the gravitational constant.
	 * @return The mean motion, in radians per second; 0 without a mass.
	 */
	[[nodiscard]] auto getMeanMotion(double iGravitationalParameter) const -> double;

	/**
	 * @brief
	 *  Angle of the body from periapsis, seen from the centre.
	 * @return The true anomaly, -pi to pi.
	 */
	[[nodiscard]] auto getTrueAnomaly() const -> double;
};

/**
 * @brief
 *  Elements of the orbit a state follows around a point mass.
 *
 * A circular orbit puts its periapsis on the ascending node, an equatorial one puts its ascending node on the
 * reference direction, so that the elements stay defined.
 * @param[in] iState The state relative to the centre.
 * @param[in] iGravitationalParameter Mass of the centre times the gravitational constant, above 0.
 * @param[in] iFrame Axes of the elements.
 * @return The elements; a state on an exact parabola gets an eccentricity just above 1.
 * @ingroup experimental
 */
[[nodiscard]] OWL_API auto toOrbitElements(const OrbitState& iState, double iGravitationalParameter,
										   const OrbitFrame& iFrame = {}) -> OrbitElements;

/**
 * @brief
 *  State of a body on an orbit, at the mean anomaly of its elements.
 * @param[in] iElements The elements.
 * @param[in] iGravitationalParameter Mass of the centre times the gravitational constant, above 0.
 * @param[in] iFrame Axes of the elements.
 * @return The state relative to the centre.
 * @ingroup experimental
 */
[[nodiscard]] OWL_API auto toOrbitState(const OrbitElements& iElements, double iGravitationalParameter,
										const OrbitFrame& iFrame = {}) -> OrbitState;

/**
 * @brief
 *  Elements of the same orbit some time later: the mean anomaly moves on, the shape stays.
 * @param[in] iElements The elements.
 * @param[in] iGravitationalParameter Mass of the centre times the gravitational constant.
 * @param[in] iSeconds Duration, in seconds; negative goes back in time.
 * @return The elements after the duration, the mean anomaly of an ellipse wrapped to 0 to 2 pi.
 * @ingroup experimental
 */
[[nodiscard]] OWL_API auto advanceOrbit(const OrbitElements& iElements, double iGravitationalParameter, double iSeconds)
		-> OrbitElements;

/**
 * @brief
 *  Radius of the sphere of influence of a body orbiting a heavier one (Laplace): inside it, the orbit around the
 *  body is the better approximation.
 * @param[in] iDistance Distance between the two bodies (or the semi-major axis of the orbit), in world units.
 * @param[in] iGravitationalParameter Gravitational parameter of the body.
 * @param[in] iParentGravitationalParameter Gravitational parameter of the body it orbits.
 * @return `iDistance * (iGravitationalParameter / iParentGravitationalParameter)^0.4`; infinity without a parent
 *  mass.
 * @ingroup experimental
 */
[[nodiscard]] OWL_API auto sphereOfInfluence(double iDistance, double iGravitationalParameter,
											 double iParentGravitationalParameter) -> double;

}// namespace owl::math
