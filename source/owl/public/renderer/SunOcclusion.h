/**
 * @file SunOcclusion.h
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include "core/Core.h"
#include "math/vectors.h"

#include <span>

namespace owl::renderer {

/**
 * @brief
 *  A sphere that may hide the sun from an eye: a planet or a moon casting eclipses.
 * @ingroup experimental
 */
struct OWL_API SunOccluder {
	/// Centre of the sphere, in metres, in the space of the eye.
	math::vec3d centre{0.0, 0.0, 0.0};
	/// Radius of the sphere, in metres.
	double radius = 0.0;
};

/**
 * @brief
 *  Share of the sun disc an eye sees past spheres: 1 in full light, 0 in the umbra.
 *
 * Each sphere covers the circle of its angular radius around its direction; the covered area of the sun disc is the
 * overlap of two circles of the sky (small angles), the spheres added up (an overlap between two spheres counted
 * twice, the result clamped). A sphere behind the eye relative to the sun, or around the eye, is skipped.
 * @param[in] iEye Position of the eye, in metres.
 * @param[in] iToSun Unit direction toward the sun.
 * @param[in] iSunAngularRadius Angular radius of the sun disc, in radians (0.00465 for the Sun seen from the Earth);
 *  0 is a point: hidden or not.
 * @param[in] iOccluders The spheres.
 * @return The visible share, from 0 to 1.
 * @ingroup experimental
 */
[[nodiscard]] OWL_API auto computeSunVisibility(const math::vec3d& iEye, const math::vec3d& iToSun,
												double iSunAngularRadius, std::span<const SunOccluder> iOccluders)
		-> float;

}// namespace owl::renderer
