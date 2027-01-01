/**
 * @file SceneCost.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <owl.h>

#include "core/UUID.h"
#include "scene/SceneBody.h"

#include <cstddef>
#include <string>
#include <vector>

namespace owl::renderer {
struct PlanetScatterRule;
struct PlanetSettings;
}// namespace owl::renderer

namespace owl::scene {
class Scene;
}// namespace owl::scene

namespace owl::nest {

/// Objects a planet scatter rule may place before it is reported.
constexpr double g_scatterObjectLimit = 200000.0;

/// Triangles of a mesh above which a collider built from it is reported.
constexpr size_t g_colliderTriangleLimit = 20000;

/**
 * @brief
 *  One scene cost found: the entity it concerns and a one-sentence message naming the measured figure and the advice.
 */
struct SceneCostWarning {
	/// UUID of the entity concerned.
	core::UUID entity{0};
	/// The message: the entity, the figure and the advice.
	std::string message;
};

/**
 * @brief
 *  Number of objects a scatter rule places around a planet: its density times the disc of its distance, limited by
 *  the area of the planet.
 * @param[in] iSettings The settings of the planet.
 * @param[in] iRule The scatter rule.
 * @return The expected number of objects, 0 for a rule without mesh.
 */
[[nodiscard]] auto estimateScatterCount(const renderer::PlanetSettings& iSettings,
										const renderer::PlanetScatterRule& iRule) -> double;

/**
 * @brief
 *  Render targets that draw every frame while nothing in the scene changes by itself.
 * @param[in,out] ioScene The scene to check.
 * @return One warning per such render target, empty when there is none.
 */
[[nodiscard]] auto findRedrawingRenderTargets(scene::Scene& ioScene) -> std::vector<SceneCostWarning>;

/**
 * @brief
 *  Planet scatter rules whose estimated object count exceeds `g_scatterObjectLimit`.
 * @param[in,out] ioScene The scene to check.
 * @return One warning per such rule, empty when there is none.
 */
[[nodiscard]] auto findOverloadedScatter(scene::Scene& ioScene) -> std::vector<SceneCostWarning>;

/**
 * @brief
 *  Whether a collider of a mesh is too heavy: a convex hull or a triangle mesh built from more than
 *  `g_colliderTriangleLimit` triangles. Primitive shapes are never heavy.
 * @param[in] iShape The shape of the collider.
 * @param[in] iTriangles Triangles of the mesh the collider is built from.
 * @return True when the collider should be reported.
 */
[[nodiscard]] auto isHeavyCollider(scene::SceneBody::Shape iShape, size_t iTriangles) -> bool;

/**
 * @brief
 *  Physical bodies whose convex hull or triangle-mesh collider is built from more than `g_colliderTriangleLimit`
 *  triangles, counted on the mesh already loaded by their `MeshRenderer` (skipped when it is not loaded).
 * @param[in,out] ioScene The scene to check.
 * @return One warning per such body, empty when there is none.
 */
[[nodiscard]] auto findHeavyColliders(scene::Scene& ioScene) -> std::vector<SceneCostWarning>;

/**
 * @brief
 *  All the scene costs of a scene: the three checks above, in that order.
 * @param[in,out] ioScene The scene to check.
 * @return The warnings, empty when the scene is lean.
 */
[[nodiscard]] auto findSceneCosts(scene::Scene& ioScene) -> std::vector<SceneCostWarning>;

}// namespace owl::nest
