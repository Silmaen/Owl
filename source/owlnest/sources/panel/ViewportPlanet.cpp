/**
 * @file ViewportPlanet.cpp
 * @author Silmaen
 * @date 13/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "AppContext.h"
#include "EditorLayer.h"
#include "Viewport.h"

#include <physics/PhysicCommand.h>
#include <physics/PlanetCollision.h>
#include <renderer/Renderer2D.h>
#include <scene/component/PhysicBody.h>
#include <scene/component/Planet.h>
#include <scene/component/Transform.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace owl::nest::panel {

namespace {

// Most patch outlines drawn for one planet.
constexpr size_t g_MaxDrawnPatches = 512;

// The patches the dynamic bodies of a scene without a physics world would ask for.
auto patchesOfBodies(scene::Scene& ioScene, const renderer::PlanetSurface& iSurface,
					 const scene::component::PlanetCollision& iCollision, const scene::component::PlanetFrame& iFrame)
		-> std::vector<physics::PlanetPatchKey> {
	std::vector<physics::PlanetPatchKey> keys;
	for (const auto [handle, body]: ioScene.view<scene::component::PhysicBody>().each()) {
		if (body.body.type != scene::SceneBody::BodyType::Dynamic)
			continue;
		const scene::Entity entity{handle, &ioScene};
		const auto scale = ioScene.getWorldTransform(entity).scale();
		const math::vec3 size{body.body.colliderSize.x() * scale.x(), body.body.colliderSize.y() * scale.y(),
							  body.body.colliderSize.z() * scale.z()};
		physics::selectPlanetPatches(iSurface, iCollision, iFrame.toLocal(ioScene.getEntityWorldPosition(entity)),
									 static_cast<double>(size.norm()) * 0.5 + 0.5, keys);
	}
	std::ranges::sort(keys);
	const auto [first, last] = std::ranges::unique(keys);
	keys.erase(first, last);
	return keys;
}

}// namespace

void Viewport::renderPlanetCollisionOverlay(const shared<scene::Scene>& iScene) const {
	if (m_parent == nullptr)
		return;
	const scene::Entity selected = m_parent->getSelectedEntity();
	if (!selected || !selected.hasComponent<scene::component::Planet>())
		return;
	auto& planet = selected.getComponent<scene::component::Planet>();
	if (!planet.collision.enabled)
		return;
	if (!planet.hasSurface())
		return;
	const auto& surface = *planet.getSurface();
	const auto frame = scene::component::getPlanetFrame(*iScene, selected);
	auto keys = physics::PhysicCommand::isInitialized(*iScene)
						? physics::PhysicCommand::getPlanetPatches(*iScene, selected)
						: patchesOfBodies(*iScene, surface, planet.collision, frame);
	if (keys.size() > g_MaxDrawnPatches)
		keys.resize(g_MaxDrawnPatches);
	const auto id = static_cast<int>(static_cast<uint32_t>(selected));
	constexpr math::vec4 patchColor{0.35f, 0.95f, 0.55f, 0.9f};
	const math::vec3d& origin = iScene->getWorldOrigin();
	const auto toScene = [&](const math::vec3d& iLocal) -> math::vec3 {
		const math::vec3d point = frame.toWorld(iLocal) - origin;
		return {static_cast<float>(point.x()), static_cast<float>(point.y()), static_cast<float>(point.z())};
	};
	for (const auto& key: keys) {
		const auto corners = physics::getPlanetPatchCorners(surface, planet.collision, key);
		for (size_t corner = 0; corner < corners.size(); ++corner)
			appRenderer().get2D().drawLine({.point1 = toScene(corners[corner]),
											.point2 = toScene(corners[(corner + 1) % corners.size()]),
											.color = patchColor,
											.entityId = id});
	}
}

}// namespace owl::nest::panel
