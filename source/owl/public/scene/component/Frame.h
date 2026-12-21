/**
 * @file Frame.h
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "core/Serializer.h"
#include "math/vectors.h"

namespace owl::scene::component {

/**
 * @brief
 *  A reference frame with a double-precision origin of its own: a star system, a galaxy, a ship's interior.
 *
 * At 10<sup>16</sup> m a double steps by 2 m: a position of a system measured from the origin of the universe is too
 * coarse for a mooring or a bullet. The entities of a system carry a `WorldPosition` measured from the frame they belong
 * to (`WorldPosition::frame`), so they keep a double next to the origin of their frame; only the distance between two
 * frames is a big number. The scene has one **active frame** (`Scene::setActiveFrame`, Lua `scene.set_active_frame`):
 * the floating origin and the physics are those of that frame, and the entities of the other frames are placed relative
 * to it, far away, and not simulated. Switching the frame re-expresses every position without touching the stored ones.
 * @ingroup experimental
 */
struct OWL_API Frame {
	/// Whether the frame is there; off places its entities at the origin of the universe.
	bool enabled = true;
	/// Position of the origin of the frame in the universe, in metres, double precision.
	math::vec3d origin{0.0, 0.0, 0.0};
	/// Size of the frame (a star system's radius), in metres: where the editor draws its bound.
	double radius = 1.0e13;

	/**
	 * @brief
	 *  Get the display name for this component.
	 * @return The display name.
	 */
	static auto name() -> const char* { return "Frame"; }

	/**
	 * @brief
	 *  Get the YAML key for this component.
	 * @return The YAML key.
	 */
	static auto key() -> const char* { return "Frame"; }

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
