/**
 * @file HudFollow.cpp
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "scene/ui/HudFollow.h"

#include "scene/Entity.h"
#include "scene/Scene.h"
#include "scene/ui/HudMarkerPlacement.h"

namespace owl::scene::ui {

auto placeFollower(const std::optional<renderer::ViewportPoint>& iPoint, const component::UiRect::Follow& iFollow,
				   const math::vec2& iViewport, const float iScale) -> FollowPlacement {
	if (!iPoint)
		return {.position = {0.f, 0.f}, .visible = false, .onEdge = false};
	const math::vec2 position = iPoint->position + iFollow.screenOffset * iScale;
	if (iFollow.clampToEdge) {
		const auto placement = placeHudMarker({.position = position, .ahead = iPoint->ahead, .depth = iPoint->depth},
											  iViewport, iFollow.edgeMargin * iScale);
		return {.position = placement.position, .visible = true, .onEdge = !placement.onScreen};
	}
	if (!iPoint->ahead && iFollow.hideBehind)
		return {.position = position, .visible = false, .onEdge = false};
	const bool inside = position.x() >= 0.f && position.x() <= iViewport.x() && position.y() >= 0.f &&
						position.y() <= iViewport.y();
	return {.position = position, .visible = inside || !iFollow.hideOffscreen, .onEdge = false};
}

auto projectFollow(const Scene& iWorld, const Scene& iSurface, const component::UiRect::Follow& iFollow)
		-> std::optional<renderer::ViewportPoint> {
	using Target = component::UiRect::Follow::Target;
	if (iFollow.target == Target::Point)
		return iWorld.worldToViewport(iFollow.offset);
	if (iFollow.target != Target::Entity || iFollow.entity == core::UUID{0})
		return std::nullopt;
	if (const Entity entity = iWorld.findEntityByUUID(iFollow.entity); entity)
		return iWorld.entityToViewport(entity, iFollow.offset);
	if (&iSurface != &iWorld) {
		if (const Entity entity = iSurface.findEntityByUUID(iFollow.entity); entity)
			return iSurface.entityToViewport(entity, iFollow.offset);
	}
	return std::nullopt;
}

}// namespace owl::scene::ui
