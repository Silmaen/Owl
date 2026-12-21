/**
 * @file Snapping.h
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "math/vectors.h"

#include <cmath>

/**
 * @brief
 *  Snapping helpers of the in-game editing tools: a value or a point moved to the nearest step of a grid, an angle to
 *  the nearest step, a point onto a surface.
 */
namespace owl::math {

/**
 * @brief
 *  Move a value to the nearest multiple of a step.
 * @param[in] iValue The value.
 * @param[in] iStep Size of a step; zero or negative leaves the value as it is.
 * @param[in] iOrigin Value of one of the grid lines.
 * @return The value on the grid.
 */
[[nodiscard]] inline auto snapToGrid(const float iValue, const float iStep, const float iOrigin = 0.f) -> float {
	if (!(iStep > 0.f))
		return iValue;
	return iOrigin + std::round((iValue - iOrigin) / iStep) * iStep;
}

/**
 * @brief
 *  Move a point to the nearest node of a grid, axis by axis.
 * @param[in] iPoint The point.
 * @param[in] iStep Size of a cell.
 * @param[in] iOrigin A node of the grid.
 * @return The point on the grid.
 */
[[nodiscard]] inline auto snapToGrid(const vec3& iPoint, const float iStep, const vec3& iOrigin = vec3{0.f, 0.f, 0.f})
		-> vec3 {
	return {snapToGrid(iPoint.x(), iStep, iOrigin.x()), snapToGrid(iPoint.y(), iStep, iOrigin.y()),
			snapToGrid(iPoint.z(), iStep, iOrigin.z())};
}

/**
 * @brief
 *  Move an angle to the nearest multiple of a step.
 * @param[in] iAngle The angle, in radians.
 * @param[in] iStep Size of a step, in radians; zero or negative leaves the angle as it is.
 * @return The angle on the steps, in radians.
 */
[[nodiscard]] inline auto snapAngle(const float iAngle, const float iStep) -> float {
	return snapToGrid(iAngle, iStep, 0.f);
}

/**
 * @brief
 *  Move a point onto the plane tangent to a surface at a point, and out of it along the normal.
 * @param[in] iPoint The point to move.
 * @param[in] iSurfacePoint A point of the surface (the hit point of `scene::pickMesh`).
 * @param[in] iSurfaceNormal Normal of the surface at that point; need not be unit, zero leaves the point as it is.
 * @param[in] iOffset Distance kept from the surface along the normal.
 * @return The point on the surface, lifted by the offset.
 */
[[nodiscard]] inline auto snapToSurface(const vec3& iPoint, const vec3& iSurfacePoint, const vec3& iSurfaceNormal,
										const float iOffset = 0.f) -> vec3 {
	const float length = std::sqrt(iSurfaceNormal * iSurfaceNormal);
	if (!(length > 0.f))
		return iPoint;
	const vec3 normal = iSurfaceNormal * (1.f / length);
	const float distance = (iPoint - iSurfacePoint) * normal;
	return iPoint - normal * distance + normal * iOffset;
}

}// namespace owl::math
