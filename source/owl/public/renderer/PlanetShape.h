/**
 * @file PlanetShape.h
 * @author Silmaen
 * @date 22/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include "core/Core.h"
#include "core/Macros.h"
#include "math/vectors.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace owl::renderer {

/// Most spheres of the base shape of a planet.
constexpr size_t g_planetMaxShapeSpheres = 8;
/// Directions along a side of a cube face of the radius map of a mesh shape.
constexpr uint32_t g_planetShapeMapResolution = 48;

/**
 * @brief
 *  What the base shape of a planet is: the surface its relief stands on, where its sea lies.
 */
enum struct PlanetShapeKind : uint8_t {
	Sphere,///< A sphere of the planet radius.
	Ellipsoid,///< An ellipsoid, its semi-axes `axes` times the radius.
	Spheres,///< The smooth union of `spheres` (a peanut, a lumpy moon), a signed distance function.
	Mesh///< The outer surface of a mesh, scaled so that its farthest point from its centre of mass is one radius away.
};

/**
 * @brief
 *  One sphere of the base shape of a planet.
 */
struct OWL_API PlanetShapeSphere {
	/// Centre of the sphere, in planet radii.
	math::vec3 centre{0.f, 0.f, 0.f};
	/// Radius of the sphere, in planet radii.
	float radius = 1.f;

	OWL_DIAG_PUSH
	OWL_DIAG_DISABLE_CLANG("-Wfloat-equal")
	/**
	 * @brief
	 *  Field-wise comparison.
	 * @param[in] iOther The sphere to compare with.
	 * @return True when all fields are equal.
	 */
	auto operator==(const PlanetShapeSphere& iOther) const -> bool = default;
	OWL_DIAG_POP
};

/**
 * @brief
 *  Base shape of a planet: a sphere, or a small body whose surface comes from a signed distance function or a mesh.
 *
 * The shape is placed so that its centre of mass (of a uniform density, the noise aside) is the centre of the planet,
 * where its gravity source pulls from. The terrain is a height field along the directions from that centre: the cube
 * sphere is projected onto the outermost surface of the shape along each direction, so a shape must be star-shaped
 * around its centre of mass (every point of its surface seen from there); an overhang of a mesh is filled.
 */
struct OWL_API PlanetShape {
	/// What the shape is.
	PlanetShapeKind kind = PlanetShapeKind::Sphere;
	/// Ellipsoid: the semi-axes along X, Y and Z, in planet radii.
	math::vec3 axes{1.f, 1.f, 1.f};
	/// Spheres: the spheres joined, at most `g_planetMaxShapeSpheres`.
	std::vector<PlanetShapeSphere> spheres{};
	/// Spheres: the width of the smooth joint between two spheres, in planet radii; 0 is a sharp crease.
	float smoothness = 0.2f;
	/// Radial bumps added to the shape (fractal noise), in planet radii; 0 keeps the shape smooth.
	float noiseAmplitude = 0.f;
	/// Cycles of the bumps around the body.
	float noiseFrequency = 3.f;
	/// Mesh: the mesh asset path (written as a `gid:` reference).
	std::string mesh{};

	/**
	 * @brief
	 *  Copy of this shape with every field brought into its accepted range.
	 * @return The clamped shape.
	 */
	[[nodiscard]] auto clamped() const -> PlanetShape;

	/**
	 * @brief
	 *  Whether the shape is the plain sphere of the planet radius.
	 * @return True for a sphere without bumps.
	 */
	[[nodiscard]] auto isSphere() const -> bool;

	/**
	 * @brief
	 *  A bound on the distance from the centre to the shape, in planet radii, before the shape is centred on its mass:
	 *  for framing a view, not for the terrain (`PlanetSurface` measures its own).
	 * @return The bound, at least 1 for a sphere.
	 */
	[[nodiscard]] auto getMaxExtent() const -> float;

