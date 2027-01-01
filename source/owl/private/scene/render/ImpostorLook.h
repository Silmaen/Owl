/**
 * @file ImpostorLook.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "math/matrices.h"
#include "math/vectors.h"

#include <cstdint>
#include <span>
#include <vector>

namespace owl::scene::render {

/**
 * @brief
 *  Get how much a part shows: half the area of its bounding box once placed, whatever its orientation.
 * @param[in] iMin Lowest corner of the box, in the frame of the mesh.
 * @param[in] iMax Highest corner of the box, in the frame of the mesh.
 * @param[in] iTransform Transform from the frame of the mesh to that of the assembly.
 * @return The area, in square units of the assembly.
 */
[[nodiscard]] OWL_API auto boundingArea(const math::vec3& iMin, const math::vec3& iMax, const math::mat4& iTransform)
		-> float;

/**
 * @brief
 *  Look of the card of an assembly drawn as an impostor: the mean of the looks of its parts, weighed by their areas.
 *
 * The glow is averaged by the light it gives, which grows as its square in `applyPartLook` of
 * `common/mesh_surface.slangh`: the card is as bright as the parts it stands for. The mean is kept until a look
 * changes.
 */
class OWL_API ImpostorLook final {
public:
	/**
	 * @brief
	 *  Set the parts of the assembly; the next `update` computes the mean again.
	 * @param[in] iAreas Area each part shows (`boundingArea`).
	 */
	void setAreas(std::vector<float> iAreas);

	/**
	 * @brief
	 *  Compute the mean when a look differs from those of the last call.
	 * @param[in] iLooks Look of each part (`renderer::packPartLook`), in the order of the areas.
	 * @return True when the mean was computed.
	 */
	auto update(std::span<const uint32_t> iLooks) -> bool;

	/**
	 * @brief
	 *  Get the mean of the last `update`.
	 * @return The look (`renderer::packPartLook`), 0 for none.
	 */
	[[nodiscard]] auto getLook() const -> uint32_t { return m_look; }

private:
	/// Area each part shows.
	std::vector<float> m_areas;
	/// Looks the mean was computed from, empty before the first one.
	std::vector<uint32_t> m_looks;
	/// The mean.
	uint32_t m_look = 0;
};

}// namespace owl::scene::render
