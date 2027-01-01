/**
 * @file SceneCost.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "SceneCost.h"

#include "renderer/MeshCache.h"
#include "renderer/PlanetTerrain.h"
#include "scene/Entity.h"
#include "scene/Scene.h"
#include "scene/SceneBody.h"
#include "scene/ScenePreview.h"
#include "scene/component/components.h"

#include <algorithm>
#include <cstddef>
#include <format>
#include <numbers>
#include <string_view>
#include <vector>

namespace owl::nest {
namespace {

// Name of a collider shape, as the messages show it.
auto shapeName(scene::SceneBody::Shape iShape) -> std::string_view {
	return iShape == scene::SceneBody::Shape::ConvexHull ? "convex hull" : "triangle mesh";
}

// Whether the physics moves the entity by itself: a dynamic body.
auto isSimulated(const scene::Entity& iEntity) -> bool {
	return iEntity.hasComponent<scene::component::PhysicBody>() &&
		   iEntity.getComponent<scene::component::PhysicBody>().body.type == scene::SceneBody::BodyType::Dynamic;
}

// Whether the entity changes by itself each frame, through its components or the physics.
auto movesOnItsOwn(const scene::Entity& iEntity) -> bool {
	return scene::changesByItself(iEntity) || isSimulated(iEntity);
}

}// namespace

auto estimateScatterCount(const renderer::PlanetSettings& iSettings, const renderer::PlanetScatterRule& iRule)
		-> double {
	if (iRule.mesh.empty())
		return 0.0;
	const double distance = std::max(0.0, static_cast<double>(iRule.distance));
	const double disc = std::numbers::pi * distance * distance;
	const double planet = 4.0 * std::numbers::pi * iSettings.radius * iSettings.radius;
	return static_cast<double>(iRule.density) * std::min(disc, planet);
}

auto isHeavyCollider(scene::SceneBody::Shape iShape, size_t iTriangles) -> bool {
	const bool isMeshCollider =
			iShape == scene::SceneBody::Shape::ConvexHull || iShape == scene::SceneBody::Shape::Mesh;
	return isMeshCollider && iTriangles > g_colliderTriangleLimit;
}

auto findRedrawingRenderTargets(scene::Scene& ioScene) -> std::vector<SceneCostWarning> {
	std::vector<SceneCostWarning> warnings;
	const auto entityCount = static_cast<size_t>(std::ranges::distance(ioScene.view<scene::component::Transform>()));
	for (const auto view = ioScene.view<scene::component::RenderTarget>(); const auto handle: view) {
		const scene::Entity target{handle, &ioScene};
		const auto& renderTarget = target.getComponent<scene::component::RenderTarget>();
		if (!renderTarget.enabled || renderTarget.update != scene::component::RenderTarget::Update::EveryFrame)
			continue;
		const bool moves = std::ranges::any_of(
				ioScene.view<scene::component::Transform>(), [&ioScene, handle](const entt::entity iOther) -> bool {
					return iOther != handle && movesOnItsOwn(scene::Entity{iOther, &ioScene});
				});
		if (moves)
			continue;
		warnings.push_back(SceneCostWarning{
				.entity = target.getUUID(),
				.message = std::format("Render target '{}' redraws every frame while none of the {} entities of the "
									   "scene moves by itself: draw on request (Update OnRequest) instead.",
									   target.getName(), entityCount)});
	}
	return warnings;
}

auto findOverloadedScatter(scene::Scene& ioScene) -> std::vector<SceneCostWarning> {
	std::vector<SceneCostWarning> warnings;
	for (const auto view = ioScene.view<scene::component::Planet>(); const auto handle: view) {
		const scene::Entity planet{handle, &ioScene};
		const auto& settings = planet.getComponent<scene::component::Planet>().settings;
		for (size_t index = 0; index < settings.scatter.size(); ++index) {
			const double count = estimateScatterCount(settings, settings.scatter[index]);
			if (count <= g_scatterObjectLimit)
				continue;
			warnings.push_back(SceneCostWarning{
					.entity = planet.getUUID(),
					.message =
							std::format("Planet '{}' scatter rule {} places about {:.0f} objects within its distance, "
										"above {:.0f}: lower the density or the distance.",
										planet.getName(), index, count, g_scatterObjectLimit)});
		}
	}
	return warnings;
}

auto findHeavyColliders(scene::Scene& ioScene) -> std::vector<SceneCostWarning> {
	std::vector<SceneCostWarning> warnings;
	for (const auto view = ioScene.view<scene::component::PhysicBody>(); const auto handle: view) {
		const scene::Entity entity{handle, &ioScene};
		const auto shape = entity.getComponent<scene::component::PhysicBody>().body.shape;
		if (!entity.hasComponent<scene::component::MeshRenderer>())
			continue;
		const auto& mesh = entity.getComponent<scene::component::MeshRenderer>().mesh;
		if (!mesh)
			continue;
		const size_t triangles = mesh->getGeometry().indices.size() / 3;
		if (!isHeavyCollider(shape, triangles))
			continue;
		warnings.push_back(SceneCostWarning{
				.entity = entity.getUUID(),
				.message = std::format("Physical body '{}' collider ({}) is built from {} triangles, above {}: use a "
									   "simpler collider shape or a collision mesh.",
									   entity.getName(), shapeName(shape), triangles, g_colliderTriangleLimit)});
	}
	return warnings;
}

auto findSceneCosts(scene::Scene& ioScene) -> std::vector<SceneCostWarning> {
	auto warnings = findRedrawingRenderTargets(ioScene);
	auto scatter = findOverloadedScatter(ioScene);
	auto colliders = findHeavyColliders(ioScene);
	warnings.insert(warnings.end(), scatter.begin(), scatter.end());
	warnings.insert(warnings.end(), colliders.begin(), colliders.end());
	return warnings;
}

}// namespace owl::nest
