/**
 * @file PlanetColliders.cpp
 * @author Silmaen
 * @date 13/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "PlanetColliders.h"

#include "scene/Entity.h"
#include "scene/Scene.h"
#include "scene/component/components.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <ranges>
#include <span>
#include <vector>

namespace owl::physics {

namespace {

auto toDouble(const math::vec3f& iVector) -> math::vec3d {
	return {static_cast<double>(iVector.x()), static_cast<double>(iVector.y()), static_cast<double>(iVector.z())};
}

auto toFloat(const math::vec3d& iVector) -> math::vec3f {
	return {static_cast<float>(iVector.x()), static_cast<float>(iVector.y()), static_cast<float>(iVector.z())};
}

}// namespace

PatchHost::~PatchHost() = default;

auto PlanetColliders::poseOf(const scene::Scene& iScene, const Tracked& iPlanet, const math::vec3d& iCentre)
		-> SpacePose {
	return {.position = toFloat(iPlanet.frame.toWorld(iCentre) - iScene.getWorldOrigin()),
			.rotation = iPlanet.rotation};
}

void PlanetColliders::releaseAll(Tracked& ioPlanet, PatchHost& ioHost) {
	for (auto& patch: ioPlanet.patches | std::views::values) ioHost.releasePatch(patch.bodyId);
	ioPlanet.patches.clear();
}

void PlanetColliders::trackPlanets(scene::Scene& ioScene, PatchHost& ioHost) {
	OWL_PROFILE_FUNCTION()

	std::vector<uint64_t> seen;
	for (const auto [handle, planet]: ioScene.view<scene::component::Planet>().each()) {
		if (!planet.collision.enabled)
			continue;
		const scene::Entity entity{handle, &ioScene};
		const auto uuid = static_cast<uint64_t>(entity.getUUID());
		seen.push_back(uuid);
		auto& tracked = m_planets[uuid];
		tracked.entity = handle;
		const auto& surface = planet.getSurface();
		if (const auto collision = planet.collision.clamped();
			surface != tracked.surface || collision != tracked.collision) {
			releaseAll(tracked, ioHost);
			tracked.surface = surface;
			tracked.collision = collision;
		}
		const auto frame = scene::component::getPlanetFrame(ioScene, entity);
		if (frame == tracked.frame)
			continue;
		tracked.frame = frame;
		tracked.rotation = JoltWorld::toRotation(ioScene.getWorldTransform(entity).rotation());
		for (const auto& patch: tracked.patches | std::views::values)
			ioHost.placePatch(patch.bodyId, poseOf(ioScene, tracked, patch.centre));
	}
	std::ranges::sort(seen);
	for (auto it = m_planets.begin(); it != m_planets.end();) {
		if (std::ranges::binary_search(seen, it->first)) {
			++it;
			continue;
		}
		releaseAll(it->second, ioHost);
		it = m_planets.erase(it);
	}
}

void PlanetColliders::stream(const scene::Scene& iScene, const std::span<const BodyProbe> iProbes, PatchHost& ioHost) {
	OWL_PROFILE_FUNCTION()

	const math::vec3d& origin = iScene.getWorldOrigin();
	for (auto& [uuid, tracked]: m_planets) {
		if (!tracked.surface)
			continue;
		m_wanted.clear();
		for (const auto& [centre, reach]: iProbes)
			selectPlanetPatches(*tracked.surface, tracked.collision, tracked.frame.toLocal(origin + toDouble(centre)),
								static_cast<double>(reach), m_wanted);
		std::ranges::sort(m_wanted);
		const auto [first, last] = std::ranges::unique(m_wanted);
		m_wanted.erase(first, last);
		for (auto it = tracked.patches.begin(); it != tracked.patches.end();) {
			if (std::ranges::binary_search(m_wanted, it->first) || ++it->second.idleSteps <= g_keepSteps) {
				++it;
				continue;
			}
			ioHost.releasePatch(it->second.bodyId);
			it = tracked.patches.erase(it);
		}
		for (const auto& key: m_wanted) {
			if (const auto it = tracked.patches.find(key); it != tracked.patches.end()) {
				it->second.idleSteps = 0;
				continue;
			}
			const auto mesh = buildPlanetPatch(*tracked.surface, tracked.collision, key);
			BodyDescription description;
			description.type = scene::SceneBody::BodyType::Static;
			description.dimension = scene::SceneBody::Dimension::Space;
			description.spacePose = poseOf(iScene, tracked, mesh.centre);
			description.shape = scene::SceneBody::Shape::Mesh;
			description.meshVertices = mesh.vertices;
			description.meshIndices = mesh.indices;
			if (const uint64_t bodyId = ioHost.createPatch(description, core::UUID{uuid}); bodyId != 0)
				tracked.patches.emplace(key, Patch{.bodyId = bodyId, .centre = mesh.centre, .idleSteps = 0});
		}
	}
}

auto PlanetColliders::castRay(const scene::Scene& iScene, const math::vec3f& iOrigin, const math::vec3f& iDirection,
							  const float iDistance) const -> std::optional<PlanetWorldHit> {
	std::optional<PlanetWorldHit> closest;
	const math::vec3d origin = iScene.getWorldOrigin() + toDouble(iOrigin);
	for (const auto& [uuid, tracked]: m_planets) {
		if (!tracked.surface)
			continue;
		const auto hit =
				castRayOnPlanet(*tracked.surface, tracked.collision, tracked.frame.toLocal(origin),
								tracked.frame.toLocalDirection(toDouble(iDirection)), static_cast<double>(iDistance));
		if (!hit || (closest && closest->distance <= hit->distance))
			continue;
		closest = PlanetWorldHit{.planet = core::UUID{uuid},
								 .distance = hit->distance,
								 .point = toFloat(tracked.frame.toWorld(hit->point) - iScene.getWorldOrigin()),
								 .normal = toFloat(tracked.frame.toWorldDirection(hit->normal))};
	}
	return closest;
}

auto PlanetColliders::getPatches(const core::UUID iPlanet) const -> std::vector<PlanetPatchKey> {
	std::vector<PlanetPatchKey> keys;
	if (const auto it = m_planets.find(static_cast<uint64_t>(iPlanet)); it != m_planets.end())
		for (const auto& key: it->second.patches | std::views::keys) keys.push_back(key);
	return keys;
}

}// namespace owl::physics
