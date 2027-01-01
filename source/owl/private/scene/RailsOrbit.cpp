/**
 * @file RailsOrbit.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "math/orbitThrust.h"
#include "scene/RailsOrbit.h"

#include <cstdint>

namespace owl::scene {

namespace {

// Most steps of one call: years of a low orbit read at once stop there instead of holding the thread.
constexpr uint32_t g_MaxThrustSteps = 1'000'000;

}// namespace

void RailsOrbit::advanceThrust(const double iGravitationalParameter, const double iTime) {
	if (iGravitationalParameter <= 0.0)
		return;
	for (uint32_t count = 0; count < g_MaxThrustSteps && isThrusting(); ++count) {
		const auto state = math::toOrbitState(elements, iGravitationalParameter);
		if (state.position.normSq() <= 0.0)
			return;
		const double left = thrustEnd - epoch;
		if (left <= 0.0) {
			thrust = {0.0, 0.0, 0.0};
			return;
		}
		const double step = math::getThrustStep(state, iGravitationalParameter, thrust);
		const bool last = left <= step;
		const double next = last ? thrustEnd : epoch + step;
		if (next > iTime)
			return;
		// The elements are written at each step: the bits do not depend on how many steps a call makes.
		const auto moved = math::propagateThrust(state, iGravitationalParameter, thrust, last ? left : step);
		elements = math::toOrbitElements(moved, iGravitationalParameter);
		epoch = next;
		if (last)
			thrust = {0.0, 0.0, 0.0};
	}
}

auto RailsOrbit::getElementsAt(const double iGravitationalParameter, const double iTime) const -> math::OrbitElements {
	RailsOrbit carried = *this;
	carried.advanceThrust(iGravitationalParameter, iTime);
	const double rest = iTime - carried.epoch;
	const auto conic = math::advanceOrbit(carried.elements, iGravitationalParameter, rest);
	if (!carried.isThrusting() || rest <= 0.0 || iGravitationalParameter <= 0.0)
		return conic;
	const auto state = math::toOrbitState(carried.elements, iGravitationalParameter);
	// More than a step left: the steps of one call ran out.
	if (state.position.normSq() <= 0.0 ||
		rest > 2.0 * math::getThrustStep(state, iGravitationalParameter, carried.thrust))
		return conic;
	return math::toOrbitElements(math::propagateThrust(state, iGravitationalParameter, carried.thrust, rest),
								 iGravitationalParameter);
}

}// namespace owl::scene
