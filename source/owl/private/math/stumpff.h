/**
 * @file stumpff.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "math/elementaryFunctions.h"

#include <cmath>
#include <optional>

namespace owl::math {

/// Beyond this argument exp overflows a double: the hyperbola is then out of reach.
inline constexpr double g_MaxHyperbolicArgument = 700.0;

/**
 * @brief
 *  Values of the Stumpff functions C(z) and S(z).
 */
struct Stumpff {
	/// C(z).
	double c;
	/// S(z).
	double s;
};

/**
 * @brief
 *  Stumpff functions of the universal variable formulation of an orbit.
 * @param[in] iZ The argument: above 0 on an ellipse, 0 on a parabola, below 0 on a hyperbola.
 * @return The values, or nothing when they overflow a double.
 */
[[nodiscard]] inline auto stumpff(const double iZ) -> std::optional<Stumpff> {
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

}// namespace owl::math
