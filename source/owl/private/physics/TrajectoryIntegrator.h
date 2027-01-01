/**
 * @file TrajectoryIntegrator.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "GravityField.h"
#include "core/Core.h"
#include "core/UUID.h"
#include "math/Orbit.h"
#include "math/vectors.h"
#include "physics/OrbitPlanning.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace owl::core::task {
class Scheduler;
}// namespace owl::core::task

namespace owl::scene {
class Scene;
}// namespace owl::scene

namespace owl::physics {

/**
 * @brief
 *  Everything a trajectory prediction reads, copied from the scene at the request: a worker integrates it without the
 *  scene.
 */
struct TrajectorySnapshot {
	/// How a source moves: along an orbit around another source, or straight at its velocity.
	struct Motion {
		/// Index of the source orbited; none for a straight line.
		std::optional<size_t> parent;
		/// Gravitational parameter of the source orbited.
		double gravitationalParameter = 0.0;
		/// Elements of the orbit at the start.
		math::OrbitElements elements;
	};
	/// What is asked.
	TrajectorySettings settings;
	/// The gravity sources at the start.
	std::vector<FieldSource> sources;
	/// Motion of each source.
	std::vector<Motion> motions;
	/// Indices of the sources, those orbited before their orbiters.
	std::vector<size_t> order;
	/// Ground of each source, at the start.
	std::vector<RailsGround> grounds;
	/// The atmospheres at the start.
	std::vector<AirSource> air;
	/// Index of the source each atmosphere moves with; none for a straight line.
	std::vector<std::optional<size_t>> airCarriers;
	/// Index of the source the samples are relative to.
	std::optional<size_t> reference;
	/// The world gravity.
	math::vec3d worldGravity{0.0, 0.0, 0.0};
	/// Gravity factor of the body.
	double gravityScale = 1.0;
	/// The body feels the fields.
	bool fields = true;
	/// A 2D body: the motion stays in its XY plane.
	bool plane = false;
	/// The patched gravity model (`fieldAcceleration`).
	bool patched = false;
	/// Entity of the body, its own field and ground left out.
	core::UUID self{0};
	/// World state at the start.
	math::OrbitState start;
	/// Mass at the start, in kilograms; 0 when unknown: the forces and the drag are then left out.
	double mass = 0.0;
	/// Drag area without `TrajectorySettings::dragByMach`, in square metres.
	double dragArea = 0.0;
	/// Time of the rails clock at the start.
	double startTime = 0.0;
};

/**
 * @brief
 *  Copy the sources, their motions, their grounds and the atmospheres of a scene; what concerns the body is left to the
 *  caller.
 * @param[in] iScene The scene.
 * @param[in] iSources The gathered gravity sources.
 * @param[in] iSettings What is asked.
 * @return The snapshot; none for a duration not above 0 or a reference that is no gravity source.
 */
[[nodiscard]] auto captureTrajectory(const scene::Scene& iScene, std::vector<FieldSource> iSources,
									 const TrajectorySettings& iSettings) -> std::optional<TrajectorySnapshot>;

/**
 * @brief
 *  Integrate a trajectory in double by the Dormand-Prince pair of orders 5 and 4, its step following the error, with
 *  the events read on its dense output.
 * @param[in] iSnapshot What is integrated.
 * @param[in] iCancelled Set from another thread to give up: the result is then incomplete.
 * @return The trajectory.
 */
[[nodiscard]] auto integrateTrajectory(const TrajectorySnapshot& iSnapshot, const std::atomic<bool>& iCancelled)
		-> Trajectory;

/**
 * @brief
 *  The trajectory predictions of a scene, computed on the workers. Destroying it cancels them: a worker in the middle
 *  of one leaves it at its next step, and holds only its own copy of the data.
 */
class TrajectoryQueue final {
public:
	TrajectoryQueue() = default;

	~TrajectoryQueue();

	TrajectoryQueue(const TrajectoryQueue&) = delete;

	TrajectoryQueue(TrajectoryQueue&&) = delete;

	auto operator=(const TrajectoryQueue&) -> TrajectoryQueue& = delete;

	auto operator=(TrajectoryQueue&&) -> TrajectoryQueue& = delete;

	/**
	 * @brief
	 *  Start a prediction.
	 * @param[in] iSnapshot What is integrated.
	 * @param[in,out] ioScheduler The scheduler; nullptr integrates before returning.
	 * @return The id of the request; 0 when too many wait to be read.
	 */
	auto push(TrajectorySnapshot&& iSnapshot, core::task::Scheduler* ioScheduler) -> uint64_t;

	/**
	 * @brief
	 *  Take the result of a request, which is then forgotten.
	 * @param[in] iId The id.
	 * @param[out] oTrajectory The trajectory, written when ready.
	 * @return Where the request stands.
	 */
	auto take(uint64_t iId, Trajectory& oTrajectory) -> TrajectoryStatus;

	/**
	 * @brief
	 *  Give up a request.
	 * @param[in] iId The id.
	 * @return False for an unknown id.
	 */
	auto cancel(uint64_t iId) -> bool;

private:
	/// A prediction, shared with the worker computing it.
	struct Job;
	/// The requests not read yet.
	std::map<uint64_t, shared<Job>> m_jobs;
	/// Id of the next request.
	uint64_t m_nextId = 1;
};

}// namespace owl::physics