	OWL_DIAG_PUSH
	OWL_DIAG_DISABLE_CLANG("-Wfloat-equal")
	/**
	 * @brief
	 *  Field-wise comparison.
	 * @param[in] iOther The shape to compare with.
	 * @return True when all fields are equal.
	 */
	auto operator==(const PlanetShape& iOther) const -> bool = default;
	OWL_DIAG_POP
};

/**
 * @brief
 *  Signed distance from a point to a shape made of spheres, in planet radii: negative inside.
 * @param[in] iShape The shape (its spheres and smoothness are read).
 * @param[in] iPoint The point, in planet radii, in the frame the spheres are given in.
 * @return The distance (a lower bound of it across a smooth joint).
 */
[[nodiscard]] OWL_API auto getPlanetShapeDistance(const PlanetShape& iShape, const math::vec3d& iPoint) -> double;

/**
 * @brief
 *  Centre of mass of a shape of uniform density, in planet radii, in the frame its spheres are given in.
 * @param[in] iShape The shape.
 * @return The centre: the origin for a sphere, an ellipsoid and a mesh (whose radius map is centred already).
 */
[[nodiscard]] OWL_API auto getPlanetShapeCentre(const PlanetShape& iShape) -> math::vec3d;

/**
 * @brief
 *  Distance from the centre of mass to the outermost surface of a shape in a direction, in planet radii, the noise
 *  aside: analytic for a sphere and an ellipsoid, marched along the direction for the spheres.
 * @param[in] iShape The shape (clamped).
 * @param[in] iCentre Its centre of mass (`getPlanetShapeCentre`).
 * @param[in] iDirection Unit direction from the centre of mass.
 * @return The distance; 1 for a mesh (read from its radius map instead).
 */
[[nodiscard]] OWL_API auto getPlanetShapeRadius(const PlanetShape& iShape, const math::vec3d& iCentre,
												const math::vec3d& iDirection) -> double;

/**
 * @brief
 *  Distances from the centre of mass of a mesh to its outermost surface, on a grid of directions of each cube face
 *  (gnomonic: the direction of a point of the cube face), the farthest set to 1.
 */
struct OWL_API PlanetShapeMap {
	/// Directions along a side of a face, 0 for no map.
	uint32_t resolution = 0;
	/// Distances, face by face (+X, -X, +Y, -Y, +Z, -Z), row by row, `6 * resolution²` of them.
	std::vector<float> radii;

	/**
	 * @brief
	 *  Distance in a direction, bilinear between the grid directions of its face.
	 * @param[in] iDirection Direction from the centre, not zero.
	 * @return The distance, 1 without a map.
	 */
	[[nodiscard]] auto sample(const math::vec3d& iDirection) const -> double;

	/**
	 * @brief
	 *  Unit direction of a grid point.
	 * @param[in] iFace The cube face, 0 to 5.
	 * @param[in] iI Column, from 0 to `resolution - 1`.
	 * @param[in] iJ Row, from 0 to `resolution - 1`.
	 * @return The direction.
	 */
	[[nodiscard]] auto getDirection(uint8_t iFace, uint32_t iI, uint32_t iJ) const -> math::vec3d;

	/**
	 * @brief
	 *  Comparison operator.
	 * @param[in] iOther The other map.
	 * @return True when both maps are the same.
	 */
	auto operator==(const PlanetShapeMap& iOther) const -> bool = default;
};

/**
 * @brief
 *  Radius map of a triangle mesh: its centre of mass (of the enclosed volume, the vertex average for an open mesh), the
 *  farthest hit of a ray from there along each grid direction, every distance divided by the largest one; a direction
 *  meeting no triangle takes the average of its face.
 * @param[in] iPositions The vertex positions.
 * @param[in] iIndices Three indices per triangle.
 * @param[in] iResolution Directions along a side of a face.
 * @return The map, empty for a mesh without a triangle.
 */
[[nodiscard]] OWL_API auto buildPlanetShapeMap(std::span<const math::vec3> iPositions,
											   std::span<const uint32_t> iIndices, uint32_t iResolution)
		-> PlanetShapeMap;

}// namespace owl::renderer
