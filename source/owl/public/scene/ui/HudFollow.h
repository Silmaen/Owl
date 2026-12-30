/**
 * @file HudFollow.h
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "renderer/RenderLayer.h"
#include "scene/component/UiRect.h"

#include <optional>

namespace owl::scene {
class Scene;
}// namespace owl::scene

namespace owl::scene::ui {

/**
 * @brief
 *  Where the layout puts the pivot of a widget that follows a world entity or point.
 */
struct OWL_API FollowPlacement {
	/// The pivot, in viewport pixels from the top-left corner, Y down.
	math::vec2 position{0.f, 0.f};
	/// Whether the widget is shown.
	bool visible = true;
	/// Whether the widget sits on the screen edge (clamped towards a point outside the viewport).
	bool onEdge = false;
};

/**
 * @brief
 *  Place a following widget from its projected point: the point plus the screen offset, hidden behind the camera or
 *  outside the viewport as the follow asks, or slid to the screen edge (as `placeHudMarker` does) when it clamps.
 * @param[in] iPoint The projected point, nothing when it cannot be projected (the widget hides).
 * @param[in] iFollow The follow of the widget.
 * @param[in] iViewport The viewport size in pixels.
 * @param[in] iScale Screen pixels per reference pixel (the canvas scale).
 * @return The placement.
 */
[[nodiscard]] OWL_API auto placeFollower(const std::optional<renderer::ViewportPoint>& iPoint,
										 const component::UiRect::Follow& iFollow, const math::vec2& iViewport,
										 float iScale) -> FollowPlacement;

/**
 * @brief
 *  Project what a follow points to, as the frame draws it: the point of its entity (looked up in the world, then in
 *  the HUD surface) or its world point.
 * @param[in] iWorld The scene drawn under the HUD (its camera and its entities).
 * @param[in] iSurface The scene holding the widget (the world itself, or its HUD asset).
 * @param[in] iFollow The follow.
 * @return The projected point, nothing for a missing entity or without a camera.
 */
[[nodiscard]] OWL_API auto projectFollow(const Scene& iWorld, const Scene& iSurface,
										 const component::UiRect::Follow& iFollow)
		-> std::optional<renderer::ViewportPoint>;

}// namespace owl::scene::ui
