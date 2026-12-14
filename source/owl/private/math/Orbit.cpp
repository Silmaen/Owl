/**
 * @file Orbit.cpp
 * @author Silmaen
 * @date 06/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "math/Orbit.h"
#include "math/elementaryFunctions.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <optional>

namespace owl::math {

namespace {

// Beyond this argument exp overflows a double: the hyperbola is then out of reach.
constexpr double g_MaxHyperbolicArgument = 700.0;
constexpr int g_MaxNewtonIterations = 64;
constexpr double g_NewtonTolerance = 1e-12;

struct Stumpff {
	double c;
	double s;
};

// Stumpff functions C(z) and S(z) of the universal variable formulation.
auto stumpff(const double iZ) -> std::optional<Stumpff> {
	if (iZ > 1e-8) {
		const double root = std::sqrt(iZ);
		return Stumpff{.c = (1.0 - math::cos(root)) / iZ, .s = (root - math::sin(root)) / (iZ * root)};
	}
	if (iZ < -1e-8) {
		const double root = std::sqrt(-iZ);
		if (root > g_MaxHyperbolicArgument)
			return std::nullopt;
		const double grow = math::exp(root);
		const double shrink = 1.0 / grow;
		const double cosh = 0.5 * (grow + shrink);
		const double sinh = 0.5 * (grow - shrink);
		return Stumpff{.c = (cosh - 1.0) / -iZ, .s = (sinh - root) / (-iZ * root)};
	}
	// Taylor series near the parabola.
	return Stumpff{.c = 0.5 - iZ / 24.0 + iZ * iZ / 720.0, .s = 1.0 / 6.0 - iZ / 120.0 + iZ * iZ / 5040.0};
}

auto straightLine(const OrbitState& iState, const double iSeconds) -> OrbitState {
	return {.position = iState.position + iState.velocity * iSeconds, .velocity = iState.velocity};
}

auto isFinite(const vec3d& iVector) -> bool {
	return std::isfinite(iVector.x()) && std::isfinite(iVector.y()) && std::isfinite(iVector.z());
}

}// namespace

auto propagateKepler(const OrbitState& iState, const double iGravitationalParameter, double iSeconds) -> OrbitState {
	const double r0 = iState.position.norm();
	if (iGravitationalParameter <= 0.0 || r0 <= 0.0 || iSeconds == 0.0)
		return straightLine(iState, iSeconds);
	const double mu = iGravitationalParameter;
	const double sqrtMu = std::sqrt(mu);
	const double radialSpeed = (iState.position * iState.velocity) / r0;
	// Inverse of the semi-major axis: positive on an ellipse, zero on a parabola, negative on a hyperbola.
	const double alpha = 2.0 / r0 - iState.velocity.normSq() / mu;
	if (alpha > 1e-12) {
		// Whole periods bring the body back to its start: only the rest of the duration is solved.
		const double period = 2.0 * std::numbers::pi * std::sqrt(1.0 / (alpha * alpha * alpha) / mu);
		iSeconds = std::fmod(iSeconds, period);
	}
	double chi = alpha > 1e-12 ? sqrtMu * alpha * iSeconds : sqrtMu * iSeconds / r0;
	const double radialTerm = r0 * radialSpeed / sqrtMu;
	const double energyTerm = 1.0 - alpha * r0;
	Stumpff functions{.c = 0.5, .s = 1.0 / 6.0};
	bool converged = false;
	for (int iteration = 0; iteration < g_MaxNewtonIterations; ++iteration) {
		const double chiSq = chi * chi;
		const auto value = stumpff(alpha * chiSq);
		if (!value)
			return straightLine(iState, iSeconds);
		functions = *value;
		const double timeError = radialTerm * chiSq * functions.c + energyTerm * chiSq * chi * functions.s + r0 * chi -
								 sqrtMu * iSeconds;
		const double slope =
				radialTerm * chi * (1.0 - alpha * chiSq * functions.s) + energyTerm * chiSq * functions.c + r0;
		if (slope == 0.0 || !std::isfinite(slope))
			break;
		const double delta = timeError / slope;
		chi -= delta;
		if (std::abs(delta) <= g_NewtonTolerance * std::max(1.0, std::abs(chi))) {
			converged = true;
			break;
		}
	}
	const auto final = stumpff(alpha * chi * chi);
	if (!converged || !final)
		return straightLine(iState, iSeconds);
	functions = *final;
	const double chiSq = chi * chi;
	const double f = 1.0 - chiSq / r0 * functions.c;
	const double g = iSeconds - chiSq * chi / sqrtMu * functions.s;
	const vec3d position = iState.position * f + iState.velocity * g;
	const double r = position.norm();
	if (r <= 0.0)
		return straightLine(iState, iSeconds);
	const double fDot = sqrtMu / (r * r0) * (alpha * chiSq * chi * functions.s - chi);
	const double gDot = 1.0 - chiSq / r * functions.c;
	const OrbitState result{.position = position, .velocity = iState.position * fDot + iState.velocity * gDot};
	return isFinite(result.position) && isFinite(result.velocity) ? result : straightLine(iState, iSeconds);
}

auto propagateUniform(const OrbitState& iState, const vec3d& iAcceleration, const double iSeconds) -> OrbitState {
	return {.position = iState.position + iState.velocity * iSeconds + iAcceleration * (0.5 * iSeconds * iSeconds),
			.velocity = iState.velocity + iAcceleration * iSeconds};
}

namespace {

constexpr double g_TwoPi = 2.0 * std::numbers::pi;
// Below this eccentricity the orbit is a circle: the periapsis sits on the ascending node.
constexpr double g_CircularEccentricity = 1e-11;
// Distance kept from the parabola, which the elements cannot hold.
constexpr double g_ParabolicMargin = 1e-10;

auto wrapAngle(const double iAngle) -> double {
	const double wrapped = iAngle - g_TwoPi * std::floor(iAngle / g_TwoPi);
	return wrapped >= g_TwoPi ? 0.0 : wrapped;
}

auto hyperbolicSine(const double iX) -> double {
	const double grow = math::exp(iX);
	return 0.5 * (grow - 1.0 / grow);
}

auto hyperbolicCosine(const double iX) -> double {
	const double grow = math::exp(iX);
	return 0.5 * (grow + 1.0 / grow);
}

auto hyperbolicArcSine(const double iX) -> double {
	const double magnitude = std::abs(iX);
	const double value = math::log(magnitude + std::sqrt(magnitude * magnitude + 1.0));
	return iX < 0.0 ? -value : value;
}

// Eccentric anomaly of an ellipse from its mean anomaly: Kepler's equation M = E - e sin E, by Newton.
auto eccentricAnomaly(const double iMean, const double iEccentricity) -> double {
	const double mean = wrapAngle(iMean);
	double anomaly = iEccentricity < 0.8 ? mean : std::numbers::pi;
	for (int iteration = 0; iteration < g_MaxNewtonIterations; ++iteration) {
		const double delta =
				(anomaly - iEccentricity * math::sin(anomaly) - mean) / (1.0 - iEccentricity * math::cos(anomaly));
		anomaly -= delta;
		if (std::abs(delta) <= g_NewtonTolerance)
			break;
	}
	return anomaly;
}

// Hyperbolic anomaly from the hyperbolic mean anomaly: M = e sinh H - H, by Newton.
auto hyperbolicAnomaly(const double iMean, const double iEccentricity) -> double {
	if (iMean == 0.0)
		return 0.0;
	double anomaly = std::copysign(math::log(2.0 * std::abs(iMean) / iEccentricity + 1.8), iMean);
	for (int iteration = 0; iteration < g_MaxNewtonIterations; ++iteration) {
		anomaly = std::clamp(anomaly, -g_MaxHyperbolicArgument, g_MaxHyperbolicArgument);
		const double delta = (iEccentricity * hyperbolicSine(anomaly) - anomaly - iMean) /
							 (iEccentricity * hyperbolicCosine(anomaly) - 1.0);
		anomaly -= delta;
		if (std::abs(delta) <= g_NewtonTolerance * std::max(1.0, std::abs(anomaly)))
			break;
	}
	return anomaly;
}

auto trueAnomaly(const double iMean, const double iEccentricity) -> double {
	if (iEccentricity < 1.0) {
		const double anomaly = eccentricAnomaly(iMean, iEccentricity);
		return 2.0 * math::atan2(std::sqrt(1.0 + iEccentricity) * math::sin(0.5 * anomaly),
								 std::sqrt(1.0 - iEccentricity) * math::cos(0.5 * anomaly));
	}
	const double anomaly = hyperbolicAnomaly(iMean, iEccentricity);
	return 2.0 * math::atan2(std::sqrt(iEccentricity + 1.0) * hyperbolicSine(0.5 * anomaly),
							 std::sqrt(iEccentricity - 1.0) * hyperbolicCosine(0.5 * anomaly));
}

// Orthonormal axes of a frame: X the reference, Z the pole, Y completing a right-handed basis.
struct FrameAxes {
	vec3d x;
	vec3d y;
	vec3d z;
};

auto axesOf(const OrbitFrame& iFrame) -> FrameAxes {
	const vec3d z = iFrame.pole.normalized();
	const vec3d x = (iFrame.reference - z * (iFrame.reference * z)).normalized();
	return {.x = x, .y = z ^ x, .z = z};
}

}// namespace

auto OrbitElements::getPeriapsis() const -> double { return semiMajorAxis * (1.0 - eccentricity); }

auto OrbitElements::getApoapsis() const -> double {
	return isClosed() ? semiMajorAxis * (1.0 + eccentricity) : std::numeric_limits<double>::infinity();
}

auto OrbitElements::getPeriod(const double iGravitationalParameter) const -> double {
	if (!isClosed() || iGravitationalParameter <= 0.0)
		return std::numeric_limits<double>::infinity();
	return g_TwoPi / getMeanMotion(iGravitationalParameter);
}

auto OrbitElements::getMeanMotion(const double iGravitationalParameter) const -> double {
	if (iGravitationalParameter <= 0.0 || semiMajorAxis == 0.0)
		return 0.0;
	const double axis = std::abs(semiMajorAxis);
	return std::sqrt(iGravitationalParameter / (axis * axis * axis));
}

auto OrbitElements::getTrueAnomaly() const -> double { return trueAnomaly(meanAnomaly, eccentricity); }

auto toOrbitElements(const OrbitState& iState, const double iGravitationalParameter, const OrbitFrame& iFrame)
		-> OrbitElements {
	const double mu = iGravitationalParameter;
	const auto axes = axesOf(iFrame);
	const auto local = [&axes](const vec3d& iVector) -> vec3d {
		return {iVector * axes.x, iVector * axes.y, iVector * axes.z};
	};
	const vec3d position = local(iState.position);
	const vec3d velocity = local(iState.velocity);
	const double distance = position.norm();
	if (mu <= 0.0 || distance <= 0.0)
		return {};
	vec3d momentum = position ^ velocity;
	double momentumNorm = momentum.norm();
	if (momentumNorm <= 0.0) {
		// A radial fall has no plane: the pole stands in for its normal.
		momentum = {0.0, 0.0, std::numeric_limits<double>::min()};
		momentumNorm = momentum.norm();
	}
	const vec3d normal = momentum / momentumNorm;
	const vec3d eccentricityVector =
			(position * (velocity.normSq() - mu / distance) - velocity * (position * velocity)) / mu;
	double eccentricity = eccentricityVector.norm();
	if (std::abs(eccentricity - 1.0) < g_ParabolicMargin)
		eccentricity = 1.0 + g_ParabolicMargin;
	const double semiLatusRectum = momentumNorm * momentumNorm / mu;

	const vec3d node{-momentum.y(), momentum.x(), 0.0};
	const double nodeNorm = node.norm();
	const vec3d nodeDirection = nodeNorm > 1e-12 * momentumNorm ? node / nodeNorm : vec3d{1.0, 0.0, 0.0};
	const bool circular = eccentricity <= g_CircularEccentricity;
	const vec3d periapsisDirection = circular ? nodeDirection : eccentricityVector / eccentricityVector.norm();

	OrbitElements elements;
	const double e = circular ? 0.0 : eccentricity;
	elements.eccentricity = e;
	elements.semiMajorAxis = semiLatusRectum / (1.0 - e * e);
	elements.inclination = math::acos(std::clamp(normal.z(), -1.0, 1.0));
	elements.ascendingNode = wrapAngle(math::atan2(nodeDirection.y(), nodeDirection.x()));
	elements.periapsisArgument =
			wrapAngle(math::atan2((nodeDirection ^ periapsisDirection) * normal, nodeDirection * periapsisDirection));
	const double anomaly = math::atan2((periapsisDirection ^ position) * normal, periapsisDirection * position);
	if (e < 1.0) {
		const double eccentric = math::atan2(std::sqrt(1.0 - e * e) * math::sin(anomaly), e + math::cos(anomaly));
		elements.meanAnomaly = wrapAngle(eccentric - e * math::sin(eccentric));
	} else {
		const double sine = std::sqrt(e * e - 1.0) * math::sin(anomaly) / (1.0 + e * math::cos(anomaly));
		elements.meanAnomaly = e * sine - hyperbolicArcSine(sine);
	}
	return elements;
}

auto toOrbitState(const OrbitElements& iElements, const double iGravitationalParameter, const OrbitFrame& iFrame)
		-> OrbitState {
	const double e = iElements.eccentricity;
	const double semiLatusRectum = iElements.semiMajorAxis * (1.0 - e * e);
	if (iGravitationalParameter <= 0.0 || semiLatusRectum <= 0.0)
		return {};
	const double anomaly = trueAnomaly(iElements.meanAnomaly, e);
	const double cosNode = math::cos(iElements.ascendingNode);
	const double sinNode = math::sin(iElements.ascendingNode);
	const double cosArgument = math::cos(iElements.periapsisArgument);
	const double sinArgument = math::sin(iElements.periapsisArgument);
	const double cosInclination = math::cos(iElements.inclination);
	const double sinInclination = math::sin(iElements.inclination);
	// Periapsis direction P and the direction Q a quarter turn ahead in the orbital plane.
	const vec3d p{cosNode * cosArgument - sinNode * sinArgument * cosInclination,
				  sinNode * cosArgument + cosNode * sinArgument * cosInclination, sinArgument * sinInclination};
	const vec3d q{-cosNode * sinArgument - sinNode * cosArgument * cosInclination,
				  -sinNode * sinArgument + cosNode * cosArgument * cosInclination, cosArgument * sinInclination};
	const double cosAnomaly = math::cos(anomaly);
	const double sinAnomaly = math::sin(anomaly);
	const double distance = semiLatusRectum / (1.0 + e * cosAnomaly);
	const double speed = std::sqrt(iGravitationalParameter / semiLatusRectum);
	const vec3d position = (p * cosAnomaly + q * sinAnomaly) * distance;
	const vec3d velocity = (q * (e + cosAnomaly) - p * sinAnomaly) * speed;
	const auto axes = axesOf(iFrame);
	const auto world = [&axes](const vec3d& iVector) -> vec3d {
		return axes.x * iVector.x() + axes.y * iVector.y() + axes.z * iVector.z();
	};
	return {.position = world(position), .velocity = world(velocity)};
}

auto advanceOrbit(const OrbitElements& iElements, const double iGravitationalParameter, const double iSeconds)
		-> OrbitElements {
	OrbitElements elements = iElements;
	elements.meanAnomaly += elements.getMeanMotion(iGravitationalParameter) * iSeconds;
	if (elements.isClosed())
		elements.meanAnomaly = wrapAngle(elements.meanAnomaly);
	return elements;
}

auto sphereOfInfluence(const double iDistance, const double iGravitationalParameter,
					   const double iParentGravitationalParameter) -> double {
	if (iParentGravitationalParameter <= 0.0)
		return std::numeric_limits<double>::infinity();
	if (iGravitationalParameter <= 0.0 || iDistance <= 0.0)
		return 0.0;
	return iDistance * math::exp(0.4 * math::log(iGravitationalParameter / iParentGravitationalParameter));
}

}// namespace owl::math
