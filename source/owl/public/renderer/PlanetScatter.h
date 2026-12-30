/**
 * @file PlanetScatter.h
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include "PlanetTerrain.h"
#include "core/Core.h"
#include "math/vectors.h"

#include <cstdint>
#include <vector>

namespace owl::renderer {

/**
 * @brief
 *  One object placed on the ground of a planet by a scatter rule.
 */
struct OWL_API PlanetScatterPoint {
	/// Ground point, from the centre of the planet, in the planet frame, in metres.
	math::vec3d position{0.0, 0.0, 0.0};
	/// Unit normal of the ground there, in the planet frame: the up of the object.
	math::vec3d up{0.0, 1.0, 0.0};
	/// Turn of the object about its up, in radians.
	float yaw = 0.f;
	/// Uniform scale of the object.
	float scale = 1.f;
};

/// Most objects a rule places in one cell.
constexpr uint32_t g_planetMaxScatterPerCell = 2048;

/**
 * @brief
 *  Level of the quadtree whose nodes are the scatter cells of a rule: cells of about half its distance, so a few
 *  dozen cover the disc around the eye. It depends on the planet and the rule only, never on the drawn level of detail.
 * @param[in] iSettings The planet settings.
 * @param[in] iRule The rule.
 * @return The level, up to `g_planetMaxLevel`.
 */
[[nodiscard]] OWL_API auto getScatterCellLevel(const PlanetSettings& iSettings, const PlanetScatterRule& iRule)
		-> uint8_t;

/**
 * @brief
 *  Cells of a rule within its distance of an eye, the ground taken anywhere between the sea radius (or the extent of a
 *  free shape) and the highest relief the settings allow.
 * @param[in] iSettings The planet settings.
 * @param[in] iRule The rule.
 * @param[in] iEye Eye position relative to the centre of the planet, in the planet frame, in metres.
 * @param[out] oCells The cells (quadtree nodes at `getScatterCellLevel`), cleared first.
 */
OWL_API void selectScatterCells(const PlanetSettings& iSettings, const PlanetScatterRule& iRule,
								const math::vec3d& iEye, std::vector<PlanetChunkKey>& oCells);

/**
 * @brief
 *  Cells of a rule within its distance of an eye on the ground of a surface: none when the eye is beyond the highest
 *  ground by more than the distance; on a free shape each cell is taken at the base radius in its direction, between
 *  the lowest and the highest relief.
 * @param[in] iSurface The surface of the planet.
 * @param[in] iRule The rule.
 * @param[in] iEye Eye position relative to the centre of the planet, in the planet frame, in metres.
 * @param[out] oCells The cells (quadtree nodes at `getScatterCellLevel`), cleared first.
 */
OWL_API void selectScatterCells(const PlanetSurface& iSurface, const PlanetScatterRule& iRule, const math::vec3d& iEye,
								std::vector<PlanetChunkKey>& oCells);

/**
 * @brief
 *  Objects a rule places in a cell: `density` times the area of the cell candidates at random points (from the seed
 *  of the rule and the cell, the same on every run), kept on land between the altitude limits, below the slope limit
 *  and on a layer of the mask.
 * @param[in] iSurface The surface of the planet.
 * @param[in] iRule The rule.
 * @param[in] iCell The cell.
 * @return The objects, at most `g_planetMaxScatterPerCell`.
 */
[[nodiscard]] OWL_API auto scatterPlanetCell(const PlanetSurface& iSurface, const PlanetScatterRule& iRule,
											 const PlanetChunkKey& iCell) -> std::vector<PlanetScatterPoint>;

/**
 * @brief
 *  Axes of a placed object in the planet frame, each of the length of its scale: X turned by its yaw about its up from
 *  a reference of the planet frame, Y its up, Z the cross product of X and Y. The drawing and the collision both use
 *  them, so an object keeps its turn as the planet moves.
 * @param[in] iPoint The object.
 * @param[out] oX The X axis.
 * @param[out] oY The Y axis.
 * @param[out] oZ The Z axis.
 */
OWL_API void getScatterAxes(const PlanetScatterPoint& iPoint, math::vec3d& oX, math::vec3d& oY, math::vec3d& oZ);

/**
 * @brief
 *  The objects of a rule standing within a distance of a point of the planet frame, from the cells the drawing uses.
 * @param[in] iSurface The surface of the planet.
 * @param[in] iRule The rule.
 * @param[in] iPoint The point, in the planet frame, in metres.
 * @param[in] iRadius The distance, in metres.
 * @return The objects, in the order of their cells.
 */
[[nodiscard]] OWL_API auto findScatterObjects(const PlanetSurface& iSurface, const PlanetScatterRule& iRule,
											  const math::vec3d& iPoint, double iRadius)
		-> std::vector<PlanetScatterPoint>;

}// namespace owl::renderer
