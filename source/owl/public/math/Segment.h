/**
 * @file Segment.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include "core/Core.h"
#include "math/vectors.h"

#include <optional>

namespace owl::math {

/**
 * @brief
 *  Parameter at which a segment first enters a sphere.
 *
 * The sphere is taken 1e-6 smaller than its radius: a point standing on the surface (a ground point) is outside it.
 * @param[in] iStart First end of the segment.
 * @param[in] iEnd Second end of the segment.
 * @param[in] iCentre Centre of the sphere.
 * @param[in] iRadius Radius of the sphere, in the units of the points.
 * @return The parameter in [0, 1] along the segment, 0 when the start is inside; none when the segment does not
 *  reach the inside of the sphere.
 */
[[nodiscard]] OWL_API auto segmentSphereEntry(const vec3d& iStart, const vec3d& iEnd, const vec3d& iCentre,
											  double iRadius) -> std::optional<double>;

/**
 * @brief
 *  Whether a segment meets a sphere: an end inside it counts, an end on its surface does not.
 * @param[in] iStart First end of the segment.
 * @param[in] iEnd Second end of the segment.
 * @param[in] iCentre Centre of the sphere.
 * @param[in] iRadius Radius of the sphere, in the units of the points.
 * @return True when the segment passes through the inside of the sphere.
 */
[[nodiscard]] OWL_API auto segmentHitsSphere(const vec3d& iStart, const vec3d& iEnd, const vec3d& iCentre,
											 double iRadius) -> bool;

}// namespace owl::math
