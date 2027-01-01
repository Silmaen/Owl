/**
 * @file OrbitPlanning.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/UUID.h"
#include "math/Orbit.h"
#include "math/vectors.h"

#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace owl::physics {

/**
 * @brief
 *  A burn of a predicted trajectory: an engine on between two times of the rails clock
 *  (`scene::Scene::getRailsTime()`).
 */
struct TrajectoryThrust {
	/// Axes the direction of a burn is given in.
	enum struct Frame : uint8_t {
		Orbit,///< Turning with the orbit: along the velocity, along the normal of the orbit, away from the centre.
		Inertial,///< The world axes.
	};
	/// Time of the rails clock the engine starts at, in seconds.
	double start = 0.0;
	/// Time of the rails clock the engine stops at, in seconds.
	double end = 0.0;
	/// Direction of the push, normalised when read; the default pushes along the velocity.
	math::vec3d direction{1.0, 0.0, 0.0};
	/// Axes of the direction; `Orbit` is relative to the source whose sphere of influence holds the body.
	Frame frame = Frame::Orbit;
	/// Acceleration, in world units per second squared, whatever the mass.
	double acceleration = 0.0;
	/// Force, in newtons, divided by the mass of the moment; added to the acceleration.
	double force = 0.0;
	/// Mass burnt, in kilograms per second.
	double massFlow = 0.0;
};

/**
 * @brief
 *  What `PhysicCommand::requestTrajectory` predicts.
 */
struct TrajectorySettings {
	/// Duration predicted, in seconds.
	double duration = 3600.0;
	/// Number of positions given back, at regular times from the start to the end, 2 to `maxSamples`.
	uint32_t samples = 256;
	/**
	 * Error accepted per step of the integration, as a share of the distance to the orbited source and of the speed;
	 * kept between 1e-13 and 1e-3.
	 */
	double tolerance = 1e-9;
	/// World position and velocity at the start; none for those of the entity.
	std::optional<math::OrbitState> start{};// NOLINT(readability-redundant-member-init): designated inits omit it
	/// Mass at the start, in kilograms; 0 for the one of the body of the entity.
	double mass = 0.0;
	/// Drag area (drag coefficient times area), in square metres; none for the one of the body of the entity.
	std::optional<double> dragArea{};// NOLINT(readability-redundant-member-init): designated inits omit it
	/// Drag area by Mach number (Mach, area), linear in between and constant outside; replaces `dragArea`.
	std::vector<std::pair<double, double>>
			dragByMach{};// NOLINT(readability-redundant-member-init): designated inits omit it
	/// The burns; those on at the same time add up.
	std::vector<TrajectoryThrust> thrusts{};// NOLINT(readability-redundant-member-init): designated inits omit it
	/// Gravity source the samples are given relative to, where it is at their time; 0 for world coordinates.
	core::UUID reference{0};

	/// Highest accepted `samples`.
	static constexpr uint32_t maxSamples = 65536;
};

/**
 * @brief
 *  One instant of a predicted trajectory.
 */
struct TrajectorySample {
	/// Time of the rails clock, in seconds.
	double time = 0.0;
	/// Position and velocity, in world coordinates or relative to `TrajectorySettings::reference`.
	math::OrbitState state;
	/// Mass left, in kilograms; 0 when unknown.
	double mass = 0.0;
};

/**
 * @brief
 *  Something met along a predicted trajectory.
 */
struct TrajectoryEvent {
	/// What is met.
	enum struct Type : uint8_t {
		Periapsis,///< Closest point to the orbited source.
		Apoapsis,///< Farthest point from the orbited source.
		EnterInfluence,///< Into the sphere of influence of a source.
		LeaveInfluence,///< Out of the sphere of influence of a source.
		EnterAir,///< Under the top of an `Atmosphere`.
		LeaveAir,///< Over the top of an `Atmosphere`.
		GroundHit,///< The ground of a source: the trajectory ends there.
	};
	/// What is met.
	Type type = Type::Periapsis;
	/// Time of the rails clock, in seconds.
	double time = 0.0;
	/// Entity of the source, or of the atmosphere.
	core::UUID body{0};
	/// Position and velocity relative to that entity.
	math::OrbitState state;
};

/**
 * @brief
 *  A predicted trajectory.
 */
struct Trajectory {
	/// Instants at regular times; the last one is the end, earlier than asked after a `GroundHit`.
	std::vector<TrajectorySample> samples;
	/// What is met, in the order of time (the first 4096).
	std::vector<TrajectoryEvent> events;
	/// The prediction went to its end or to the ground; false when its steps ran out before.
	bool complete = false;
};

/**
 * @brief
 *  Where a request of `PhysicCommand::requestTrajectory` stands.
 */
enum struct TrajectoryStatus : uint8_t {
	Unknown,///< No such request: refused, cancelled, already read, or of a physical world destroyed since.
	Pending,///< Computed on a worker.
	Ready,///< The trajectory is given, the request forgotten.
};

/**
 * @brief
 *  Transfers between two orbits for every departure time and duration (`PhysicCommand::solveTransferGrid`).
 *
 * The entry of a departure and a duration is at `departure * durations + duration`.
 */
struct TransferGrid {
	/// Change of speed leaving the first orbit, in world units per second; 0 without a transfer.
	std::vector<double> departureSpeed;
	/// Change of speed joining the second orbit, in world units per second; 0 without a transfer.
	std::vector<double> arrivalSpeed;
	/// 1 when a transfer exists, else 0.
	std::vector<uint8_t> valid;
};

}// namespace owl::physics
