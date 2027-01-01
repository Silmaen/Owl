/**
 * @file lambert.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/expected.h"
#include "math/OrbitTransfer.h"
#include "math/vectors.h"

#include <cstdint>

namespace owl::math {

/**
 * @brief
 *  Why a Lambert problem has no solution.
 */
enum struct LambertFailure : uint8_t {
	BadInput,///< A time or a mass not above 0, or a position at the centre.
	UndefinedPlane,///< A transfer angle of 0 or 180 degrees.
	NoArc,///< No arc of less than one revolution lasts that time.
	Degenerate,///< The arc gives no velocity at its ends.
};

/**
 * @brief
 *  `solveLambert` without a log: for the solvers trying many transfers, where a miss is an answer.
 * @param[in] iFrom Position of the departure, relative to the attracting centre.
 * @param[in] iTo Position of the arrival, relative to the same centre.
 * @param[in] iSeconds Time of flight, in seconds.
 * @param[in] iGravitationalParameter Mass of the centre times the gravitational constant.
 * @param[in] iLongWay False for the transfer angle below 180 degrees, true for the one above.
 * @return The velocities at both ends, or why there are none.
 */
[[nodiscard]] auto findLambertArc(const vec3d& iFrom, const vec3d& iTo, double iSeconds, double iGravitationalParameter,
								  bool iLongWay) -> expected<LambertSolution, LambertFailure>;

}// namespace owl::math
