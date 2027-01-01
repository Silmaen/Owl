/**
 * @file TransferGridSolver.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "TransferGridSolver.h"

#include "core/task/Scheduler.h"
#include "debug/Profiler.h"
#include "math/lambert.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace owl::physics {

namespace {

// Fewest transfers worth a chunk on a worker.
constexpr size_t g_MinTransferChunk = 16;

}// namespace

auto solveTransfers(const scene::RailsOrbit& iFrom, const scene::RailsOrbit& iTo, const double iGravitationalParameter,
					const std::span<const double> iDepartures, const std::span<const double> iDurations,
					core::task::Scheduler* ioScheduler) -> TransferGrid {
	OWL_PROFILE_FUNCTION()

	const double mu = iGravitationalParameter;
	const size_t columns = iDurations.size();
	const size_t count = iDepartures.size() * columns;
	TransferGrid grid{.departureSpeed = std::vector<double>(count, 0.0),
					  .arrivalSpeed = std::vector<double>(count, 0.0),
					  .valid = std::vector<uint8_t>(count, 0)};
	std::vector<math::OrbitState> starts;
	starts.reserve(iDepartures.size());
	for (const double departure: iDepartures)
		starts.push_back(math::toOrbitState(iFrom.getElementsAt(mu, departure), mu));
	const auto solve = [&](const size_t iBegin, const size_t iEnd) -> void {
		for (size_t index = iBegin; index < iEnd; ++index) {
			const auto& start = starts[index / columns];
			const double duration = iDurations[index % columns];
			const auto goal = math::toOrbitState(iTo.getElementsAt(mu, iDepartures[index / columns] + duration), mu);
			const math::vec3d momentum = start.position ^ start.velocity;
			const bool longWay = (start.position ^ goal.position) * momentum < 0.0;
			const auto arc = math::findLambertArc(start.position, goal.position, duration, mu, longWay);
			if (!arc)
				continue;
			grid.departureSpeed[index] = (arc->departureVelocity - start.velocity).norm();
			grid.arrivalSpeed[index] = (goal.velocity - arc->arrivalVelocity).norm();
			grid.valid[index] = 1;
		}
	};
	if (ioScheduler != nullptr)
		ioScheduler->parallelFor(count, g_MinTransferChunk, solve);
	else
		solve(0, count);
	return grid;
}

}// namespace owl::physics
