/**
 * @file PlanetRelief.h
 * @author Silmaen
 * @date 28/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "math/vectors.h"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace owl::renderer {
class PlanetSurface;
struct PlanetSettings;

/// Fewest texels along a face of a relief map.
constexpr uint32_t g_planetReliefMinSide = 32;
/// Most texels along a face of the relief map of a small body.
constexpr uint32_t g_planetReliefSmallSide = 512;
/// Most texels along a face of a relief map, reached by a body of about 650 km of radius.
constexpr uint32_t g_planetReliefMaxSide = 2048;
/// Ground a texel of the relief map spans at most on a large body before the side grows, in metres.
constexpr double g_planetReliefTexel = 500.0;
/// Number of faces of a relief map, laid out three across and two down in its atlas.
constexpr uint32_t g_planetReliefFaces = 6;
/// Texels along a face of the relief map a far body keeps (`PlanetTerrain::setFar`).
constexpr uint32_t g_planetReliefFarSide = 64;

/**
 * @brief
 *  Bytes of a relief map on the GPU: six faces of RGBA8 with their mips.
 * @param[in] iSide Texels along a face.
 * @return The bytes.
 */
[[nodiscard]] OWL_API auto getPlanetReliefBytes(uint32_t iSide) -> uint64_t;

/**
 * @brief
 *  Texels along each face of the relief map of a surface: about the cells of its height map over a quarter turn, or
 *  four per cycle of the finest octave of its detail noise, a multiple of 32 from `g_planetReliefMinSide` to
 *  `g_planetReliefSmallSide`, or up to `g_planetReliefMaxSide` on a body whose face spans more than
 *  `g_planetReliefTexel` metres a texel at that side (6 faces of RGBA8 with their mips: 8 MB at 512, 134 MB at 2048).
 * @param[in] iSurface The surface.
 * @return The side, 0 for a surface with neither a height map nor detail noise.
 */
[[nodiscard]] OWL_API auto getPlanetReliefSide(const PlanetSurface& iSurface) -> uint32_t;

/**
 * @brief
 *  Direction from the centre of a point of a face of the relief map: the face of the major axis (+X, -X, +Y, -Y, +Z,
 *  -Z), `iU` and `iV` along the two other axes in order, divided by the major one.
 * @param[in] iFace The face, 0 to 5.
 * @param[in] iU First coordinate, -1 to 1 on the face.
 * @param[in] iV Second coordinate, -1 to 1 on the face.
 * @return The unit direction.
 */
[[nodiscard]] OWL_API auto getPlanetReliefDirection(uint8_t iFace, double iU, double iV) -> math::vec3d;

/**
 * @brief
 *  Ground normals of one face of the relief map, in the planet frame: at each texel centre, from the ground points of
 *  its four neighbours (the same ground as the chunks, without the micro relief).
 * @param[in] iSurface The surface.
 * @param[in] iFace The face, 0 to 5.
 * @param[in] iSide Texels along the face.
 * @return `iSide²` RGBA8 texels, row by row along `iV`: the normal mapped from [-1, 1] to [0, 255], alpha 255.
 */
[[nodiscard]] OWL_API auto buildPlanetReliefFace(const PlanetSurface& iSurface, uint8_t iFace, uint32_t iSide)
		-> std::vector<uint8_t>;

/**
 * @brief
 *  The atlas of the six faces of a relief map: face `f` at column `f % 3` and row `f / 3`.
 * @param[in] iFaces The faces given by `buildPlanetReliefFace`.
 * @param[in] iSide Texels along a face.
 * @return The `3 iSide` by `2 iSide` RGBA8 texels.
 */
[[nodiscard]] OWL_API auto assemblePlanetReliefAtlas(std::span<const std::vector<uint8_t>, g_planetReliefFaces> iFaces,
													 uint32_t iSide) -> std::vector<uint8_t>;

/**
 * @brief
 *  Distance from the eye beyond which the chunks of a planet may be coarser than the texels of its relief map: the
 *  terrain shading fades from the vertex normals there to the relief map at twice it.
 * @param[in] iSettings The planet settings, under the level-of-detail bias (`biasPlanetDetail`).
 * @param[in] iSide Texels along a face of the relief map.
 * @return The distance in metres, 0 when even the deepest chunks are coarser than the map.
 */
[[nodiscard]] OWL_API auto getPlanetReliefDistance(const PlanetSettings& iSettings, uint32_t iSide) -> float;

}// namespace owl::renderer
