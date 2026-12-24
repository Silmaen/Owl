/**
 * @file RaycastProjection.h
 * @author Silmaen
 * @date 24/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include "core/Core.h"
#include "renderer/Camera.h"

#include <algorithm>

namespace owl::renderer::raycast {

/// Nearest depth of the raycast view, in map cells.
constexpr float g_near = 0.02f;
/// Farthest depth of the raycast view, in map cells.
constexpr float g_far = 1000.f;

/**
 * @brief
 *  Build the perspective camera of a raycast view.
 *
 * The eye stands at the camera position on the map plane (Z = 0), looks along the camera's local +Y projected on the
 * plane, with the world Z up. The horizontal field of view is `iFovDegrees` and a height of one unit at a distance of
 * one fills the screen height, as the raycaster draws its walls.
 * @param[in] iCamera The scene camera of the raycast view.
 * @param[in] iFovDegrees The horizontal field of view of the raycast layer, in degrees.
 * @return The camera.
 */
[[nodiscard]] OWL_API auto makeCamera(const Camera& iCamera, float iFovDegrees) -> Camera;

/**
 * @brief
 *  Depth buffer value of a point of the raycast view, as `makeCamera` projects it (reversed Z, 1 on the near plane).
 * @param[in] iDistance Perpendicular distance to the camera, in map cells.
 * @return The depth, in [0, 1].
 */
[[nodiscard]] constexpr auto deviceDepth(const float iDistance) -> float {
	const float distance = std::clamp(iDistance, g_near, g_far);
	return g_near * (g_far - distance) / (distance * (g_far - g_near));
}

}// namespace owl::renderer::raycast
