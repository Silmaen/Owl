/**
 * @file PhysicsSteps.h
 * @author Silmaen
 * @date 23/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"

#include <functional>
#include <string>
#include <vector>

namespace owl::scene {

class Scene;

/// A step run at every fixed tick of a playing scene: the scene and the tick duration in seconds.
using PhysicsStepFunction = std::function<void(Scene& ioScene, double iDeltaSeconds)>;

/**
 * @brief
 *  Steps a game or a native plugin runs on the transforms of a playing scene at every fixed tick, after the physics of
 *  the engine (the `owl.physics_steps` system of the `Physics` phase), in registration order.
 *
 * A step runs its own simulation (orbits, vehicles, a solver of the game) beside or instead of Jolt: it reads and
 * writes the transforms and the components of the scene, never creates nor destroys an entity, nor adds or removes a step.
 */
class OWL_API PhysicsSteps final {
public:
	PhysicsSteps() = delete;

	~PhysicsSteps() = delete;

	PhysicsSteps(const PhysicsSteps&) = delete;

	PhysicsSteps(PhysicsSteps&&) = delete;

	auto operator=(const PhysicsSteps&) -> PhysicsSteps& = delete;

	auto operator=(PhysicsSteps&&) -> PhysicsSteps& = delete;

	/**
	 * @brief
	 *  Add a step, or replace the function of the step of that name.
	 * @param[in] iName Unique name of the step (`demo.native/spin`).
	 * @param[in] iStep The step.
	 * @return False (and nothing added) for an empty name or function.
	 */
	static auto add(const std::string& iName, PhysicsStepFunction iStep) -> bool;

	/**
	 * @brief
	 *  Remove a step.
	 * @param[in] iName Its name.
	 * @return False when no step has that name.
	 */
	static auto remove(const std::string& iName) -> bool;

	/**
	 * @brief
	 *  Whether a step of that name runs.
	 * @param[in] iName The name.
	 * @return True when it does.
	 */
	[[nodiscard]] static auto has(const std::string& iName) -> bool;

	/**
	 * @brief
	 *  Names of the steps, in run order.
	 * @return The names.
	 */
	[[nodiscard]] static auto getNames() -> std::vector<std::string>;

	/**
	 * @brief
	 *  Run every step once on a scene.
	 * @param[in,out] ioScene The scene.
	 * @param[in] iDeltaSeconds Duration of the tick.
	 */
	static void run(Scene& ioScene, double iDeltaSeconds);

	/**
	 * @brief
	 *  Remove every step.
	 */
	static void clear();
};

}// namespace owl::scene
