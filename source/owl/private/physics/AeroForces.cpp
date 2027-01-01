/**
 * @file AeroForces.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "AeroForces.h"

#include "math/elementaryFunctions.h"
#include "math/trigonometry.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <span>

namespace owl::physics {

auto sumAeroForces(const std::span<const AeroPart> iParts, const AeroFlow& iFlow, const std::span<AeroLoad> oShares)
		-> AeroLoad {
	const bool shared = oShares.size() == iParts.size();
	if (shared)
		std::ranges::fill(oShares, AeroLoad{});
	AeroLoad load;
	// The lifts turned against the motion of their part.
	AeroLoad braking;
	const double inverseMass = iFlow.mass > 0.0 ? 1.0 / iFlow.mass : 0.0;
	// Shares of the motion the drags stop and the lifts turn in the step.
	double stopped = 0.0;
	double turned = 0.0;
	for (size_t index = 0; index < iParts.size(); ++index) {
		const auto& part = iParts[index];
		const math::vec3d velocity = iFlow.velocity + (iFlow.angularVelocity ^ part.arm);
		const double speed = velocity.norm();
		if (!(speed > 0.0))
			continue;
		const math::vec3d forward = velocity / speed;
		const double rise = std::clamp(-(forward * part.normal), -1.0, 1.0);
		const auto angle = static_cast<float>(math::degrees(math::asin(rise)));
		const auto mach = static_cast<float>(iFlow.soundSpeed > 0.0 ? speed / iFlow.soundSpeed : 0.0);
		const double pressure = 0.5 * iFlow.density * speed * speed;
		const double drag = pressure * part.area * static_cast<double>(part.surface->getDragCoefficient(angle, mach));
		const double lift = pressure * static_cast<double>(part.surface->liftArea) * part.shown *
							static_cast<double>(part.surface->getLiftCoefficient(angle, mach));
		const math::vec3d across = (part.normal - forward * (forward * part.normal)).normalized();
		const math::vec3d force = across * lift - forward * drag;
		load.force += force;
		load.torque += part.arm ^ force;
		const math::vec3d against = forward * -std::abs(lift);
		braking.force += against;
		braking.torque += part.arm ^ against;
		if (shared)
			oShares[index] = {.force = force, .torque = against};
		const double ease = iFlow.seconds / speed * (inverseMass + part.arm.normSq() * iFlow.inverseInertia);
		stopped += drag * ease;
		turned += std::abs(lift) * ease;
	}
	const double scale = 1.0 / std::max(stopped + turned, 1.0);
	// A lift turns the velocity: kept straight over the step it would also speed it up, which the braking takes back.
	const double turn = turned * scale;
	const double brake = turn * 0.5 * (1.0 + turn);
	// Until here the share of a part holds its force, and its braking in place of its torque.
	for (size_t index = 0; shared && index < iParts.size(); ++index) {
		const math::vec3d force = (oShares[index].force + oShares[index].torque * brake) * scale;
		oShares[index] = {.force = force, .torque = iParts[index].arm ^ force};
	}
	return {.force = (load.force + braking.force * brake) * scale,
			.torque = (load.torque + braking.torque * brake) * scale};
}

}// namespace owl::physics
