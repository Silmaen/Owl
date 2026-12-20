/**
 * @file RailsOrbit.h
 * @author Silmaen
 * @date 20/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "core/UUID.h"
#include "math/Orbit.h"

namespace owl::scene {

/**
 * @brief
 *  An orbit without a body: a craft far from the player kept as elements around a reference entity and carried
 *  along its arc by the clock of the scene alone (`PhysicCommand::setRailsOrbit`).
 *
 * The elements hold at `epoch`, a time of the rails clock of the scene (`Scene::getRailsTime()`); the state at any
 * other time is the closed-form arc, so a time warp costs nothing and an orbit does not drift. The records are saved
 * with the scene.
 * @ingroup experimental
 */
struct OWL_API RailsOrbit {
	/// Entity orbited, with an enabled `GravitySource` that gives the gravitational parameter (0: none).
	core::UUID reference{0};
	/// The elements at `epoch`, in the Y-up frame (`math::OrbitFrame`), angles in radians.
	math::OrbitElements elements;
	/// Time of the rails clock the elements hold at, in seconds.
	double epoch = 0.0;
};

}// namespace owl::scene
