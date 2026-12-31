/**
 * @file Polyline.h
 * @author Silmaen
 * @date 13/12/2026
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
 *  A line through points, drawn in the world: a path, a route, a range ring, a measured distance.
 *
 * The points are positions in double precision, in the world (`Space::World`, the transform of the entity ignored) or
 * relative to the entity (`Space::Local`). The 3D layer draws the line as a ribbon facing the camera, its points made
 * relative to the camera in double precision first, so a line thousands of kilometres long keeps its shape with the
 * floating origin; a 2D layer draws it one pixel wide. Scripts rewrite the points each frame (`polyline.set_point`)
 * without allocating once the line has reached its length.
 */
struct OWL_API Polyline {
	/// What the points are relative to.
	enum struct Space : uint8_t {
		World,///< Positions in the world, in double precision; the transform of the entity is ignored.
		Local,///< Positions relative to the entity: the line follows it.
	};
	/// Most points of a line.
	static constexpr uint32_t g_maxPoints = 65536;
	/// Whether the line is drawn.
	bool enabled = true;
	/// The points of the line, in `space`.
	std::vector<math::vec3d> points;
	/// What the points are relative to.
	Space space = Space::World;
	/// Whether the last point joins the first one.
	bool closed = false;
	/// Colour of the line, sRGB as authored, alpha in `w`.
	math::vec4 color{1.f, 1.f, 1.f, 1.f};
	/// Width of the line: world units, or pixels when `screenWidth` is set.
	float width = 0.1f;
	/// Whether `width` is in pixels: the line keeps its width on screen whatever its distance.
	bool screenWidth = false;
	/// Length of a dash, in the unit of `width`; 0 draws a solid line.
	float dashLength = 0.f;
	/// Length of the gap between two dashes, in the unit of `width`.
	float gapLength = 4.f;
	/// Luminance added to the colour, in nits: the bloom makes the line glow.
	float emissive = 0.f;

	/**
	 * @brief
	 *  Get the display name for this component.
	 * @return The display name.
	 */
	static auto name() -> const char* { return "Polyline"; }

	/**
	 * @brief
	 *  Get the YAML key for this component.
	 * @return The YAML key.
	 */
	static auto key() -> const char* { return "Polyline"; }

	/**
	 * @brief
	 *  Number of segments the line draws: one less than the points, one more when it is closed (none below two points).
	 * @return The segment count.
	 */
	[[nodiscard]] auto segmentCount() const -> uint32_t;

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
