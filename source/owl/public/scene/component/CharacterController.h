/**
 * @file CharacterController.h
 * @author Silmaen
 * @date 20/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "core/Serializer.h"
#include "core/UUID.h"
#include "math/vectors.h"

#include <cstdint>

namespace owl::scene::component {

/**
 * @brief
 *  Walks the entity on the colliders of the physics world as a character: a capsule that stands on the floor, climbs
 *  steps, slides down slopes that are too steep and jumps.
 *
 * In Play the physics world builds a kinematic character (Jolt `CharacterVirtual`) at the entity, which needs no
 * `PhysicBody`: the entity position is the centre of the capsule. Its up is the opposite of the gravity at its
 * position (the world gravity plus the `GravitySource` fields, `PhysicCommand::getGravityAt`), so the character stands
 * on the surface of a planet as well. The inputs are set by scripts or the game: `m_moveInput` (right, forward)
 * walks at `walkSpeed` along the facing of the entity projected on the ground, `m_jump` jumps when grounded
 * (Lua `entity.set_character_input`). The entity is placed at the end of each physics step; the walk does not turn it.
 */
struct OWL_API CharacterController {
	/// Whether the controller walks the entity; off leaves it where it is.
	bool enabled = true;
	/// Radius of the capsule, in world units.
	float radius = 0.4f;
	/// Total height of the capsule, in world units.
	float height = 1.8f;
	/// Steepest slope the character stands on, in degrees; steeper ones make it slide.
	float maxSlope = 50.f;
	/// Highest step climbed without jumping, in world units; 0 for none.
	float stepHeight = 0.4f;
	/// Walking speed, in world units per second.
	float walkSpeed = 4.f;
	/// Upward speed of a jump, in world units per second; 0 for no jump.
	float jumpSpeed = 5.f;
	/// Mass of the character, in kilograms: what it pushes on the dynamic bodies it stands on.
	float mass = 70.f;
	/// Share of the gravity the character feels: 0 for none.
	float gravityScale = 1.f;
	/// Floats instead of walking (an EVA): its velocity carries on, changed by the gravity, `m_thrust` and impulses;
	/// its up stays as it is, it still collides.
	bool freeFloat = false;

	/// Runtime: walk command for the next steps, right and forward, from -1 to 1 each.
	math::vec2f m_moveInput{0.f, 0.f};
	/// Runtime: jump requested, cleared when the character leaves the ground.
	bool m_jump = false;
	/// Runtime: velocity of the character in world space, in world units per second.
	math::vec3f m_velocity{0.f, 0.f, 0.f};
	/// Runtime: up of the character in world space: the opposite of the gravity, the world up without gravity.
	math::vec3f m_up{0.f, 1.f, 0.f};
	/// Runtime: whether the character stands on the ground.
	bool m_grounded = false;
	/// Runtime: acceleration a jetpack gives the character in world space while it floats, in units per second squared.
	math::vec3f m_thrust{0.f, 0.f, 0.f};
	/// Runtime: change of velocity applied at the next step, in world units per second.
	math::vec3f m_impulse{0.f, 0.f, 0.f};
	/// Runtime: velocity set at the next step in place of the current one, when `m_setVelocity`.
	math::vec3f m_newVelocity{0.f, 0.f, 0.f};
	/// Runtime: whether `m_newVelocity` replaces the velocity at the next step.
	bool m_setVelocity = false;
	/// Runtime: entity the character holds on to (a ladder, a hull), 0 for none.
	core::UUID m_grab{0};
	/// Runtime: point held, in the frame of `m_grab`.
	math::vec3f m_grabPoint{0.f, 0.f, 0.f};
	/// Runtime: id of the character in the physics world, 0 when there is none.
	uint64_t m_characterId = 0;

	/**
	 * @brief
	 *  Get the display name for this component.
	 * @return The display name.
	 */
	static auto name() -> const char* { return "Character Controller"; }

	/**
	 * @brief
	 *  Get the YAML key for this component.
	 * @return The YAML key.
	 */
	static auto key() -> const char* { return "CharacterController"; }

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
