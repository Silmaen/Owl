/**
 * @file PlanetCollision.h
 * @author Silmaen
 * @date 13/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include "core/Core.h"
#include "math/vectors.h"
#include "renderer/PlanetScatter.h"
#include "renderer/PlanetTerrain.h"
#include "scene/component/Planet.h"

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace owl::physics {

/**
 * @brief
 *  One collider patch of a planet: a cell of a regular grid laid on each cube face, the same for every run and every
 *  camera.
 */
struct OWL_API PlanetPatchKey {
	/// Cube face, 0 to 5: +X, -X, +Y, -Y, +Z, -Z.
	uint8_t face = 0;
	/// Column of the patch on its face.
	uint32_t x = 0;
	/// Row of the patch on its face.
	uint32_t y = 0;

	/**
	 * @brief
	 *  The key packed into one integer (3 bits of face, 30 of each coordinate).
	 * @return The packed key.
	 */
	[[nodiscard]] auto packed() const -> uint64_t;

	/**
	 * @brief
	 *  Order of the keys: by face, then column, then row.
	 * @return The order.
	 */
	auto operator<=>(const PlanetPatchKey&) const = default;
};

/// Most patches along a side of a cube face.
constexpr uint32_t g_planetMaxPatchesPerFace = uint32_t{1} << 30u;

/**
 * @brief
 *  Patches along a side of a cube face, for patches of about `iPatchSize` on the ground.
 * @param[in] iRadius Radius of the planet, in metres.
 * @param[in] iPatchSize Side of a patch, in metres.
 * @return The count, at least 1.
 */
[[nodiscard]] OWL_API auto getPlanetPatchCount(double iRadius, float iPatchSize) -> uint32_t;

/**
 * @brief
 *  The patch holding a direction.
 * @param[in] iDirection Direction from the centre, in the planet frame.
 * @param[in] iCount Patches along a side of a cube face.
 * @return The patch.
 */
[[nodiscard]] OWL_API auto findPlanetPatch(const math::vec3d& iDirection, uint32_t iCount) -> PlanetPatchKey;

/**
 * @brief
 *  The patches a body needs: those of the ground within `iReach` of a point, when the point is within `iReach` of the
 *  ground; none higher up.
 * @param[in] iSurface The surface of the planet.
 * @param[in] iCollision The collision settings.
 * @param[in] iPosition The point (the centre of the body's bounds), relative to the centre in the planet frame.
 * @param[in] iReach Radius of the body's bounds plus its motion over a step, in metres.
 * @param[in,out] ioKeys The patches, appended (possibly twice).
 */
OWL_API void selectPlanetPatches(const renderer::PlanetSurface& iSurface,
								 const scene::component::PlanetCollision& iCollision, const math::vec3d& iPosition,
								 double iReach, std::vector<PlanetPatchKey>& ioKeys);

/**
 * @brief
 *  The triangles of a collider patch: `(resolution + 1)²` ground points, relative to the patch centre.
 */
struct OWL_API PlanetPatchMesh {
	/// The patch.
	PlanetPatchKey key;
	/// Ground point at the middle of the patch, relative to the centre of the planet, in the planet frame.
	math::vec3d centre{0.0, 0.0, 0.0};
	/// Ground points relative to `centre`.
	std::vector<math::vec3f> vertices;
	/// Triangles, three indices into `vertices` each, counter-clockwise seen from above.
	std::vector<uint32_t> indices;
};

/**
 * @brief
 *  Build the triangles of a patch from the height function, in double precision around the patch centre.
 * @param[in] iSurface The surface of the planet.
 * @param[in] iCollision The collision settings.
 * @param[in] iKey The patch.
 * @return The mesh.
 */
[[nodiscard]] OWL_API auto buildPlanetPatch(const renderer::PlanetSurface& iSurface,
											const scene::component::PlanetCollision& iCollision,
											const PlanetPatchKey& iKey) -> PlanetPatchMesh;

/**
 * @brief
 *  The four ground corners of a patch (to outline it), counter-clockwise seen from above.
 * @param[in] iSurface The surface of the planet.
 * @param[in] iCollision The collision settings.
 * @param[in] iKey The patch.
 * @return The corners, relative to the centre in the planet frame.
 */
[[nodiscard]] OWL_API auto getPlanetPatchCorners(const renderer::PlanetSurface& iSurface,
												 const scene::component::PlanetCollision& iCollision,
												 const PlanetPatchKey& iKey) -> std::array<math::vec3d, 4>;

/**
 * @brief
 *  Where a ray meets the ground of a planet.
 */
struct OWL_API PlanetRayHit {
	/// Distance along the ray.
	double distance = 0.0;
	/// The ground point, in the planet frame.
	math::vec3d point{0.0, 0.0, 0.0};
	/// Unit normal of the ground, in the planet frame.
	math::vec3d normal{0.0, 1.0, 0.0};
};

/**
 * @brief
 *  The first ground point a ray meets, marched through the shell of the relief in steps of a patch cell, then refined
 *  by bisection. A ray starting under the ground meets nothing.
 * @param[in] iSurface The surface of the planet.
 * @param[in] iCollision The collision settings (the marching step).
 * @param[in] iOrigin Start of the ray, relative to the centre in the planet frame.
 * @param[in] iDirection Unit direction, in the planet frame.
 * @param[in] iDistance Length of the ray.
 * @return The hit, none when the ray meets no ground.
 */
[[nodiscard]] OWL_API auto castRayOnPlanet(const renderer::PlanetSurface& iSurface,
										   const scene::component::PlanetCollision& iCollision,
										   const math::vec3d& iOrigin, const math::vec3d& iDirection, double iDistance)
		-> std::optional<PlanetRayHit>;

/**
 * @brief
 *  A surface object that collides, in the patch that holds it.
 */
struct OWL_API PlanetPatchObject {
	/// Index of its scatter rule in the settings of the planet.
	size_t rule = 0;
	/// The object, in the planet frame.
	renderer::PlanetScatterPoint point;
};

/**
 * @brief
 *  The objects of the colliding scatter rules (`collide`, from `collideScale`) standing in a patch: each object
 *  belongs to the one patch its direction falls in, from the same cells and seed as the drawing.
 * @param[in] iSurface The surface of the planet.
 * @param[in] iCollision The collision settings of the planet.
 * @param[in] iKey The patch.
 * @return The objects.
 */
[[nodiscard]] OWL_API auto findPlanetPatchObjects(const renderer::PlanetSurface& iSurface,
												  const scene::component::PlanetCollision& iCollision,
												  const PlanetPatchKey& iKey) -> std::vector<PlanetPatchObject>;

}// namespace owl::physics
