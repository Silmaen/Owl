/**
 * @file Segment.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "math/Segment.h"

#include <algorithm>
#include <cmath>

namespace owl::math {

namespace {

// A point this close under the surface still counts as outside the sphere.
constexpr double g_surfaceTolerance = 1e-6;

}// namespace

auto segmentSphereEntry(const vec3d& iStart, const vec3d& iEnd, const vec3d& iCentre, const double iRadius)
		-> std::optional<double> {
	const double radius = iRadius - g_surfaceTolerance;
	if (radius <= 0.0)
		return std::nullopt;
	const vec3d direction = iEnd - iStart;
	const double lengthSq = direction.normSq();
	const vec3d fromStart = iStart - iCentre;
	if (lengthSq <= 0.0)
		return fromStart.normSq() < radius * radius ? std::optional<double>{0.0} : std::nullopt;
	// Measured from the end nearest to the centre: a far end would drown the tolerance in its rounding.
	const vec3d fromEnd = iEnd - iCentre;
	const bool startNearest = fromStart.normSq() <= fromEnd.normSq();
	const vec3d& nearest = startNearest ? fromStart : fromEnd;
	const double closest = -(nearest * direction) / lengthSq;
	const double distanceSq = (nearest + direction * closest).normSq();
	if (distanceSq >= radius * radius)
		return std::nullopt;
	const double half = std::sqrt((radius * radius - distanceSq) / lengthSq);
	// Limits of the segment from the end measured from.
	const double base = startNearest ? 0.0 : -1.0;
	const double first = std::max(closest - half, base);
	const double last = std::min(closest + half, base + 1.0);
	if (first < last)
		return first - base;
	return std::nullopt;
}

auto segmentHitsSphere(const vec3d& iStart, const vec3d& iEnd, const vec3d& iCentre, const double iRadius) -> bool {
	return segmentSphereEntry(iStart, iEnd, iCentre, iRadius).has_value();
}

}// namespace owl::math
