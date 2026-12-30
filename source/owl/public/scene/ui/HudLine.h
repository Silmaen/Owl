/**
 * @file HudLine.h
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "scene/component/UiLine.h"
#include "scene/ui/HudLayout.h"

#include <optional>
#include <vector>

namespace owl::scene {
class Scene;
}// namespace owl::scene

namespace owl::scene::ui {

/**
 * @brief
 *  Where an attached end of a line lies on screen: a point of a laid out widget, or of an entity of the world where
 *  the frame draws it.
 * @param[in] iEnd The end.
 * @param[in] iSurface The scene holding the line (and the widget an end attaches to).
 * @param[in] iWorld The scene drawn under the HUD.
 * @param[in] iLayout The layout of the surface.
 * @return The point in viewport pixels, nothing for a hidden widget, a missing entity or one behind the camera.
 */
[[nodiscard]] OWL_API auto lineEndPoint(const component::UiLineEnd& iEnd, const Scene& iSurface, const Scene& iWorld,
										const HudLayout& iLayout) -> std::optional<math::vec2>;

/**
 * @brief
 *  The path a line draws on screen: its points through its laid out rectangle (turned with it), the attached ends
 *  put in place.
 * @param[in] iLine The line.
 * @param[in] iNode The laid out widget of the line.
 * @param[in] iSurface The scene holding the line.
 * @param[in] iWorld The scene drawn under the HUD.
 * @param[in] iLayout The layout of the surface.
 * @return The points in viewport pixels, nothing when an attached end cannot be placed.
 */
[[nodiscard]] OWL_API auto getLinePath(const component::UiLine& iLine, const HudNode& iNode, const Scene& iSurface,
									   const Scene& iWorld, const HudLayout& iLayout)
		-> std::optional<std::vector<math::vec2>>;

}// namespace owl::scene::ui
