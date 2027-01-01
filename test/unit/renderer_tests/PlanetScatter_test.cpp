/**
 * @file PlanetScatter_test.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <renderer/PlanetScatter.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <thread>
#include <vector>

using namespace owl;
using namespace owl::renderer;

namespace {

auto hillySettings() -> PlanetSettings {
	PlanetSettings settings;
	settings.radius = 2000.0;
	settings.heightScale = 120.f;
	settings.seaLevel = 0.2f;
	settings.detailAmplitude = 0.3f;
	settings.detailFrequency = 30.f;
	return settings;
}

auto rockRule() -> PlanetScatterRule {
	return {.mesh = "meshes/rock.glb", .density = 0.01f, .layers = {}, .distance = 200.f, .seed = 5};
}

}// namespace

TEST(PlanetScatter, TheCellsSurroundTheEyeAtTheLevelOfTheRule) {
	const auto settings = hillySettings();
	const auto rule = rockRule();
	const uint8_t level = getScatterCellLevel(settings, rule);
	// pi * 2000 / 200 is about 31, its log2 about 5.
	EXPECT_EQ(level, 5);
	std::vector<PlanetChunkKey> cells;
	selectScatterCells(settings, rule, {0.0, 2010.0, 0.0}, cells);
	ASSERT_FALSE(cells.empty());
	// Within the distance of the eye, the size of a cell and the highest relief.
	const double cellSize = getChunkSize({.face = 0, .level = level, .x = 0, .y = 0}, settings.radius);
	const auto relief = static_cast<double>(settings.heightScale * (1.f + settings.detailAmplitude));
	for (const auto& cell: cells) {
		EXPECT_EQ(cell.level, level);
		EXPECT_LT((getChunkDirection(cell) * settings.radius - math::vec3d{0.0, 2010.0, 0.0}).norm(),
				  200.0 + cellSize + relief);
	}
	// Far above the ground, no cell is within reach.
	selectScatterCells(settings, rule, {0.0, 9000.0, 0.0}, cells);
	EXPECT_TRUE(cells.empty());
}

TEST(PlanetScatter, TheObjectsOfACellAreTheSameOnEveryRunAndOnTheLand) {
	const PlanetSurface surface{hillySettings(), {}, 3};
	const auto rule = rockRule();
	std::vector<PlanetChunkKey> cells;
	selectScatterCells(surface.getSettings(), rule, {0.0, 2010.0, 0.0}, cells);
	ASSERT_FALSE(cells.empty());
	size_t total = 0;
	for (const auto& cell: cells) {
		const auto first = scatterPlanetCell(surface, rule, cell);
		const auto second = scatterPlanetCell(surface, rule, cell);
		ASSERT_EQ(first.size(), second.size());
		for (size_t index = 0; index < first.size(); ++index) {
			EXPECT_EQ(first[index].position, second[index].position);
			EXPECT_FLOAT_EQ(first[index].yaw, second[index].yaw);
			const math::vec3d direction = first[index].position.normalized();
			EXPECT_NEAR(first[index].position.norm(), surface.getSurfaceRadius(direction), 1e-6);
			EXPECT_GT(surface.getValue(direction), surface.getSettings().seaLevel);
			EXPECT_GE(first[index].scale, rule.minScale);
			EXPECT_LE(first[index].scale, rule.maxScale);
		}
		total += first.size();
	}
	EXPECT_GT(total, 0u);
	auto reseeded = rule;
	reseeded.seed = 6;
	const auto other = scatterPlanetCell(surface, reseeded, cells.front());
	const auto base = scatterPlanetCell(surface, rule, cells.front());
	EXPECT_TRUE(other.empty() || base.empty() || other.front().position != base.front().position);
}

TEST(PlanetScatter, TheLimitsKeepTheObjectsOffSteepHighAndMaskedGround) {
	const PlanetSurface surface{hillySettings(), {}, 3};
	auto rule = rockRule();
	rule.density = 0.05f;
	std::vector<PlanetChunkKey> cells;
	selectScatterCells(surface.getSettings(), rule, {0.0, 2010.0, 0.0}, cells);
	ASSERT_FALSE(cells.empty());
	const auto countAll = [&](const PlanetScatterRule& iRule) -> size_t {
		size_t count = 0;
		for (const auto& cell: cells) count += scatterPlanetCell(surface, iRule, cell).size();
		return count;
	};
	const size_t all = countAll(rule);
	auto flat = rule;
	flat.maxSlope = 0.01f;
	auto low = rule;
	low.maxAltitude = 0.3f;
	auto none = rule;
	none.layers = {"lava"};
	EXPECT_LT(countAll(flat), all);
	EXPECT_LT(countAll(low), all);
	EXPECT_EQ(countAll(none), 0u);
	for (const auto& cell: cells) {
		for (const auto& point: scatterPlanetCell(surface, flat, cell)) {
			const math::vec3d direction = point.position.normalized();
			EXPECT_LE(1.0 - point.up * direction, 0.01 + 1e-6);
		}
	}
	auto empty = rule;
	empty.mesh.clear();
	EXPECT_TRUE(scatterPlanetCell(surface, empty, cells.front()).empty());
}

TEST(PlanetScatter, TheRulesAreClamped) {
	const PlanetScatterRule rule{.mesh = "m.glb",
								 .density = -1.f,
								 .minAltitude = 0.8f,
								 .maxAltitude = 0.2f,
								 .layers = {},
								 .minScale = 3.f,
								 .maxScale = 1.f,
								 .impostorDistance = -5.f,
								 .groundColor = {2.f, -1.f, 0.5f},
								 .groundRoughness = 4.f,
								 .groundCover = 3.f};
	const auto clamped = rule.clamped();
	EXPECT_FLOAT_EQ(clamped.density, 0.f);
	EXPECT_LE(clamped.minAltitude, clamped.maxAltitude);
	EXPECT_LE(clamped.minScale, clamped.maxScale);
	EXPECT_FLOAT_EQ(clamped.impostorDistance, 0.f);
	EXPECT_EQ(clamped.groundColor, (math::vec3{1.f, 0.f, 0.5f}));
	EXPECT_FLOAT_EQ(clamped.groundRoughness, 1.f);
	EXPECT_FLOAT_EQ(clamped.groundCover, 1.f);
	PlanetSettings settings;
	settings.scatter.assign(20, rule);
	EXPECT_EQ(settings.clamped().scatter.size(), g_planetMaxScatterRules);
}

TEST(PlanetScatter, TheCoverTableHoldsTheRulesThatCoverTheGround) {
	auto settings = hillySettings();
	settings.ocean = true;
	settings.scatter = {rockRule(), rockRule(), rockRule(), rockRule()};
	// Off by default: no cover, an empty table but for its flags.
	EXPECT_FALSE(hasPlanetGroundCover(settings));
	EXPECT_FLOAT_EQ(buildPlanetCoverTable(settings)[0], 0.f);
	// Rules that place nothing cover nothing: no mesh, no layer of their names.
	settings.scatter[0].mesh.clear();
	settings.scatter[0].groundCover = 1.f;
	settings.scatter[1].layers = {"lava"};
	settings.scatter[1].groundCover = 1.f;
	EXPECT_FALSE(hasPlanetGroundCover(settings));
	auto& forest = settings.scatter[3];
	forest.minAltitude = 0.1f;
	forest.maxAltitude = 0.6f;
	forest.maxSlope = 0.3f;
	forest.layers = {settings.layers[0].name, settings.layers[3].name};
	forest.groundColor = {0.1f, 0.3f, 0.2f};
	forest.groundRoughness = 0.7f;
	forest.groundCover = 0.8f;
	EXPECT_TRUE(hasPlanetGroundCover(settings));
	const auto table = buildPlanetCoverTable(settings);
	EXPECT_FLOAT_EQ(table[0], 1.f);
	EXPECT_FLOAT_EQ(table[1], 1.f);
	EXPECT_FLOAT_EQ(table[2], 1.f);
	const std::vector<float> expected{0.1f, 0.3f, 0.2f, 0.8f, 0.1f, 0.6f, 0.3f, 200.f, 0.7f, 9.f, 0.f, 0.f};
	for (size_t index = 0; index < expected.size(); ++index)
		EXPECT_FLOAT_EQ(table[4 + index], expected[index]) << index;
	// On any layer of a body without a sea.
	settings.ocean = false;
	settings.seaLiquid.clear();
	forest.layers.clear();
	const auto dry = buildPlanetCoverTable(settings);
	EXPECT_FLOAT_EQ(dry[1], 0.f);
	EXPECT_FLOAT_EQ(dry[2], 0.f);
	EXPECT_FLOAT_EQ(dry[13], 0.f);
}

TEST(PlanetScatter, ObjectAxesAreOrthogonalAndScaled) {
	const PlanetScatterPoint point{.position = {0.0, 10.0, 0.0},
								   .up = math::vec3d{0.2, 1.0, 0.1}.normalized(),
								   .yaw = 0.7f,
								   .scale = 2.5f};
	math::vec3d axisX;
	math::vec3d axisY;
	math::vec3d axisZ;
	getScatterAxes(point, axisX, axisY, axisZ);
	EXPECT_NEAR(axisX.norm(), 2.5, 1e-9);
	EXPECT_NEAR(axisZ.norm(), 2.5, 1e-9);
	EXPECT_NEAR((axisY * (1.0 / 2.5) - point.up).norm(), 0.0, 1e-9);
	EXPECT_NEAR(axisX * axisY, 0.0, 1e-9);
	EXPECT_NEAR(axisX * axisZ, 0.0, 1e-9);
	EXPECT_NEAR(((axisX ^ axisY) * (1.0 / 2.5) - axisZ).norm(), 0.0, 1e-9);
}

TEST(PlanetScatter, TheObjectsNearAPointAreThoseOfTheCellsAroundIt) {
	const PlanetSurface surface{hillySettings(), {}, 3};
	const auto rule = rockRule();
	const math::vec3d site{0.0, surface.getSurfaceRadius({0.0, 1.0, 0.0}), 0.0};
	const auto near = findScatterObjects(surface, rule, site, 150.0);
	ASSERT_FALSE(near.empty());
	for (const auto& object: near) EXPECT_LE((object.position - site).norm(), 150.0);
	std::vector<PlanetChunkKey> cells;
	selectScatterCells(surface.getSettings(), rule, site, cells);
	size_t within = 0;
	for (const auto& cell: cells)
		for (const auto& object: scatterPlanetCell(surface, rule, cell))
			if ((object.position - site).norm() <= 150.0)
				++within;
	EXPECT_EQ(near.size(), within);
	EXPECT_TRUE(findScatterObjects(surface, rule, site, -1.0).empty());
}

TEST(PlanetScatter, ASmallFreeShapeSelectsOnlyTheCellsNearTheEye) {
	auto settings = hillySettings();
	settings.radius = 7000.0;
	settings.heightScale = 1000.f;
	settings.seaLevel = 0.f;
	settings.detailAmplitude = 0.01f;
	settings.shape.kind = PlanetShapeKind::Ellipsoid;
	settings.shape.axes = {1.f, 0.7f, 0.6f};
	settings.shape.noiseAmplitude = 0.1f;
	const PlanetSurface surface{settings, {}, 62};
	const PlanetScatterRule pebbles{.mesh = "meshes/pebble.glb",
									.density = 0.02f,
									.layers = {},
									.distance = 70.f,
									.seed = 3};
	const math::vec3d up{0.0, 0.0, 1.0};
	const math::vec3d ground = up * surface.getSurfaceRadius(up);
	std::vector<PlanetChunkKey> cells;
	// A tenth of a radius over the ground: beyond the reach of the rule, no cell.
	selectScatterCells(surface, pebbles, ground + up * 700.0, cells);
	EXPECT_TRUE(cells.empty());
	// On the ground, a few cells around the eye, each at the base radius in its direction.
	selectScatterCells(surface, pebbles, ground + up * 2.0, cells);
	ASSERT_FALSE(cells.empty());
	EXPECT_LT(cells.size(), 200u);
	const double cellSize =
			getChunkSize({.face = 0, .level = cells.front().level, .x = 0, .y = 0}, surface.getMaxBaseRadius());
	for (const auto& cell: cells) {
		const math::vec3d direction = getChunkDirection(cell);
		EXPECT_LT((direction * surface.getBaseRadius(direction) - ground).norm(), 70.0 + cellSize + 1100.0);
	}
	// The objects of the cells near the eye are those found around it.
	size_t placed = 0;
	for (const auto& cell: cells)
		for (const auto& point: scatterPlanetCell(surface, pebbles, cell))
			placed += (point.position - ground).norm() <= 70.0 ? 1u : 0u;
	EXPECT_EQ(placed, findScatterObjects(surface, pebbles, ground, 70.0).size());
}

TEST(PlanetScatter, TheCellsOfHighGroundStandAtItsHeight) {
	auto settings = hillySettings();
	settings.radius = 60000.0;
	settings.heightScale = 10000.f;
	settings.seaLevel = 0.f;
	settings.detailAmplitude = 0.01f;
	// A plateau ten kilometres high, a hundred times the reach of the rule.
	const PlanetSurface surface{settings, {.size = {4, 4}, .values = std::vector<float>(16, 1.f), .packed = {}}, 3};
	auto rule = rockRule();
	rule.distance = 100.f;
	const math::vec3d up = math::vec3d{0.3, 1.0, 0.2}.normalized();
	const math::vec3d eye = up * (surface.getSurfaceRadius(up) + 2.0);
	std::vector<PlanetChunkKey> cells;
	selectScatterCells(surface, rule, eye, cells);
	EXPECT_LT(cells.size(), 100u);
	size_t placed = 0;
	for (const auto& cell: cells)
		for (const auto& point: getScatterCell(surface, rule, cell)->points)
			placed += (point.position - eye).norm() <= 100.0 ? 1u : 0u;
	const auto around = findScatterObjects(surface, rule, eye, 100.0);
	EXPECT_FALSE(around.empty());
	EXPECT_EQ(placed, around.size());
	// A margin selects more cells, holding those of an eye that moved by less.
	std::vector<PlanetChunkKey> wider;
	selectScatterCells(surface, rule, eye, wider, 20.0);
	const math::vec3d moved = eye + (up ^ math::vec3d{1.0, 0.0, 0.0}).normalized() * 19.0;
	selectScatterCells(surface, rule, moved, cells);
	for (const auto& cell: cells) EXPECT_TRUE(std::ranges::contains(wider, cell.packed(), &PlanetChunkKey::packed));
}

TEST(PlanetScatter, ACellIsPlacedOnceAndSharedByTheRulesPlacingTheSame) {
	const PlanetSurface surface{hillySettings(), {}, 3};
	const auto rule = rockRule();
	std::vector<PlanetChunkKey> cells;
	selectScatterCells(surface, rule, {0.0, surface.getSurfaceRadius({0.0, 1.0, 0.0}), 0.0}, cells);
	ASSERT_FALSE(cells.empty());
	EXPECT_EQ(findScatterCell(surface, rule, cells.front()), nullptr);
	std::vector<shared<const PlanetScatterCell>> found(4);
	{
		std::vector<std::jthread> threads;
		for (auto& result: found)
			threads.emplace_back([&]() -> void { result = getScatterCell(surface, rule, cells.front()); });
	}
	for (const auto& cell: found) EXPECT_EQ(cell, found.front());
	auto solid = rule;
	solid.collide = true;
	solid.castShadows = false;
	solid.impostorDistance = 50.f;
	solid.groundCover = 0.5f;
	EXPECT_EQ(findScatterCell(surface, solid, cells.front()), found.front());
	auto reseeded = rule;
	reseeded.seed = 6;
	EXPECT_EQ(findScatterCell(surface, reseeded, cells.front()), nullptr);
}

TEST(PlanetScatter, TheInstancesOfACellStandWhereItsObjectsDo) {
	const PlanetSurface surface{hillySettings(), {}, 3};
	const auto rule = rockRule();
	std::vector<PlanetChunkKey> cells;
	selectScatterCells(surface, rule, {0.0, surface.getSurfaceRadius({0.0, 1.0, 0.0}), 0.0}, cells);
	size_t checked = 0;
	for (const auto& key: cells) {
		const auto cell = getScatterCell(surface, rule, key);
		ASSERT_EQ(cell->instances.size(), cell->points.size());
		for (size_t index = 0; index < cell->points.size(); ++index, ++checked) {
			const auto& offset = cell->instances[index].offset;
			const math::vec3d place =
					cell->centre + math::vec3d{static_cast<double>(offset.x()), static_cast<double>(offset.y()),
											   static_cast<double>(offset.z())};
			EXPECT_NEAR((place - cell->points[index].position).norm(), 0.0, 1e-3);
			EXPECT_LE((cell->points[index].position - cell->centre).norm(), cell->extent);
			EXPECT_NEAR(cell->instances[index].axes[1].norm(), cell->points[index].scale, 1e-4f);
		}
	}
	EXPECT_GT(checked, 0u);
}
