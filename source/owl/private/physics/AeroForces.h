/**
 * @file AeroForces.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "math/vectors.h"
#include "scene/component/AeroSurface.h"

#include <cstddef>
#include <span>

namespace owl::physics {

/**
 * @brief
 *  The air around a body, at its centre of mass.
 */
struct BodyAir {
	/// Index of the atmosphere in the gathered ones.
	size_t source = 0;
	/// Altitude over its surface, in metres.
	double altitude = 0.0;
	/// Density, in kilograms per cubic metre.
	double density = 0.0;
	/// Velocity of the body relative to the air, in metres per second.
	math::vec3d velocity{0.0, 0.0, 0.0};
};

/**
 * @brief
 *  A part of an assembly the air pushes, in world axes.
 */
struct AeroPart {
	/// The coefficients.
	const scene::component::AeroSurface* surface = nullptr;
	/// Centre of pressure, from the centre of mass of the assembly.
	math::vec3d arm{0.0, 0.0, 0.0};
	/// Up side of the surface, a unit vector.
	math::vec3d normal{0.0, 1.0, 0.0};
	/// Area shown to the wind, in square metres.
	double area = 0.0;
	/// Share of the part that is not hidden from the wind, 0 to 1.
	double shown = 1.0;
};

/**
 * @brief
 *  The air around an assembly and how the assembly moves in it.
 */
struct AeroFlow {
	/// Velocity of the centre of mass relative to the air, in metres per second.
	math::vec3d velocity{0.0, 0.0, 0.0};
	/// Angular velocity of the assembly, in radians per second.
	math::vec3d angularVelocity{0.0, 0.0, 0.0};
	/// Density of the air, in kilograms per cubic metre.
	double density = 0.0;
	/// Speed of sound, in metres per second; 0 reads every curve at Mach 0.
	double soundSpeed = 0.0;
	/// Mass of the assembly, in kilograms.
	double mass = 0.0;
	/// Largest component of its inverse inertia, in 1/(kg m2).
	double inverseInertia = 0.0;
	/// Length of the step, in seconds.
	double seconds = 0.0;
};

/**
 * @brief
 *  A force at the centre of mass of an assembly and a torque about it.
 */
struct AeroLoad {
	/// The force, in newtons.
	math::vec3d force{0.0, 0.0, 0.0};
	/// The torque, in newton metres.
	math::vec3d torque{0.0, 0.0, 0.0};
};

/**
 * @brief
 *  Sum of the forces of the air on the parts of an assembly, each at its centre of pressure with the velocity there.
 *
 * The sum is scaled down when it would do more in the step than stop or turn the whole motion of the assembly, and the
 * lifts never speed it up, so that a light craft in a dense air stays stable.
 * @param[in] iParts The parts, summed in order.
 * @param[in] iFlow The air and the motion.
 * @param[out] oShares What each part gives to the load, in the order of the parts; empty to leave them out.
 * @return The load.
 */
[[nodiscard]] OWL_API auto sumAeroForces(std::span<const AeroPart> iParts, const AeroFlow& iFlow,
										 std::span<AeroLoad> oShares = {}) -> AeroLoad;

}// namespace owl::physics
