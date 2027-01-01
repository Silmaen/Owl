/**
 * @file AssemblyDrawing.h
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "core/Serializer.h"

namespace owl::scene::component {

/**
 * @brief
 *  How the meshes of an assembly are drawn: on the root of a subtree of parts (a vehicle of hundreds of parts).
 *
 * With `merge`, the static parts of the subtree (the `MeshRenderer`s that do not move relative to the root, opaque, not
 * skinned) are merged into one mesh per material and tint, built again on the workers when the assembly changes (a part
 * added, removed or detached, a mesh, a material, a tint or a visibility changed), and drawn from the root's transform.
 * A part with a body of its own, an `Animator`, or one that moved relative to the root once (a joint, a servo, a
 * script) is drawn on its own, with everything under it. Each merged vertex carries the id of its part: picking
 * selects the part, and its outline is drawn from the part alone.
 *
 * With `impostor` too, an assembly smaller on screen than `renderer::QualitySettings::impostorScreenSize` is drawn as
 * one card: its merge is captured from 24 directions into an atlas shared by the identical assemblies, and the card of
 * the nearest direction is drawn in place of the whole subtree, one draw for every assembly of the atlas.
 *
 * With a `flexibility`, the drawing bends in Play under the loads through the links of the assembly
 * (`physics::PhysicCommand::readLoads`), merged or not: each link turns its part by the torque through it, divided by
 * the cube of its thickness, and the turns add up from the root to the tips. The body, its colliders and the transforms
 * stay straight.
 */
struct OWL_API AssemblyDrawing {
	/// Merge the static parts of the subtree into one draw per material.
	bool merge = true;
	/// Beyond `renderer::QualitySettings::impostorScreenSize`, draw the merge as a card captured from a few directions.
	bool impostor = false;
	/// Degrees a link one metre thick turns under a torque of 1 kN m, in the drawing alone; 0 for a rigid drawing.
	float flexibility = 0.f;
	/// Most a part turns from the root when the drawing bends, in degrees (0 to 90).
	float maxBend = 10.f;

	/**
	 * @brief
	 *  Get the display name for this component.
	 * @return The display name.
	 */
	static auto name() -> const char* { return "Assembly Drawing"; }

	/**
	 * @brief
	 *  Get the YAML key for this component.
	 * @return The YAML key.
	 */
	static auto key() -> const char* { return "AssemblyDrawing"; }

	/**
	 * @brief
	 *  Write this component to a YAML context; the bending only where it differs from its default.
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
