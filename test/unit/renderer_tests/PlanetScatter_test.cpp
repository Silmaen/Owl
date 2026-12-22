/**
 * @file PlanetScatter_test.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <renderer/PlanetScatter.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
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
	for (const auto& cell: cells) {
		EXPECT_EQ(cell.level, level);
		EXPECT_LT((getChunkDirection(cell) * settings.radius - math::vec3d{0.0, 2010.0, 0.0}).norm(), 400.0);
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
								 .maxScale = 1.f};
	const auto clamped = rule.clamped();
	EXPECT_FLOAT_EQ(clamped.density, 0.f);
	EXPECT_LE(clamped.minAltitude, clamped.maxAltitude);
	EXPECT_LE(clamped.minScale, clamped.maxScale);
	PlanetSettings settings;
	settings.scatter.assign(20, rule);
	EXPECT_EQ(settings.clamped().scatter.size(), g_planetMaxScatterRules);
}
