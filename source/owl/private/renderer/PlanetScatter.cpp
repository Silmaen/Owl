/**
 * @file PlanetScatter.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "renderer/PlanetScatter.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <vector>

namespace owl::renderer {

namespace {

// SplitMix64: a well mixed sequence from any seed.
struct ScatterRandom {
	uint64_t state = 0;

	auto next() -> uint64_t {
		state += 0x9e3779b97f4a7c15ULL;
		uint64_t z = state;
		z = (z ^ (z >> 30u)) * 0xbf58476d1ce4e5b9ULL;
		z = (z ^ (z >> 27u)) * 0x94d049bb133111ebULL;
		return z ^ (z >> 31u);
	}

	auto uniform() -> double { return static_cast<double>(next() >> 11u) * 0x1.0p-53; }
};

// Where the ground of a body can stand: the radii of its base shape and the heights its relief adds to them.
struct ScatterBounds {
	// Nearest and farthest radii of the base shape.
	double lowBase = 0.0;
	double highBase = 0.0;
	// Lowest and highest height the relief adds to the base radius.
	double lowHeight = 0.0;
	double highHeight = 0.0;
	// The surface giving the base radius in a direction; none for a sphere.
	const PlanetSurface* surface = nullptr;
};

// NOLINTNEXTLINE(misc-no-recursion) a quadtree walk, at most `g_planetMaxLevel` deep
void selectCell(const ScatterBounds& iBounds, const double iReach, const uint8_t iLevel, const math::vec3d& iEye,
				const PlanetChunkKey& iKey, std::vector<PlanetChunkKey>& oCells) {
	// Sized on the farthest radius: a cell of a free shape is never larger than that.
	const double size = getChunkSize(iKey, iBounds.highBase);
	const math::vec3d direction = getChunkDirection(iKey);
	const double relief = iBounds.highHeight - iBounds.lowHeight;
	const double middle = (iBounds.lowHeight + iBounds.highHeight) * 0.5;
	const double shapeSpan = iBounds.highBase - iBounds.lowBase;
	// Cheap first, the whole span of the shape and the relief; the base radius of the cell only for the nodes it keeps.
	const double shellCentre = (iBounds.lowBase + iBounds.highBase) * 0.5 + middle;
	if ((iEye - direction * shellCentre).norm() - size * 0.75 - (relief + shapeSpan) * 0.5 > iReach)
		return;
	if (iBounds.surface != nullptr) {
		// The relief across a cell, like the change of a free shape across it, is bounded by its size.
		const double base = iBounds.surface->getBaseRadius(direction);
		const double bound = size * 0.75 + std::min(relief, size) * 0.5 + std::min(shapeSpan, size) * 0.5;
		if ((iEye - direction * (base + middle)).norm() - bound > iReach)
			return;
	}
	if (iKey.level >= iLevel) {
		oCells.push_back(iKey);
		return;
	}
	const auto level = static_cast<uint8_t>(iKey.level + 1);
	for (uint32_t child = 0; child < 4; ++child)
		selectCell(iBounds, iReach, iLevel, iEye,
				   {.face = iKey.face, .level = level, .x = iKey.x * 2 + (child & 1u), .y = iKey.y * 2 + (child >> 1u)},
				   oCells);
}

void selectCells(const ScatterBounds& iBounds, const uint8_t iLevel, const double iReach, const math::vec3d& iEye,
				 std::vector<PlanetChunkKey>& oCells) {
	oCells.clear();
	// Out of reach of the highest ground: no cell at all.
	if (iEye.norm() - iBounds.highBase - iBounds.highHeight > iReach)
		return;
	for (uint8_t face = 0; face < g_planetFaces; ++face)
		selectCell(iBounds, iReach, iLevel, iEye, {.face = face, .level = 0, .x = 0, .y = 0}, oCells);
}

}// namespace

auto getScatterCellLevel(const PlanetSettings& iSettings, const PlanetScatterRule& iRule) -> uint8_t {
	const double distance = std::max(static_cast<double>(iRule.distance), 1.0);
	// A level-L node side is pi / 2 * radius / 2^L: half the distance at L = log2(pi * radius / distance).
	const double level = std::log2(std::numbers::pi * iSettings.radius / distance);
	return static_cast<uint8_t>(std::clamp(std::round(level), 0.0, static_cast<double>(g_planetMaxLevel)));
}

void selectScatterCells(const PlanetSettings& iSettings, const PlanetScatterRule& iRule, const math::vec3d& iEye,
						std::vector<PlanetChunkKey>& oCells) {
	const auto settings = iSettings.clamped();
	const double radius = settings.radius;
	// A sphere of the radius, its relief the height map and the detail noise; a free shape anywhere within its extent.
	const bool sphere = settings.shape.isSphere();
	const double top =
			static_cast<double>(settings.heightScale) * (1.0 + static_cast<double>(settings.detailAmplitude));
	const ScatterBounds bounds{.lowBase = sphere ? radius : radius * 0.01,
							   .highBase =
									   sphere ? radius : radius * static_cast<double>(settings.shape.getMaxExtent()),
							   .lowHeight = settings.seabed || !settings.hasSea() ? -top : 0.0,
							   .highHeight = top,
							   .surface = nullptr};
	selectCells(bounds, getScatterCellLevel(settings, iRule), static_cast<double>(std::max(iRule.distance, 0.f)), iEye,
				oCells);
}

void selectScatterCells(const PlanetSurface& iSurface, const PlanetScatterRule& iRule, const math::vec3d& iEye,
						std::vector<PlanetChunkKey>& oCells) {
	OWL_PROFILE_FUNCTION()

	const auto& settings = iSurface.getSettings();
	const bool sphere = settings.shape.isSphere();
	const ScatterBounds bounds{.lowBase = iSurface.getMinBaseRadius(),
							   .highBase = iSurface.getMaxBaseRadius(),
							   .lowHeight = iSurface.getMinSurfaceRadius() - iSurface.getMinBaseRadius(),
							   .highHeight = iSurface.getMaxSurfaceRadius() - iSurface.getMaxBaseRadius(),
							   .surface = sphere ? nullptr : &iSurface};
	selectCells(bounds, getScatterCellLevel(settings, iRule), static_cast<double>(std::max(iRule.distance, 0.f)), iEye,
				oCells);
}

auto scatterPlanetCell(const PlanetSurface& iSurface, const PlanetScatterRule& iRule, const PlanetChunkKey& iCell)
		-> std::vector<PlanetScatterPoint> {
	const auto& settings = iSurface.getSettings();
	const auto rule = iRule.clamped();
	std::vector<PlanetScatterPoint> points;
	if (rule.density <= 0.f || rule.mesh.empty())
		return points;
	ScatterRandom random{.state = rule.seed ^ (iCell.packed() * 0xd6e8feb86659fd93ULL)};
	const double size = getChunkSize(iCell, settings.radius);
	const double expected = static_cast<double>(rule.density) * size * size;
	auto count = static_cast<uint32_t>(std::min(expected, static_cast<double>(g_planetMaxScatterPerCell)));
	if (count < g_planetMaxScatterPerCell && random.uniform() < expected - static_cast<double>(count))
		++count;
	const double cells = std::ldexp(1.0, iCell.level);
	const double step = 2.0 / cells;
	const double u0 = -1.0 + step * static_cast<double>(iCell.x);
	const double v0 = -1.0 + step * static_cast<double>(iCell.y);
	const float sea = settings.seaLevel;
	points.reserve(count);
	for (uint32_t index = 0; index < count; ++index) {
		// Every candidate draws the same four numbers, kept or not, so a limit changes no other object.
		const double u = u0 + step * random.uniform();
		const double v = v0 + step * random.uniform();
		const auto yaw = static_cast<float>(random.uniform() * 2.0 * std::numbers::pi);
		const auto scaleMix = static_cast<float>(random.uniform());
		const math::vec3d direction = cubeToSphere(iCell.face, u, v);
		const float value = iSurface.getValue(direction);
		if (value <= sea && settings.hasSea())
			continue;
		const float altitude = sea < 1.f ? (value - sea) / (1.f - sea) : 0.f;
		if (altitude < rule.minAltitude || altitude > rule.maxAltitude)
			continue;
		const math::vec3d normal = iSurface.getGroundNormal(direction);
		const auto steepness = static_cast<float>(1.0 - std::clamp(normal * direction, -1.0, 1.0));
		if (steepness > rule.maxSlope)
			continue;
		if (!rule.layers.empty()) {
			const auto weights = computePlanetLayerWeights(
					settings, {.altitude = altitude,
							   .steepness = steepness,
							   .latitude = static_cast<float>(std::abs(direction.y())),
							   .biome = getPlanetRegionalNoise(settings, iSurface.getSeed(), direction),
							   .up = {static_cast<float>(direction.x()), static_cast<float>(direction.y()),
									  static_cast<float>(direction.z())}});
			const auto dominant = weights.dominant();
			if (!dominant.has_value() ||
				std::ranges::find(rule.layers, settings.layers[*dominant].name) == rule.layers.end())
				continue;
		}
		points.push_back({.position = direction * (iSurface.getBaseRadius(direction) + iSurface.getHeightOf(value)),
						  .up = normal,
						  .yaw = yaw,
						  .scale = rule.minScale + (rule.maxScale - rule.minScale) * scaleMix});
	}
	return points;
}

void getScatterAxes(const PlanetScatterPoint& iPoint, math::vec3d& oX, math::vec3d& oY, math::vec3d& oZ) {
	const double length = iPoint.up.norm();
	const math::vec3d up = length > 0.0 ? iPoint.up * (1.0 / length) : math::vec3d{0.0, 1.0, 0.0};
	const math::vec3d reference = std::abs(up.y()) < 0.9 ? math::vec3d{0.0, 1.0, 0.0} : math::vec3d{1.0, 0.0, 0.0};
	const math::vec3d east = (reference ^ up).normalized();
	const math::vec3d north = up ^ east;
	const auto yaw = static_cast<double>(iPoint.yaw);
	const math::vec3d xAxis = east * std::cos(yaw) + north * std::sin(yaw);
	const auto scale = static_cast<double>(iPoint.scale);
	oX = xAxis * scale;
	oY = up * scale;
	oZ = (xAxis ^ up) * scale;
}

auto findScatterObjects(const PlanetSurface& iSurface, const PlanetScatterRule& iRule, const math::vec3d& iPoint,
						const double iRadius) -> std::vector<PlanetScatterPoint> {
	OWL_PROFILE_FUNCTION()

	std::vector<PlanetScatterPoint> found;
	const double length = iPoint.norm();
	if (!(length > 0.0) || !(iRadius >= 0.0))
		return found;
	const auto& settings = iSurface.getSettings();
	const uint8_t level = getScatterCellLevel(settings, iRule);
	const double cellSize = getChunkSize({.face = 0, .level = level, .x = 0, .y = 0}, settings.radius);
	// Directions over the disc, closer than half a cell, give every cell that holds part of it.
	const math::vec3d up = iPoint * (1.0 / length);
	const math::vec3d reference = std::abs(up.y()) < 0.9 ? math::vec3d{0.0, 1.0, 0.0} : math::vec3d{1.0, 0.0, 0.0};
	const math::vec3d east = (reference ^ up).normalized();
	const math::vec3d north = up ^ east;
	constexpr int maxSteps = 32;
	const int steps = std::clamp(static_cast<int>(std::ceil(2.0 * iRadius / cellSize)), 1, maxSteps);
	const double spacing = iRadius / static_cast<double>(steps);
	const double cells = std::ldexp(1.0, level);
	std::vector<PlanetChunkKey> keys;
	for (int j = -steps; j <= steps; ++j) {
		for (int i = -steps; i <= steps; ++i) {
			const math::vec3d sample = (iPoint + east * (spacing * i) + north * (spacing * j)).normalized();
			const auto point = sphereToCube(sample);
			const auto column = static_cast<uint32_t>(std::clamp((point.u + 1.0) * 0.5 * cells, 0.0, cells - 1.0));
			const auto row = static_cast<uint32_t>(std::clamp((point.v + 1.0) * 0.5 * cells, 0.0, cells - 1.0));
			keys.push_back({.face = point.face, .level = level, .x = column, .y = row});
		}
	}
	std::ranges::sort(keys, {}, &PlanetChunkKey::packed);
	const auto [first, last] = std::ranges::unique(keys, {}, &PlanetChunkKey::packed);
	keys.erase(first, last);
	for (const auto& key: keys)
		for (const auto& object: scatterPlanetCell(iSurface, iRule, key))
			if ((object.position - iPoint).norm() <= iRadius)
				found.push_back(object);
	return found;
}

}// namespace owl::renderer
