/**
 * @file OrbitTransfer.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/Log.h"
#include "math/OrbitTransfer.h"
#include "math/lambert.h"
#include "math/stumpff.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

namespace owl::math {

namespace {

constexpr double g_ParallelTolerance = 1e-12;
// Range of the universal variable: a fast hyperbola, and just under (2 pi)^2 where a whole revolution ends.
constexpr double g_LambertLow = -400.0;
constexpr double g_LambertHigh = 4.0 * std::numbers::pi * std::numbers::pi - 1e-6;
constexpr int g_BisectionIterations = 64;
constexpr int g_GoldenIterations = 48;
constexpr double g_InverseGoldenRatio = 0.6180339887498949;

// Geometry of one transfer: radii of the ends, transfer coefficient A (its sign is the way round) and the mass.
struct TransferGeometry {
	double r1;
	double r2;
	double coefficient;
	double mu;
};

// Universal variable y(z): positive where the transfer arc exists.
auto lambertY(const TransferGeometry& iGeometry, const double iZ) -> double {
	const Stumpff functions = stumpff(iZ).value_or(Stumpff{.c = 0.5, .s = 1.0 / 6.0});
	return iGeometry.r1 + iGeometry.r2 + iGeometry.coefficient * (iZ * functions.s - 1.0) / std::sqrt(functions.c);
}

// Time of flight of the arc of universal variable z, growing with z.
auto lambertTime(const TransferGeometry& iGeometry, const double iZ) -> double {
	const Stumpff functions = stumpff(iZ).value_or(Stumpff{.c = 0.5, .s = 1.0 / 6.0});
	const double y = std::max(lambertY(iGeometry, iZ), 0.0);
	const double chi = std::sqrt(y / functions.c);
	return (chi * chi * chi * functions.s + iGeometry.coefficient * std::sqrt(y)) / std::sqrt(iGeometry.mu);
}

// Bisection of a sign change: the half kept has the sign of the function at iLow.
template<typename Function>
auto bisectSign(const Function iFunction, const double iLow, const double iHigh) -> double {
	double lower = iLow;
	double upper = iHigh;
	const bool lowPositive = iFunction(lower) > 0.0;
	for (int iteration = 0; iteration < g_BisectionIterations; ++iteration) {
		const double middle = 0.5 * (lower + upper);
		if ((iFunction(middle) > 0.0) == lowPositive)
			lower = middle;
		else
			upper = middle;
	}
	return 0.5 * (lower + upper);
}

auto separation(const OrbitState& iStateA, const OrbitState& iStateB, const double iGravitationalParameter,
				const double iSeconds) -> double {
	const vec3d gap = propagateKepler(iStateA, iGravitationalParameter, iSeconds).position -
					  propagateKepler(iStateB, iGravitationalParameter, iSeconds).position;
	return gap.norm();
}

}// namespace

auto findLambertArc(const vec3d& iFrom, const vec3d& iTo, const double iSeconds, const double iGravitationalParameter,
					const bool iLongWay) -> expected<LambertSolution, LambertFailure> {
	const double r1 = iFrom.norm();
	const double r2 = iTo.norm();
	if (iSeconds <= 0.0 || iGravitationalParameter <= 0.0 || r1 <= 0.0 || r2 <= 0.0)
		return unexpected{LambertFailure::BadInput};
	const double sineTransfer = (iFrom ^ iTo).norm() / (r1 * r2);
	if (sineTransfer <= g_ParallelTolerance)
		return unexpected{LambertFailure::UndefinedPlane};
	const double cosTransfer = std::clamp((iFrom * iTo) / (r1 * r2), -1.0, 1.0);
	const double coefficient = (iLongWay ? -1.0 : 1.0) * sineTransfer * std::sqrt(r1 * r2 / (1.0 - cosTransfer));
	const TransferGeometry geometry{.r1 = r1, .r2 = r2, .coefficient = coefficient, .mu = iGravitationalParameter};
	const auto heightAt = [&geometry](const double iZ) -> double { return lambertY(geometry, iZ); };
	const auto lateAt = [&geometry, iSeconds](const double iZ) -> double {
		return lambertTime(geometry, iZ) - iSeconds;
	};
	// The short way has no arc below the variable where y gets positive; the long way has one everywhere.
	const double low = heightAt(g_LambertLow) > 0.0 ? g_LambertLow : bisectSign(heightAt, g_LambertLow, g_LambertHigh);
	if (lateAt(low) > 0.0 || lateAt(g_LambertHigh) < 0.0)
		return unexpected{LambertFailure::NoArc};
	const double y = std::max(heightAt(bisectSign(lateAt, low, g_LambertHigh)), 0.0);
	const double f = 1.0 - y / r1;
	const double g = coefficient * std::sqrt(y / iGravitationalParameter);
	const double gDot = 1.0 - y / r2;
	if (std::abs(g) <= 0.0)
		return unexpected{LambertFailure::Degenerate};
	return LambertSolution{.departureVelocity = (iTo - iFrom * f) / g, .arrivalVelocity = (iTo * gDot - iFrom) / g};
}

auto solveLambert(const vec3d& iFrom, const vec3d& iTo, const double iSeconds, const double iGravitationalParameter,
				  const bool iLongWay) -> std::optional<LambertSolution> {
	const auto arc = findLambertArc(iFrom, iTo, iSeconds, iGravitationalParameter, iLongWay);
	if (arc)
		return *arc;
	switch (arc.error()) {
		case LambertFailure::BadInput:
			OWL_CORE_WARN("OrbitTransfer: Lambert needs a positive time and mass, and two positions off the centre.")
			break;
		case LambertFailure::UndefinedPlane:
			OWL_CORE_WARN("OrbitTransfer: Lambert transfer angle of 0 or 180 degrees, the transfer plane is undefined.")
			break;
		case LambertFailure::NoArc:
			OWL_CORE_WARN("OrbitTransfer: Lambert time of flight {} s is outside the zero-revolution arcs.", iSeconds)
			break;
		case LambertFailure::Degenerate:
			OWL_CORE_WARN("OrbitTransfer: Lambert arc degenerates at the ends, no velocity.")
			break;
	}
	return std::nullopt;
}

auto findClosestApproach(const OrbitState& iStateA, const OrbitState& iStateB, const double iGravitationalParameter,
						 const double iSeconds, const int iSamples) -> ClosestApproach {
	const auto separationAt = [&](const double iTime) -> double {
		return separation(iStateA, iStateB, iGravitationalParameter, iTime);
	};
	const int count = std::max(iSamples, 2);
	const auto timeOf = [iSeconds, count](const int iIndex) -> double {
		return iSeconds * static_cast<double>(iIndex) / static_cast<double>(count);
	};
	int best = 0;
	double bestDistance = separationAt(timeOf(0));
	for (int index = 1; index <= count; ++index) {
		const double candidate = separationAt(timeOf(index));
		if (candidate < bestDistance) {
			best = index;
			bestDistance = candidate;
		}
	}
	double low = std::min(timeOf(std::max(best - 1, 0)), timeOf(std::min(best + 1, count)));
	double high = std::max(timeOf(std::max(best - 1, 0)), timeOf(std::min(best + 1, count)));
	double first = high - g_InverseGoldenRatio * (high - low);
	double second = low + g_InverseGoldenRatio * (high - low);
	double firstDistance = separationAt(first);
	double secondDistance = separationAt(second);
	for (int iteration = 0; iteration < g_GoldenIterations; ++iteration) {
		if (firstDistance < secondDistance) {
			high = second;
			second = first;
			secondDistance = firstDistance;
			first = high - g_InverseGoldenRatio * (high - low);
			firstDistance = separationAt(first);
		} else {
			low = first;
			first = second;
			firstDistance = secondDistance;
			second = low + g_InverseGoldenRatio * (high - low);
			secondDistance = separationAt(second);
		}
	}
	const double refined = 0.5 * (low + high);
	const double refinedDistance = separationAt(refined);
	if (refinedDistance < bestDistance)
		return {.seconds = refined, .distance = refinedDistance};
	return {.seconds = timeOf(best), .distance = bestDistance};
}

auto findSphereCrossing(const OrbitState& iState, const double iGravitationalParameter, const OrbitState& iBodyState,
						const double iSphereRadius, const double iSeconds, const int iSamples)
		-> std::optional<double> {
	if (iSphereRadius <= 0.0 || iSeconds <= 0.0) {
		OWL_CORE_WARN("OrbitTransfer: Sphere crossing needs a positive radius and a positive span of time.")
		return std::nullopt;
	}
	const auto insideAt = [&](const double iTime) -> bool {
		return separation(iState, iBodyState, iGravitationalParameter, iTime) < iSphereRadius;
	};
	const int count = std::max(iSamples, 1);
	const auto timeOf = [iSeconds, count](const int iIndex) -> double {
		return iSeconds * static_cast<double>(iIndex) / static_cast<double>(count);
	};
	bool previous = insideAt(0.0);
	for (int index = 1; index <= count; ++index) {
		const bool inside = insideAt(timeOf(index));
		if (inside != previous) {
			const auto outsideAt = [&](const double iTime) -> double { return insideAt(iTime) ? -1.0 : 1.0; };
			return bisectSign(outsideAt, timeOf(index - 1), timeOf(index));
		}
		previous = inside;
	}
	return std::nullopt;
}

}// namespace owl::math
