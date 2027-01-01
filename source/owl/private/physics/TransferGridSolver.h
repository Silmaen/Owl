/**
 * @file TransferGridSolver.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "physics/OrbitPlanning.h"
#include "scene/RailsOrbit.h"

#include <span>

namespace owl::core::task {
class Scheduler;
}// namespace owl::core::task

namespace owl::physics {

/**
 * @brief
 *  Transfers of less than one revolution between two orbits around the same centre, turning the way of the first one.
 * @param[in] iFrom The orbit left.
 * @param[in] iTo The orbit joined.
 * @param[in] iGravitationalParameter Gravitational parameter of the centre.
 * @param[in] iDepartures Departure times, on the rails clock.
 * @param[in] iDurations Times of flight, in seconds.
 * @param[in,out] ioScheduler Scheduler sharing the work; nullptr for the calling thread only.
 * @return The grid.
 */
[[nodiscard]] auto solveTransfers(const scene::RailsOrbit& iFrom, const scene::RailsOrbit& iTo,
								  double iGravitationalParameter, std::span<const double> iDepartures,
								  std::span<const double> iDurations, core::task::Scheduler* ioScheduler)
		-> TransferGrid;

}// namespace owl::physics
