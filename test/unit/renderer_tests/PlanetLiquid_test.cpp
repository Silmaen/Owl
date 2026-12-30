/**
 * @file PlanetLiquid_test.cpp
 * @author Silmaen
 * @date 22/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <renderer/PlanetTerrain.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

using namespace owl;
using namespace owl::renderer;

namespace {

auto flatSettings() -> PlanetSettings {
	PlanetSettings settings;
	settings.radius = 1000.0;
	settings.heightScale = 100.f;
	settings.seaLevel = 0.5f;
	settings.detailAmplitude = 0.f;
	settings.maxLevel = 6;
	settings.chunkResolution = 8;
	return settings;
}

auto uniformMap(const float iValue) -> PlanetHeightMap {
	return {.size = {4, 4}, .values = std::vector<float>(16, iValue), .packed = {}};
}

// A river along the equator of the +Z face, from 30 degrees west to 30 degrees east.
auto equatorRiver(const std::string& iLiquid) -> PlanetRiverPath {
	PlanetRiverPath river{.points = {}, .width = 20.f, .depth = 10.f, .falloff = 10.f, .fill = 0.8f, .liquid = iLiquid};
	for (int index = -3; index <= 3; ++index)
		river.points.push_back(math::vec3d{0.1 * static_cast<double>(index), 0.0, 1.0}.normalized());
	return river;
}

}// namespace

TEST(PlanetLiquid, ThePresetsAreNamedAndDiffer) {
	const auto water = PlanetLiquid::preset(PlanetLiquidPreset::Water);
	const auto lava = PlanetLiquid::preset(PlanetLiquidPreset::Lava);
	const auto methane = PlanetLiquid::preset(PlanetLiquidPreset::Methane);
	const auto acid = PlanetLiquid::preset(PlanetLiquidPreset::Acid);
	EXPECT_EQ(water, PlanetLiquid{});
	EXPECT_EQ(lava.name, "lava");
	EXPECT_EQ(methane.name, "methane");
	EXPECT_EQ(acid.name, "acid");
	EXPECT_GT(lava.emission, 0.f);
	EXPECT_FLOAT_EQ(water.emission, 0.f);
	EXPECT_GT(lava.density, water.density);
	EXPECT_LT(methane.density, water.density);
	EXPECT_EQ(lava, lava.clamped());
}

TEST(PlanetLiquid, TheSeaTakesItsNamedLiquidElseTheFirstElseWater) {
	PlanetSettings settings;
	EXPECT_EQ(settings.getSeaLiquid().name, "water");
	settings.liquids.push_back(PlanetLiquid::preset(PlanetLiquidPreset::Lava));
	EXPECT_EQ(settings.findLiquid("lava"), 1);
	EXPECT_EQ(settings.findLiquid("mud"), -1);
	settings.seaLiquid = "lava";
	EXPECT_EQ(settings.getSeaLiquid().name, "lava");
	settings.seaLiquid = "mud";
	EXPECT_EQ(settings.getSeaLiquid().name, "water");
	settings.liquids.clear();
	EXPECT_EQ(settings.getSeaLiquid(), PlanetLiquid{});
}

TEST(PlanetLiquid, ALiquidIsClamped) {
	PlanetLiquid liquid;
	liquid.depth = -4.f;
	liquid.emission = -1.f;
	liquid.roughness = 5.f;
	liquid.fogDensity = std::numeric_limits<float>::quiet_NaN();
	liquid.deepColor = {2.f, -1.f, 0.5f};
	const auto clamped = liquid.clamped();
	EXPECT_FLOAT_EQ(clamped.depth, 0.01f);
	EXPECT_FLOAT_EQ(clamped.emission, 0.f);
	EXPECT_FLOAT_EQ(clamped.roughness, 1.f);
	EXPECT_FLOAT_EQ(clamped.fogDensity, PlanetLiquid{}.fogDensity);
	EXPECT_EQ(clamped.deepColor, (math::vec3{1.f, 0.f, 0.5f}));
}

TEST(PlanetLiquid, TheLiquidTableHoldsTheWavesTheSeaAndEachLiquid) {
	auto settings = flatSettings();
	settings.waves = true;
	settings.waveHeight = 0.5f;
	settings.waveLength = 20.f;
	settings.foamDepth = 2.f;
	settings.seabed = true;
	settings.liquids.push_back(PlanetLiquid::preset(PlanetLiquidPreset::Lava));
	settings.seaLiquid = "lava";
	const auto table = buildPlanetLiquidTable(settings);
	EXPECT_FLOAT_EQ(table[0], 0.5f);
	EXPECT_FLOAT_EQ(table[1], 20.f);
	EXPECT_FLOAT_EQ(table[2], 2.f);
	EXPECT_FLOAT_EQ(table[3], 1.f);
	EXPECT_FLOAT_EQ(table[4], 1.f);// the sea is the second liquid
	EXPECT_FLOAT_EQ(table[5], 100.f);
	EXPECT_FLOAT_EQ(table[6], 1.f);
	// The second liquid starts at texel 6: shallow colour and depth, deep colour and roughness, emission, fog.
	const auto lava = PlanetLiquid::preset(PlanetLiquidPreset::Lava);
	EXPECT_FLOAT_EQ(table[24], lava.shallowColor.x());
	EXPECT_FLOAT_EQ(table[27], lava.depth);
	EXPECT_FLOAT_EQ(table[31], lava.roughness);
	EXPECT_GT(table[32], table[34]);// orange glow: more red than blue
	EXPECT_FLOAT_EQ(table[35], lava.flowSpeed);
	EXPECT_FLOAT_EQ(table[39], lava.fogDensity);
	EXPECT_EQ(g_planetLayerTableWidth, g_planetLiquidTableStart + g_planetLiquidTableWidth);
}

TEST(PlanetLiquid, ASeabedKeepsTheReliefBelowTheSea) {
	auto settings = flatSettings();
	const PlanetSurface flat{settings, uniformMap(0.3f), 1};
	EXPECT_NEAR(flat.getSurfaceRadius({0.0, 1.0, 0.0}), 1000.0, 1e-9);
	settings.seabed = true;
	const PlanetSurface floor{settings, uniformMap(0.3f), 1};
	EXPECT_NEAR(floor.getHeightOf(0.3f), -20.0, 1e-4);
	EXPECT_NEAR(floor.getSurfaceRadius({0.0, 1.0, 0.0}), 980.0, 1e-3);
	EXPECT_NEAR(floor.getHeightOf(0.8f), 30.0, 1e-4);
}

TEST(PlanetLiquid, TheSeaOverASeabedIsAMeshOfItsOwnAtTheSeaRadius) {
	auto settings = flatSettings();
	settings.ocean = true;
	const PlanetChunkKey key{.face = 4, .level = 0, .x = 0, .y = 0};
	const PlanetSurface flattened{settings, uniformMap(0.3f), 1};
	EXPECT_FALSE(flattened.hasLiquidMeshes());
	EXPECT_TRUE(buildPlanetChunk(flattened, key).liquidIndices.empty());
	settings.seabed = true;
	const PlanetSurface surface{settings, uniformMap(0.3f), 1};
	ASSERT_TRUE(surface.hasLiquidMeshes());
	const auto chunk = buildPlanetChunk(surface, key);
	ASSERT_FALSE(chunk.liquidIndices.empty());
	EXPECT_EQ(chunk.liquidIndices.size(), size_t{6} * 8 * 8);
	EXPECT_EQ(chunk.liquidVertices.size(), size_t{9} * 9);
	for (const auto& vertex: chunk.liquidVertices) {
		const math::vec3d position = chunk.center + math::vec3d{static_cast<double>(vertex.position.x()),
																static_cast<double>(vertex.position.y()),
																static_cast<double>(vertex.position.z())};
		EXPECT_NEAR(position.norm(), 1000.0, 1e-2);
		EXPECT_NEAR(vertex.uv.x(), 20.f, 1e-2f);// 20 m of water over the floor
		EXPECT_FLOAT_EQ(vertex.uv.y(), 0.f);
	}
	EXPECT_LT(chunk.radiusRange.y(), 1000.0);
}

TEST(PlanetLiquid, ARiverCarvesItsBedAndLeavesTheGroundAwayFromIt) {
	auto settings = flatSettings();
	const PlanetSurface plain{settings, uniformMap(0.8f), 1};
	const PlanetSurface carved{settings, uniformMap(0.8f), 1, {equatorRiver("water")}};
	const math::vec3d onBed = math::vec3d{0.05, 0.0, 1.0}.normalized();
	const math::vec3d onBank = math::vec3d{0.05, 15.0 / 1000.0, 1.0}.normalized();
	const math::vec3d away = math::vec3d{0.05, 0.3, 1.0}.normalized();
	EXPECT_NEAR(plain.getSurfaceRadius(onBed) - carved.getSurfaceRadius(onBed), 10.0, 1e-2);
	const double bank = plain.getSurfaceRadius(onBank) - carved.getSurfaceRadius(onBank);
	EXPECT_GT(bank, 0.5);
	EXPECT_LT(bank, 9.5);
	EXPECT_NEAR(plain.getSurfaceRadius(away), carved.getSurfaceRadius(away), 1e-9);
	const auto sample = carved.sampleRivers(onBed);
	EXPECT_EQ(sample.liquid, 0);
	EXPECT_FLOAT_EQ(sample.weight, 1.f);
	EXPECT_FLOAT_EQ(sample.fill, 0.8f);
	EXPECT_EQ(carved.sampleRivers(away).liquid, -1);
	EXPECT_EQ(carved.getRivers().size(), 1u);
}

TEST(PlanetLiquid, ALongWindingRiverIsSampledAsTheSumOfItsSegments) {
	auto river = equatorRiver("water");
	river.points.clear();
	for (int index = 0; index < 60; ++index) {
		const double along = 0.02 * index;
		river.points.push_back(math::vec3d{along - 0.6, 0.15 * std::sin(along * 14.0), 1.0}.normalized());
	}
	// The same path as one river for each segment: the deepest bed of them all.
	std::vector<PlanetRiverPath> pieces;
	for (size_t index = 1; index < river.points.size(); ++index) {
		pieces.push_back(river);
		pieces.back().points = {river.points[index - 1], river.points[index]};
	}
	const PlanetSurface whole{flatSettings(), uniformMap(0.8f), 1, {river}};
	const PlanetSurface cut{flatSettings(), uniformMap(0.8f), 1, pieces};
	size_t wet = 0;
	for (int row = -40; row <= 40; ++row) {
		for (int column = -70; column <= 70; ++column) {
			const math::vec3d direction = math::vec3d{0.01 * column, 0.005 * row, 1.0}.normalized();
			const auto sample = whole.sampleRivers(direction);
			EXPECT_FLOAT_EQ(sample.carve, cut.sampleRivers(direction).carve);
			wet += sample.carve > 0.f ? 1u : 0u;
		}
	}
	EXPECT_GT(wet, 100u);
}

TEST(PlanetLiquid, AFilledRiverHasALiquidMeshAndADryOneNone) {
	auto settings = flatSettings();
	settings.chunkResolution = 32;
	const PlanetChunkKey key{.face = 4, .level = 3, .x = 4, .y = 4};
	const PlanetSurface dry{settings, uniformMap(0.8f), 1, {equatorRiver("")}};
	EXPECT_FALSE(dry.hasLiquidMeshes());
	EXPECT_TRUE(buildPlanetChunk(dry, key).liquidIndices.empty());
	const PlanetSurface filled{settings, uniformMap(0.8f), 1, {equatorRiver("water")}};
	ASSERT_TRUE(filled.hasLiquidMeshes());
	const auto chunk = buildPlanetChunk(filled, key);
	ASSERT_FALSE(chunk.liquidIndices.empty());
	// The deepest liquid is 80 % of the bed: 8 m.
	float deepest = 0.f;
	for (const auto& vertex: chunk.liquidVertices) deepest = std::max(deepest, vertex.uv.x());
	EXPECT_NEAR(deepest, 8.f, 0.1f);
	// The dry ring of the shore sits at the level of the liquid, its depth below the ground negative.
	const auto radiusOf = [&chunk](const math::vec3& iPosition) -> double {
		return (math::vec3d{static_cast<double>(iPosition.x()), static_cast<double>(iPosition.y()),
							static_cast<double>(iPosition.z())} +
				chunk.center)
				.norm();
	};
	double surface = 0.0;
	for (const auto& vertex: chunk.liquidVertices)
		if (vertex.uv.x() > 1.f)
			surface = std::max(surface, radiusOf(vertex.position));
	size_t shore = 0;
	for (const auto& vertex: chunk.liquidVertices) {
		if (vertex.uv.x() >= 0.f)
			continue;
		++shore;
		EXPECT_NEAR(radiusOf(vertex.position), surface, 0.5);
	}
	EXPECT_GT(shore, 0u);
}

TEST(PlanetLiquid, ARiverUnderTheSeaLevelLeavesItToTheSea) {
	auto settings = flatSettings();
	const PlanetChunkKey key{.face = 4, .level = 3, .x = 4, .y = 4};
	const PlanetSurface low{settings, uniformMap(0.45f), 1, {equatorRiver("water")}};
	EXPECT_TRUE(buildPlanetChunk(low, key).liquidIndices.empty());
}

TEST(PlanetLiquid, TheTerrainKeepsItsChunksOnlyWhileTheRiversStay) {
	auto settings = flatSettings();
	const auto map = uniformMap(0.8f);
	PlanetTerrain terrain;
	terrain.setSurface(mkShared<const PlanetSurface>(settings, map, 1));
	const auto rivers = std::vector{equatorRiver("water")};
	const auto withRiver = mkShared<const PlanetSurface>(settings, map, 1, rivers);
	terrain.setSurface(withRiver);
	EXPECT_EQ(terrain.getSurface(), withRiver);
	auto recoloured = settings;
	recoloured.liquids.front().deepColor = {0.f, 0.f, 0.f};
	recoloured.waves = true;
	const auto same = mkShared<const PlanetSurface>(recoloured, map, 1, rivers);
	terrain.setSurface(same);
	EXPECT_EQ(terrain.getSurface(), same);
}
