/**
 * @file ScenePicking.h
 * @author Silmaen
 * @date 23/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "math/vectors.h"
#include "renderer/RendererIsometric.h"
#include "scene/Entity.h"

#include <cstddef>
#include <optional>
#include <string_view>

namespace owl::scene {

class Scene;

/**
 * @brief
 *  A ray in world space.
 */
struct OWL_API ViewRay {
	/// Start of the ray, in the plane of the eye.
	math::vec3 origin;
	/// Unit direction of the ray.
	math::vec3 direction;
};

/**
 * @brief
 *  Ray of the primary camera of a scene through a viewport pixel (aiming, picking in 3D).
 *
 * Uses the projection of the camera and the size of the scene's viewport (1280x720 when it has none); the ray starts
 * in the plane of the eye, so a distance of 0 or more along it is in front of the camera.
 * @param[in] iScene The scene.
 * @param[in] iPixel The pixel, in viewport pixels from the top left.
 * @return The ray, or nothing without a primary camera or with a degenerate projection.
 */
[[nodiscard]] OWL_API auto getViewRay(const Scene& iScene, const math::vec2& iPixel) -> std::optional<ViewRay>;

/**
 * @brief
 *  Camera the isometric layer of the render stack draws a running scene with: the layer's presentation and zoom,
 *  centred on the primary camera.
 *
 * The default presentation when the stack holds no isometric layer; a 1280x720 viewport when the scene has none.
 * @param[in] iScene The scene.
 * @return The camera.
 */
[[nodiscard]] OWL_API auto makeRuntimeIsometricCamera(const Scene& iScene) -> renderer::IsometricCamera;

/**
 * @brief
 *  Entity drawn under a viewport pixel of a running scene, the nearest to the viewer.
 *
 * Tests the visible `SpriteRenderer`, `AnimatedSpriteRenderer`, `CircleRenderer` and `MeshRenderer` entities (not
 * the UI). An entity routed to an isometric layer of the render stack is tested on the screen rectangle of its
 * sprite, through `makeRuntimeIsometricCamera`; any other one on the ray of the primary camera through the pixel:
 * a sprite on its unit quad (turned to the camera in a billboard layer), a circle on its disc, a mesh on its bounding
 * box. A hit in a later layer of the stack (drawn over) wins, then the nearest hit. With a tag, only the entities of
 * that tag and their descendants are tested, so a range ring or a passer-by drawn in front does not hide the one asked
 * for, and a hit on a part of a tagged entity (a tower built of meshes) returns that entity.
 * @param[in,out] ioScene The scene (its world transforms are read).
 * @param[in] iPixel The pixel, in viewport pixels from the top left.
 * @param[in] iTag The tag of the entities to test, empty for every entity.
 * @return The entity, or an invalid entity when nothing is drawn there.
 */
[[nodiscard]] OWL_API auto pickEntity(Scene& ioScene, const math::vec2& iPixel, std::string_view iTag = {}) -> Entity;

/**
 * @brief
 *  What a ray hits on the mesh of an entity.
 */
struct OWL_API MeshHit {
	/// The entity whose `MeshRenderer` was hit.
	Entity entity;
	/// Hit point, in world space.
	math::vec3 point;
	/// Unit normal of the triangle in world space, turned toward the origin of the ray.
	math::vec3 normal;
	/// Index of the triangle in the index list of the mesh (`indices[3 * triangle ...]`).
	size_t triangle{0};
	/// Distance from the origin of the ray to the hit point.
	float distance{0.f};
};

/**
 * @brief
 *  Pick the nearest triangle a ray crosses among the visible `MeshRenderer` entities of a scene, both faces counting.
 *
 * A mesh not loaded yet is read through the mesh cache of the engine context of the scene (a scene without one only
 * sees the meshes already drawn).
 * @param[in,out] ioScene The scene.
 * @param[in] iRay The ray, in world space (`getViewRay` gives the one under a pixel).
 * @return The nearest hit, or nothing when the ray crosses no triangle.
 */
[[nodiscard]] OWL_API auto pickMesh(Scene& ioScene, const ViewRay& iRay) -> std::optional<MeshHit>;

}// namespace owl::scene
