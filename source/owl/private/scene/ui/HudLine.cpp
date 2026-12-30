/**
 * @file HudLine.cpp
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "scene/ui/HudLine.h"

#include "scene/Entity.h"
#include "scene/Scene.h"
#include "scene/ui/HudFollow.h"

namespace owl::scene::ui {

auto lineEndPoint(const component::UiLineEnd& iEnd, const Scene& iSurface, const Scene& iWorld,
				  const HudLayout& iLayout) -> std::optional<math::vec2> {
	using Attach = component::UiLineEnd::Attach;
	if (iEnd.attach == Attach::Widget) {
		const Entity widget = iSurface.findEntityByUUID(iEnd.target);
		const auto* node = widget ? iLayout.findNode(static_cast<entt::entity>(widget)) : nullptr;
		if (node == nullptr)
			return std::nullopt;
		const auto& bounds = node->bounds;
		return node->toScreen({bounds.position.x() + iEnd.anchor.x() * bounds.size.x(),
							   bounds.position.y() + iEnd.anchor.y() * bounds.size.y()});
	}
	if (iEnd.attach != Attach::Entity)
		return std::nullopt;
	const auto point = projectFollow(
			iWorld, iSurface,
			{.target = component::UiRect::Follow::Target::Entity, .entity = iEnd.target, .offset = iEnd.offset});
	if (!point || !point->ahead)
		return std::nullopt;
	return point->position;
}

auto getLinePath(const component::UiLine& iLine, const HudNode& iNode, const Scene& iSurface, const Scene& iWorld,
				 const HudLayout& iLayout) -> std::optional<std::vector<math::vec2>> {
	std::optional<math::vec2> start;
	std::optional<math::vec2> end;
	if (iLine.start.isAttached())
		start = lineEndPoint(iLine.start, iSurface, iWorld, iLayout);
	if (iLine.end.isAttached())
		end = lineEndPoint(iLine.end, iSurface, iWorld, iLayout);
	if (start.has_value() != iLine.start.isAttached() || end.has_value() != iLine.end.isAttached())
		return std::nullopt;
	auto path = iLine.getPoints(iNode.bounds, iNode.scale);
	for (auto& point: path) point = iNode.toScreen(point);
	component::UiLine::attachEnds(path, start, end);
	return path;
}

}// namespace owl::scene::ui
