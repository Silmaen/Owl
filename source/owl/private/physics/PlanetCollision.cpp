/**
 * @file PlanetCollision.cpp
 * @author Silmaen
 * @date 13/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "physics/PlanetCollision.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <optional>
#include <vector>

namespace owl::physics {

namespace {

// Most samples along each side of the square of ground a body asks patches for.
constexpr uint32_t g_maxReachSamples = 32;
// Most marching steps of a ray through the shell of the relief.
constexpr uint32_t g_maxRaySteps = 4096;
// Bisection steps refining a ray hit inside one marching step.
constexpr uint32_t g_rayRefineSteps = 40;

auto toFloat(const math::vec3d& iVector) -> math::vec3f {
	return {static_cast<float>(iVector.x()), static_cast<float>(iVector.y()), static_cast<float>(iVector.z())};
}

// Side of a patch on the ground, in metres.
auto patchSideOf(const double iRadius, const uint32_t iCount) -> double {
	return iRadius * std::numbers::pi / 2.0 / static_cast<double>(iCount);
}

// Face coordinate of grid line `iLine` of `iLines`: the same double on both patches sharing the line.
auto faceCoordinate(const uint64_t iLine, const uint64_t iLines) -> double {
	return -1.0 + 2.0 * static_cast<double>(iLine) / static_cast<double>(iLines);
}

// Direction of the ground point (i, j) of a patch.
auto patchDirection(const PlanetPatchKey& iKey, const uint32_t iCount, const uint32_t iResolution, const uint32_t iI,
					const uint32_t iJ) -> math::vec3d {
	const uint64_t lines = uint64_t{iCount} * iResolution;
	return renderer::cubeToSphere(iKey.face, faceCoordinate(uint64_t{iKey.x} * iResolution + iI, lines),
								  faceCoordinate(uint64_t{iKey.y} * iResolution + iJ, lines));
}

auto groundPoint(const renderer::PlanetSurface& iSurface, const math::vec3d& iDirection) -> math::vec3d {
	return iDirection * iSurface.getSurfaceRadius(iDirection);
}

// Height of a point above the ground under it: negative below.
auto clearance(const renderer::PlanetSurface& iSurface, const math::vec3d& iPoint) -> double {
	const double distance = iPoint.norm();
	if (distance <= 0.0)
		return -iSurface.getSettings().radius;
	return distance - iSurface.getSurfaceRadius(iPoint * (1.0 / distance));
}

}// namespace

auto PlanetPatchKey::packed() const -> uint64_t {
	constexpr uint64_t mask = (uint64_t{1} << 30u) - 1;
	return static_cast<uint64_t>(face & 7u) << 60u | (x & mask) << 30u | (y & mask);
}

auto getPlanetPatchCount(const double iRadius, const float iPatchSize) -> uint32_t {
	const double size = std::max(static_cast<double>(iPatchSize), 1e-3);
	const double count = std::ceil(std::max(iRadius, 0.0) * std::numbers::pi / 2.0 / size);
	if (!std::isfinite(count) || count < 1.0)
		return 1;
	return static_cast<uint32_t>(std::min(count, static_cast<double>(g_planetMaxPatchesPerFace)));
}

auto findPlanetPatch(const math::vec3d& iDirection, const uint32_t iCount) -> PlanetPatchKey {
	const auto [face, u, v] = renderer::sphereToCube(iDirection);
	const auto cell = [iCount](const double iCoordinate) -> uint32_t {
		const double index = std::floor((iCoordinate + 1.0) * 0.5 * static_cast<double>(iCount));
		return static_cast<uint32_t>(std::clamp(index, 0.0, static_cast<double>(iCount - 1)));
	};
	return {.face = face, .x = cell(u), .y = cell(v)};
}

void selectPlanetPatches(const renderer::PlanetSurface& iSurface, const scene::component::PlanetCollision& iCollision,
						 const math::vec3d& iPosition, const double iReach, std::vector<PlanetPatchKey>& ioKeys) {
	const double distance = iPosition.norm();
	if (distance <= 0.0 || !(iReach > 0.0) || distance - iSurface.getMaxSurfaceRadius() > iReach)
		return;
	const math::vec3d direction = iPosition * (1.0 / distance);
	const double ground = iSurface.getSurfaceRadius(direction);
	if (distance - ground > iReach)
		return;
	const auto collision = iCollision.clamped();
	const double radius = iSurface.getSettings().radius;
	const uint32_t count = getPlanetPatchCount(radius, collision.patchSize);
	// Samples at most half a patch apart: every patch the square of ground meets holds one.
	const double halfSide = patchSideOf(radius, count) * 0.5;
	const auto samples =
			static_cast<uint32_t>(std::clamp(std::ceil(iReach / halfSide), 1.0, double{g_maxReachSamples}));
	const double spacing = iReach / static_cast<double>(samples);
	const math::vec3d helper = std::abs(direction.y()) < 0.9 ? math::vec3d{0.0, 1.0, 0.0} : math::vec3d{1.0, 0.0, 0.0};
	const math::vec3d first = (helper ^ direction).normalized();
	const math::vec3d second = direction ^ first;
	const math::vec3d centre = direction * ground;
	const auto side = static_cast<int32_t>(samples);
	for (int32_t j = -side; j <= side; ++j)
		for (int32_t i = -side; i <= side; ++i) {
			const auto key = findPlanetPatch(centre + first * (spacing * static_cast<double>(i)) +
													 second * (spacing * static_cast<double>(j)),
											 count);
			if (ioKeys.empty() || ioKeys.back() != key)
				ioKeys.push_back(key);
		}
}

auto buildPlanetPatch(const renderer::PlanetSurface& iSurface, const scene::component::PlanetCollision& iCollision,
					  const PlanetPatchKey& iKey) -> PlanetPatchMesh {
	const auto collision = iCollision.clamped();
	const double radius = iSurface.getSettings().radius;
	const uint32_t count = getPlanetPatchCount(radius, collision.patchSize);
	const uint32_t resolution = collision.patchResolution;
	const uint32_t side = resolution + 1;
	PlanetPatchMesh mesh;
	mesh.key = iKey;
	const uint64_t lines = uint64_t{count} * 2;
	mesh.centre =
			groundPoint(iSurface, renderer::cubeToSphere(iKey.face, faceCoordinate(uint64_t{iKey.x} * 2 + 1, lines),
														 faceCoordinate(uint64_t{iKey.y} * 2 + 1, lines)));
	mesh.vertices.reserve(static_cast<size_t>(side) * side);
	for (uint32_t j = 0; j < side; ++j)
		for (uint32_t i = 0; i < side; ++i)
			mesh.vertices.push_back(
					toFloat(groundPoint(iSurface, patchDirection(iKey, count, resolution, i, j)) - mesh.centre));
	mesh.indices.reserve(size_t{6} * resolution * resolution);
	const auto grid = [side](const uint32_t iI, const uint32_t iJ) -> uint32_t { return iJ * side + iI; };
	for (uint32_t j = 0; j < resolution; ++j)
		for (uint32_t i = 0; i < resolution; ++i) {
			const uint32_t a = grid(i, j);
			const uint32_t b = grid(i + 1, j);
			const uint32_t c = grid(i + 1, j + 1);
			const uint32_t d = grid(i, j + 1);
			mesh.indices.insert(mesh.indices.end(), {a, b, c, a, c, d});
		}
	return mesh;
}

auto getPlanetPatchCorners(const renderer::PlanetSurface& iSurface, const scene::component::PlanetCollision& iCollision,
						   const PlanetPatchKey& iKey) -> std::array<math::vec3d, 4> {
	const auto collision = iCollision.clamped();
	const uint32_t count = getPlanetPatchCount(iSurface.getSettings().radius, collision.patchSize);
	const uint32_t res = collision.patchResolution;
	return {groundPoint(iSurface, patchDirection(iKey, count, res, 0, 0)),
			groundPoint(iSurface, patchDirection(iKey, count, res, res, 0)),
			groundPoint(iSurface, patchDirection(iKey, count, res, res, res)),
			groundPoint(iSurface, patchDirection(iKey, count, res, 0, res))};
}

auto findPlanetPatchObjects(const renderer::PlanetSurface& iSurface,
							const scene::component::PlanetCollision& iCollision, const PlanetPatchKey& iKey)
		-> std::vector<PlanetPatchObject> {
	std::vector<PlanetPatchObject> objects;
	const auto& rules = iSurface.getSettings().scatter;
	if (std::ranges::none_of(rules, [](const renderer::PlanetScatterRule& iRule) -> bool { return iRule.collide; }))
		return objects;
	const auto collision = iCollision.clamped();
	const uint32_t count = getPlanetPatchCount(iSurface.getSettings().radius, collision.patchSize);
	const uint64_t lines = uint64_t{count} * 2;
	const math::vec3d centre =
			groundPoint(iSurface, renderer::cubeToSphere(iKey.face, faceCoordinate(uint64_t{iKey.x} * 2 + 1, lines),
														 faceCoordinate(uint64_t{iKey.y} * 2 + 1, lines)));
	double reach = 0.0;
	for (const auto& corner: getPlanetPatchCorners(iSurface, iCollision, iKey))
		reach = std::max(reach, (corner - centre).norm());
	for (size_t index = 0; index < rules.size(); ++index) {
		const auto& rule = rules[index];
		if (!rule.collide)
			continue;
		for (const auto& point: renderer::findScatterObjects(iSurface, rule, centre, reach))
			if (point.scale >= rule.collideScale && findPlanetPatch(point.position, count) == iKey)
				objects.push_back({.rule = index, .point = point});
	}
	return objects;
}

auto castRayOnPlanet(const renderer::PlanetSurface& iSurface, const scene::component::PlanetCollision& iCollision,
					 const math::vec3d& iOrigin, const math::vec3d& iDirection, const double iDistance)
		-> std::optional<PlanetRayHit> {
	if (!(iDistance > 0.0))
		return std::nullopt;
	const double radius = iSurface.getSettings().radius;
	const double top = iSurface.getMaxSurfaceRadius() + 1.0;
	// The ray within the sphere holding the highest ground.
	const double along = iOrigin * iDirection;
	const double outer = along * along - (iOrigin.normSq() - top * top);
	if (outer < 0.0)
		return std::nullopt;
	const double root = std::sqrt(outer);
	const double start = std::max(0.0, -along - root);
	double end = std::min(iDistance, -along + root);
	// The ground never goes below the nearest sea surface: a ray reaching it has met the ground by then.
	const double lowest = iSurface.getMinSurfaceRadius();
	if (const double inner = along * along - (iOrigin.normSq() - lowest * lowest); inner >= 0.0) {
		if (const double enter = -along - std::sqrt(inner); enter >= 0.0)
			end = std::min(end, enter);
	}
	if (start > end)
		return std::nullopt;
	const auto pointAt = [&](const double iT) -> math::vec3d { return iOrigin + iDirection * iT; };
	double previous = start;
	if (clearance(iSurface, pointAt(previous)) <= 0.0)
		return std::nullopt;
	const auto collision = iCollision.clamped();
	const double cell =
			patchSideOf(radius, getPlanetPatchCount(radius, collision.patchSize)) / collision.patchResolution;
	const double step = std::max(cell, (end - start) / g_maxRaySteps);
	while (previous < end) {
		const double next = std::min(previous + step, end);
		if (clearance(iSurface, pointAt(next)) > 0.0) {
			previous = next;
			continue;
		}
		double above = previous;
		double below = next;
		for (uint32_t refine = 0; refine < g_rayRefineSteps; ++refine) {
			const double middle = (above + below) * 0.5;
			if (clearance(iSurface, pointAt(middle)) > 0.0)
				above = middle;
			else
				below = middle;
		}
		const math::vec3d point = pointAt(below);
		const math::vec3d direction = point.normalized();
		return PlanetRayHit{.distance = below,
							.point = groundPoint(iSurface, direction),
							.normal = iSurface.getGroundNormal(direction)};
	}
	return std::nullopt;
}

}// namespace owl::physics
