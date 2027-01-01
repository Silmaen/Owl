/**
 * @file rayTriangle.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include "math/vectors.h"

#include <cmath>
#include <optional>

namespace owl::math {

/**
 * @brief
 *  Intersect a ray with a triangle, both faces (Möller-Trumbore).
 * @param[in] iOrigin Origin of the ray.
 * @param[in] iDirection Direction of the ray.
 * @param[in] iA First corner of the triangle.
 * @param[in] iB Second corner of the triangle.
 * @param[in] iC Third corner of the triangle.
 * @param[in] iEpsilon Absolute determinant below which the ray is taken as parallel to the triangle.
 * @return The distance along the direction when the ray hits in front of its origin, nothing otherwise.
 */
inline auto hitTriangle(const vec3& iOrigin, const vec3& iDirection, const vec3& iA, const vec3& iB, const vec3& iC,
						const float iEpsilon) -> std::optional<float> {
	const vec3 edge1 = iB - iA;
	const vec3 edge2 = iC - iA;
	const vec3 p = iDirection ^ edge2;
	const float det = edge1 * p;
	if (std::abs(det) < iEpsilon)
		return std::nullopt;
	const float invDet = 1.f / det;
	const vec3 s = iOrigin - iA;
	const float u = (s * p) * invDet;
	if (u < 0.f || u > 1.f)
		return std::nullopt;
	const vec3 q = s ^ edge1;
	const float v = (iDirection * q) * invDet;
	if (v < 0.f || u + v > 1.f)
		return std::nullopt;
	const float t = (edge2 * q) * invDet;
	return t >= 0.f ? std::optional{t} : std::nullopt;
}

}// namespace owl::math
