/**
 * @file VectorPrecision.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include "math/vectors.h"

namespace owl::physics {

/**
 * @brief
 *  Widen a single-precision vector to double precision.
 * @param[in] iVector The vector to widen.
 * @return The same vector in double precision.
 */
[[nodiscard]] inline auto toDouble(const math::vec3f& iVector) -> math::vec3d {
	return {static_cast<double>(iVector.x()), static_cast<double>(iVector.y()), static_cast<double>(iVector.z())};
}

/**
 * @brief
 *  Narrow a double-precision vector to single precision.
 * @param[in] iVector The vector to narrow.
 * @return The same vector in single precision.
 */
[[nodiscard]] inline auto toFloat(const math::vec3d& iVector) -> math::vec3f {
	return {static_cast<float>(iVector.x()), static_cast<float>(iVector.y()), static_cast<float>(iVector.z())};
}

}// namespace owl::physics
