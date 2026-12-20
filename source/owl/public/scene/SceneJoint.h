/**
 * @file SceneJoint.h
 * @author Silmaen
 * @date 05/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "core/UUID.h"
#include "math/vectors.h"

#include <array>
#include <cstdint>

namespace owl::scene {

/**
 * @brief
 *  A joint tying the physics body of an entity to another body, or to the world.
 */
struct OWL_API SceneJoint {
	/// What the joint lets the two bodies do.
	enum struct Type : uint8_t {
		Fixed,///< Weld: the bodies move as one.
		Distance,///< The anchors keep their distance (a rod, or a spring with `springFrequency`).
		Hinge,///< The bodies turn around the anchor, along `axis` (around Z for a 2D body).
		Slider,///< The bodies slide along `axis`, without turning.
		SixDof///< Each of the three translations and three rotations is free, limited or locked, with an optional spring. Experimental.
	};
	/// What a six-degree-of-freedom joint does about one translation or rotation.
	enum struct AxisMode : uint8_t {
		Free,///< The axis moves without bound.
		Limited,///< The axis moves between its lower and upper limit, sprung back to rest by the spring.
		Locked///< The axis does not move.
	};
	/// What the motor of a hinge or a slider drives.
	enum struct MotorMode : uint8_t {
		Velocity,///< The joint turns or slides at `motorSpeed`.
		Position///< The joint is held at `motorTarget` by a spring of `motorGain` Hz, within `motorForce`.
	};
	/// What the joint lets the two bodies do.
	Type type = Type::Hinge;
	/// Entity whose body is joined (0: the world).
	core::UUID connected{0};
	/// Joint point, in the frame of the entity.
	math::vec3f anchor{0.f, 0.f, 0.f};
	/// Distance joint: the point on the connected body, in its frame (in the world without one).
	math::vec3f connectedAnchor{0.f, 0.f, 0.f};
	/// Hinge axis or slide direction, in the frame of the entity; a 2D hinge turns around Z.
	math::vec3f axis{0.f, 0.f, 1.f};
	/// Whether the motion is bounded by `lowerLimit` and `upperLimit`.
	bool limited = false;
	/// Smallest angle of a hinge (radians), position of a slider or length of a distance joint.
	float lowerLimit = 0.f;
	/// Largest angle of a hinge (radians), position of a slider or length of a distance joint.
	float upperLimit = 0.f;
	/// Whether a motor drives a hinge or a slider to `motorSpeed`.
	bool motor = false;
	/// Target speed of the motor, radians or units per second.
	float motorSpeed = 0.f;
	/// Largest torque or force of the motor.
	float motorForce = 100.f;
	/// Six-degree-of-freedom joint: mode of the translations along X, Y and Z of the entity's frame.
	std::array<AxisMode, 3> linearMode{AxisMode::Locked, AxisMode::Locked, AxisMode::Locked};
	/// Six-degree-of-freedom joint: mode of the rotations about X (twist), Y and Z (swings) of the entity's frame.
	std::array<AxisMode, 3> angularMode{AxisMode::Locked, AxisMode::Locked, AxisMode::Locked};
	/// Six-degree-of-freedom joint: smallest translation of a limited axis, per axis.
	math::vec3f linearLower{0.f, 0.f, 0.f};
	/// Six-degree-of-freedom joint: largest translation of a limited axis, per axis.
	math::vec3f linearUpper{0.f, 0.f, 0.f};
	/// Six-degree-of-freedom joint: smallest angle of a limited axis, per axis (radians, -pi to pi).
	math::vec3f angularLower{0.f, 0.f, 0.f};
	/// Six-degree-of-freedom joint: largest angle of a limited axis, per axis (radians, -pi to pi).
	math::vec3f angularUpper{0.f, 0.f, 0.f};
	/// Frequency of the spring in Hz, 0 for none: a distance joint's rod, the rest pose of a six-degree-of-freedom joint.
	float springFrequency = 0.f;
	/// Damping ratio of the spring (distance and six-degree-of-freedom joints), 0 to 1.
	float springDamping = 0.f;
	/// Force beyond which the joint breaks, in newtons; 0 for an unbreakable joint.
	float breakForce = 0.f;
	/// Torque beyond which the joint breaks, in newton metres; 0 for an unbreakable joint.
	float breakTorque = 0.f;
	/// What the motor drives: a speed or a position (a servo).
	MotorMode motorMode = MotorMode::Velocity;
	/// Position motor: the angle (radians) or position the joint is held at.
	float motorTarget = 0.f;
	/// Position motor: stiffness of the servo, the frequency in Hz of the spring that pulls the joint to the target.
	float motorGain = 2.f;
	/// Runtime: the joint in the physics world, 0 when not built.
	uint64_t jointId = 0;
};

}// namespace owl::scene
