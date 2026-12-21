/**
 * @file SunOcclusion.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "renderer/SunOcclusion.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <span>

namespace owl::renderer {

namespace {
// Area of the intersection of two discs of radii iA and iB whose centres are iDistance apart.
auto discOverlap(const double iA, const double iB, const double iDistance) -> double {
	constexpr double pi = std::numbers::pi;
	if (iDistance >= iA + iB)
		return 0.0;
	if (iDistance <= std::abs(iA - iB)) {
		const double smallest = std::min(iA, iB);
		return pi * smallest * smallest;
	}
	const double a2 = iA * iA;
	const double b2 = iB * iB;
	const double d2 = iDistance * iDistance;
	const double alpha = std::acos(std::clamp((d2 + a2 - b2) / (2.0 * iDistance * iA), -1.0, 1.0));
	const double beta = std::acos(std::clamp((d2 + b2 - a2) / (2.0 * iDistance * iB), -1.0, 1.0));
	const double kite = 0.5 * std::sqrt(std::max(0.0, (-iDistance + iA + iB) * (iDistance + iA - iB) *
															  (iDistance - iA + iB) * (iDistance + iA + iB)));
	return a2 * alpha + b2 * beta - kite;
}
}// namespace

auto computeSunVisibility(const math::vec3d& iEye, const math::vec3d& iToSun, const double iSunAngularRadius,
						  const std::span<const SunOccluder> iOccluders) -> float {
	const double sunLength = iToSun.norm();
	if (iOccluders.empty() || sunLength <= 0.0)
		return 1.f;
	const math::vec3d toSun = iToSun * (1.0 / sunLength);
	const double sun = std::max(iSunAngularRadius, 0.0);
	double covered = 0.0;
	for (const auto& occluder: iOccluders) {
		const math::vec3d offset = occluder.centre - iEye;
		const double distance = offset.norm();
		if (occluder.radius <= 0.0 || distance <= occluder.radius || offset * toSun <= 0.0)
			continue;
		const double size = std::asin(std::min(occluder.radius / distance, 1.0));
		const double separation = std::acos(std::clamp((offset * toSun) / distance, -1.0, 1.0));
		if (sun <= 0.0) {
			if (separation < size)
				return 0.f;
			continue;
		}
		covered += discOverlap(sun, size, separation) / (std::numbers::pi * sun * sun);
	}
	return static_cast<float>(std::clamp(1.0 - covered, 0.0, 1.0));
}

}// namespace owl::renderer
