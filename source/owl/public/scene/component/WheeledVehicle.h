/**
 * @file WheeledVehicle.h
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "core/Serializer.h"
#include "math/vectors.h"

#include <cstdint>
#include <vector>

namespace owl::scene::component {

/**
 * @brief
 *  Wheels and landing gear on the dynamic 3D `PhysicBody` of the entity: sprung suspensions, tyres with grip, an
 *  engine, steering and brakes.
 *
 * In Play the physics world builds the wheels on the body when it exists. Each wheel casts a ray along the down of the
 * vehicle (the opposite of `up`, in the frame of the entity) from its attachment point: its spring and tyre push the
 * body wherever the ground is. The gravity of the body is the world gravity plus the `GravitySource` fields at its
 * position, so `up` is what stays above the wheels on a planet as well. Landing gear is wheels that are not driven,
 * on a body of any shape. The controls (`throttle`, `steering`, `brake`) are set by scripts or the game
 * (`physics.set_vehicle_input`); the runtime fields of the wheels are read back each step.
 */
struct OWL_API WheeledVehicle {
	/**
	 * @brief
	 *  One wheel: a suspension and a tyre.
	 */
	struct OWL_API Wheel {
		/// Top of the suspension, in the frame of the entity.
		math::vec3f attachment{0.f, 0.f, 0.f};
		/// Radius of the wheel.
		float radius = 0.35f;
		/// Width of the wheel.
		float width = 0.2f;
		/// Length of the suspension fully extended, from the attachment point.
		float suspensionLength = 0.4f;
		/// How far the suspension compresses from its full length before it hits its stop.
		float suspensionTravel = 0.3f;
		/// Frequency of the suspension spring, in Hz: the higher, the stiffer.
		float suspensionFrequency = 1.5f;
		/// Damping ratio of the suspension spring, 0 to 1.
		float suspensionDamping = 0.5f;
		/// Whether the steering turns the wheel.
		bool steerable = false;
		/// Whether the engine turns the wheel.
		bool driven = false;
		/// Whether the brake slows the wheel.
		bool braked = true;
		/// Whether the wheel is there: off, it is retracted or lost with its part, and the vehicle rolls on the others.
		bool enabled = true;
		/// Grip of the tyre, multiplying its friction (1 for a road tyre, less on ice, more on a tacky surface).
		float friction = 1.f;
		/// Share of the brake torque the wheel takes now, 0 to 1: differential braking.
		float brakeShare = 1.f;
		/// Share of the steering angle the wheel takes now, -1 to 1: a nose wheel steered alone, a rear wheel turned
		/// the other way.
		float steerShare = 1.f;

		/// Runtime: the wheel touches the ground.
		bool m_contact = false;
		/// Runtime: length of the suspension from the attachment point.
		float m_suspensionLength = 0.f;
		/// Runtime: steering angle, in radians.
		float m_steerAngle = 0.f;
		/// Runtime: angle of the wheel about its axle, in radians.
		float m_spinAngle = 0.f;
		/// Runtime: speed about the axle in radians per second, positive when the vehicle moves forward.
		float m_spinSpeed = 0.f;
		/// Runtime: where the wheel touches the ground, in the world.
		math::vec3f m_contactPoint{0.f, 0.f, 0.f};
	};

	/// Up of the vehicle, in the frame of the entity: the suspensions push along it.
	math::vec3f up{0.f, 1.f, 0.f};
	/// Forward of the vehicle, in the frame of the entity.
	math::vec3f forward{0.f, 0.f, -1.f};
	/// The wheels.
	std::vector<Wheel> wheels;
	/// Largest torque of the engine, in newton metres; a gearbox multiplies it for the driven wheels.
	float engineTorque = 500.f;
	/// Largest braking torque of each braked wheel, in newton metres.
	float brakeTorque = 1500.f;
	/// Largest steering angle of the steerable wheels, in degrees.
	float maxSteerAngle = 30.f;

	/// Runtime: index in `wheels` of each wheel the vehicle was built with (the enabled ones), in order.
	std::vector<uint32_t> m_built;
	/// Runtime: pedal, -1 (reverse) to 1 (forward).
	float throttle = 0.f;
	/// Runtime: steering, -1 (left) to 1 (right).
	float steering = 0.f;
	/// Runtime: brake pedal, 0 to 1.
	float brake = 0.f;
	/// Runtime: speed along `forward`, in world units per second.
	float m_speed = 0.f;
	/// Runtime: the vehicle in the physics world, 0 when not built.
	uint64_t vehicleId = 0;

	/**
	 * @brief
	 *  Get the display name for this component.
	 * @return The display name.
	 */
	static auto name() -> const char* { return "Wheeled Vehicle"; }

	/**
	 * @brief
	 *  Get the YAML key for this component.
	 * @return The YAML key.
	 */
	static auto key() -> const char* { return "WheeledVehicle"; }

	/**
	 * @brief
	 *  Write this component to a YAML context.
	 * @param[in] iOut The YAML context.
	 */
	void serialize(const core::Serializer& iOut) const;

	/**
	 * @brief
	 *  Read this component from a YAML node.
	 * @param[in] iNode The YAML node to read.
	 */
	void deserialize(const core::Serializer& iNode);
};

}// namespace owl::scene::component
