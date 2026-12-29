/**
 * @file PlanetColliders.cpp
 * @author Silmaen
 * @date 13/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "PlanetColliders.h"

#include "app/EngineContext.h"
#include "renderer/MeshCache.h"
#include "scene/Entity.h"
#include "scene/Scene.h"
#include "scene/component/components.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <tuple>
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

auto PatchHost::getPatchOrigin(const scene::Scene& iScene) const -> math::vec3d { return iScene.getWorldOrigin(); }

auto frameRotation(const scene::component::PlanetFrame& iFrame) -> math::vec4f {
	const auto& x = iFrame.axisX;
	const auto& y = iFrame.axisY;
	const auto& z = iFrame.axisZ;
	double qx = 0.0;
	double qy = 0.0;
	double qz = 0.0;
	double qw = 1.0;
	if (const double trace = x.x() + y.y() + z.z(); trace > 0.0) {
		const double s = std::sqrt(trace + 1.0) * 2.0;
		qw = 0.25 * s;
		qx = (y.z() - z.y()) / s;
		qy = (z.x() - x.z()) / s;
		qz = (x.y() - y.x()) / s;
	} else if (x.x() > y.y() && x.x() > z.z()) {
		const double s = std::sqrt(1.0 + x.x() - y.y() - z.z()) * 2.0;
		qw = (y.z() - z.y()) / s;
		qx = 0.25 * s;
		qy = (y.x() + x.y()) / s;
		qz = (z.x() + x.z()) / s;
	} else if (y.y() > z.z()) {
		const double s = std::sqrt(1.0 + y.y() - x.x() - z.z()) * 2.0;
		qw = (z.x() - x.z()) / s;
		qx = (y.x() + x.y()) / s;
		qy = 0.25 * s;
		qz = (z.y() + y.z()) / s;
	} else {
		const double s = std::sqrt(1.0 + z.z() - x.x() - y.y()) * 2.0;
		qw = (x.y() - y.x()) / s;
		qx = (z.x() + x.z()) / s;
		qy = (z.y() + y.z()) / s;
		qz = 0.25 * s;
	}
	const double norm = std::sqrt(qx * qx + qy * qy + qz * qz + qw * qw);
	return {static_cast<float>(qx / norm), static_cast<float>(qy / norm), static_cast<float>(qz / norm),
			static_cast<float>(qw / norm)};
}

auto rotationFrame(const math::vec4f& iRotation) -> scene::component::PlanetFrame {
	const auto x = static_cast<double>(iRotation.x());
	const auto y = static_cast<double>(iRotation.y());
	const auto z = static_cast<double>(iRotation.z());
	const auto w = static_cast<double>(iRotation.w());
	return {.centre = {0.0, 0.0, 0.0},
			.axisX = {1.0 - 2.0 * (y * y + z * z), 2.0 * (x * y + w * z), 2.0 * (x * z - w * y)},
			.axisY = {2.0 * (x * y - w * z), 1.0 - 2.0 * (x * x + z * z), 2.0 * (y * z + w * x)},
			.axisZ = {2.0 * (x * z + w * y), 2.0 * (y * z - w * x), 1.0 - 2.0 * (x * x + y * y)}};
}

auto PlanetColliders::poseOf(const math::vec3d& iOrigin, const scene::component::PlanetFrame& iFrame,
							 const math::vec3d& iCentre) -> SpacePose {
	return {.position = toFloat(iFrame.toWorld(iCentre) - iOrigin), .rotation = frameRotation(iFrame)};
}

void PlanetColliders::releaseAll(Tracked& ioPlanet, PatchHost& ioHost) {
	for (auto& patch: ioPlanet.patches | std::views::values) ioHost.releasePatch(patch.bodyId);
	ioPlanet.patches.clear();
}

void PlanetColliders::trackPlanets(scene::Scene& ioScene, PatchHost& ioHost, const double iSeconds,
								   const bool iWarped) {
	OWL_PROFILE_FUNCTION()

	m_seconds = iSeconds;
	m_warped = iWarped;
	std::vector<uint64_t> seen;
	for (const auto [handle, planet]: ioScene.view<scene::component::Planet>().each()) {
		if (!planet.collision.enabled)
			continue;
		const scene::Entity entity{handle, &ioScene};
		const auto uuid = static_cast<uint64_t>(entity.getUUID());
		seen.push_back(uuid);
		auto& tracked = m_planets[uuid];
		tracked.entity = handle;
		scene::component::syncPlanetRivers(ioScene, entity);
		const auto& surface = planet.getSurface();
		if (const auto collision = planet.collision.clamped();
			surface != tracked.surface || collision != tracked.collision) {
			releaseAll(tracked, ioHost);
			tracked.surface = surface;
			tracked.collision = collision;
		}
		const auto frame = scene::component::getPlanetFrame(ioScene, entity);
		const bool moved = !tracked.placed || frame != tracked.frame;
		tracked.previousFrame = tracked.placed ? tracked.frame : frame;
		tracked.frame = frame;
		tracked.placed = true;
		const bool driven = (entity.hasComponent<scene::component::Orbit>() &&
							 entity.getComponent<scene::component::Orbit>().enabled) ||
							(entity.hasComponent<scene::component::Spin>() &&
							 entity.getComponent<scene::component::Spin>().enabled);
		// A planet moved at two steps in a row by anything else (a script) moves its ground at the speed of the move.
		const bool movedNow = tracked.previousFrame != frame;
		const bool wasMoving = tracked.moving;
		tracked.moving = driven || (movedNow && tracked.movedBefore);
		tracked.movedBefore = movedNow;
		for (const auto& patch: tracked.patches | std::views::values) {
			// A patch keeps the velocity of its last move: one still move stops the ground of a planet that stops.
			if ((tracked.moving || wasMoving) && !m_warped)
				ioHost.movePatch(patch.bodyId, poseOf(ioHost.getPatchOrigin(ioScene), tracked.frame, patch.centre),
								 m_seconds);
			else if (moved)
				ioHost.placePatch(patch.bodyId, poseOf(ioHost.getPatchOrigin(ioScene), tracked.frame, patch.centre));
		}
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

	const math::vec3d origin = ioHost.getPatchOrigin(iScene);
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
			description.type = scene::SceneBody::BodyType::Kinematic;
			description.dimension = scene::SceneBody::Dimension::Space;
			// A new patch starts where the ground was at the previous step and moves with it over this one.
			const bool moves = tracked.moving && !m_warped;
			description.spacePose = poseOf(origin, moves ? tracked.previousFrame : tracked.frame, mesh.centre);
			description.shape = scene::SceneBody::Shape::Mesh;
			description.meshVertices = mesh.vertices;
			description.meshIndices = mesh.indices;
			addObjects(iScene, tracked, mesh, description);
			if (const uint64_t bodyId = ioHost.createPatch(description, core::UUID{uuid}); bodyId != 0) {
				if (moves)
					ioHost.movePatch(bodyId, poseOf(origin, tracked.frame, mesh.centre), m_seconds);
				tracked.patches.emplace(key, Patch{.bodyId = bodyId, .centre = mesh.centre, .idleSteps = 0});
			}
		}
	}
}

auto PlanetColliders::hullOf(const scene::Scene& iScene, const std::string& iMesh) -> const std::vector<math::vec3f>& {
	if (const auto found = m_hulls.find(iMesh); found != m_hulls.end())
		return found->second;
	auto& points = m_hulls[iMesh];
	const auto mesh =
			iScene.getEngineContext() != nullptr ? iScene.getEngineContext()->getMeshCache().get(iMesh) : nullptr;
	if (mesh == nullptr || mesh->getGeometry().isEmpty()) {
		OWL_CORE_WARN("Physics: The surface object mesh '{}' cannot be read, its objects do not collide.", iMesh)
		return points;
	}
	for (const auto& vertex: mesh->getGeometry().vertices) points.push_back(vertex.position);
	std::ranges::sort(points, [](const math::vec3f& iA, const math::vec3f& iB) -> bool {
		return std::tie(iA.x(), iA.y(), iA.z()) < std::tie(iB.x(), iB.y(), iB.z());
	});
	const auto [first, last] = std::ranges::unique(points);
	points.erase(first, last);
	return points;
}

void PlanetColliders::addObjects(const scene::Scene& iScene, const Tracked& iPlanet, const PlanetPatchMesh& iMesh,
								 BodyDescription& ioDescription) {
	const auto& rules = iPlanet.surface->getSettings().scatter;
	for (const auto& [rule, point]: findPlanetPatchObjects(*iPlanet.surface, iPlanet.collision, iMesh.key)) {
		const auto& hull = hullOf(iScene, rules[rule].mesh);
		if (hull.empty())
			continue;
		scene::component::PlanetFrame axes;
		renderer::getScatterAxes(point, axes.axisX, axes.axisY, axes.axisZ);
		axes.axisX = axes.axisX.normalized();
		axes.axisY = axes.axisY.normalized();
		axes.axisZ = axes.axisZ.normalized();
		BodyDescription part;
		part.type = ioDescription.type;
		part.dimension = scene::SceneBody::Dimension::Space;
		part.shape = scene::SceneBody::Shape::ConvexHull;
		part.spacePose = {.position = toFloat(point.position - iMesh.centre), .rotation = frameRotation(axes)};
		part.meshVertices.reserve(hull.size());
		for (const auto& vertex: hull) part.meshVertices.push_back(vertex * point.scale);
		ioDescription.parts.push_back(std::move(part));
	}
}

auto PlanetColliders::castRay(const scene::Scene& iScene, const math::vec3f& iOrigin, const math::vec3f& iDirection,
							  const float iDistance) const -> std::optional<PlanetWorldHit> {
	auto hit = castWorldRay(iScene.getWorldOrigin() + toDouble(iOrigin), iDirection, iDistance);
	if (hit)
		hit->point = iOrigin + hit->point;
	return hit;
}

auto PlanetColliders::castWorldRay(const math::vec3d& iOrigin, const math::vec3f& iDirection,
								   const float iDistance) const -> std::optional<PlanetWorldHit> {
	std::optional<PlanetWorldHit> closest;
	for (const auto& [uuid, tracked]: m_planets) {
		if (!tracked.surface)
			continue;
		const auto hit =
				castRayOnPlanet(*tracked.surface, tracked.collision, tracked.frame.toLocal(iOrigin),
								tracked.frame.toLocalDirection(toDouble(iDirection)), static_cast<double>(iDistance));
		if (!hit || (closest && closest->distance <= hit->distance))
			continue;
		closest = PlanetWorldHit{.planet = core::UUID{uuid},
								 .distance = hit->distance,
								 .point = toFloat(tracked.frame.toWorld(hit->point) - iOrigin),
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
