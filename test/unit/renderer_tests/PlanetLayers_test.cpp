/**
 * @file PlanetLayers_test.cpp
 * @author Silmaen
 * @date 22/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <renderer/PlanetTerrain.h>

#include <magic_enum/magic_enum.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

using namespace owl;
using namespace owl::renderer;

namespace {

auto weightSum(const PlanetLayerWeights& iWeights) -> float {
	float sum = iWeights.sea;
	for (const float weight: iWeights.layers) sum += weight;
	return sum;
}

// Weight of the layer of a name.
auto weightOf(const PlanetSettings& iSettings, const PlanetLayerWeights& iWeights, const std::string_view iName)
		-> float {
	const auto index = findPlanetLayer(iSettings, iName);
	return index.has_value() ? iWeights.layers[*index] : -1.f;
}

auto weightAt(const PlanetSettings& iSettings, const std::string_view iName, const PlanetLayerInput& iInput) -> float {
	return weightOf(iSettings, computePlanetLayerWeights(iSettings, iInput), iName);
}

auto namedLayer(const std::string_view iName) -> PlanetLayer {
	PlanetLayer layer;
	layer.name = iName;
	return layer;
}

auto rule(const std::array<float, size_t{4} * g_planetLayerRulesWidth>& iRules, const size_t iLayer,
		  const size_t iTexel, const size_t iChannel) -> float {
	return iRules[(2 + iLayer * g_planetLayerRuleTexels + iTexel) * 4 + iChannel];
}

}// namespace

TEST(PlanetLayers, TheDefaultLayersAreTheTemperatePreset) {
	const PlanetSettings settings;
	ASSERT_EQ(settings.layers.size(), 4u);
	EXPECT_EQ(settings.layers, makePlanetBiomeLayers(PlanetBiome::Temperate));
	for (const auto* name: {"grass", "sand", "snow", "rock"}) EXPECT_TRUE(findPlanetLayer(settings, name).has_value());
	EXPECT_FALSE(findPlanetLayer(settings, "lava").has_value());
}

TEST(PlanetLayers, EveryBiomePresetHasNamedLayersWithinTheLimit) {
	for (const auto biome: magic_enum::enum_values<PlanetBiome>()) {
		const auto layers = makePlanetBiomeLayers(biome);
		EXPECT_GE(layers.size(), 2u) << magic_enum::enum_name(biome);
		EXPECT_LE(layers.size(), g_planetMaxLayers);
		for (const auto& layer: layers) {
			EXPECT_FALSE(layer.name.empty());
			EXPECT_EQ(layer, layer.clamped()) << layer.name;
		}
	}
	EXPECT_NE(makePlanetBiomeLayers(PlanetBiome::Desert), makePlanetBiomeLayers(PlanetBiome::Airless));
}

TEST(PlanetLayers, TheWeightsSumToOneEverywhere) {
	for (const auto biome: magic_enum::enum_values<PlanetBiome>()) {
		PlanetSettings settings;
		settings.layers = makePlanetBiomeLayers(biome);
		for (float altitude = -0.2f; altitude <= 1.f; altitude += 0.05f)
			for (float steepness = 0.f; steepness <= 1.f; steepness += 0.1f)
				for (float latitude = 0.f; latitude <= 1.f; latitude += 0.25f)
					for (float biomeNoise = 0.f; biomeNoise <= 1.f; biomeNoise += 0.5f) {
						const auto weights = computePlanetLayerWeights(settings, {.altitude = altitude,
																				  .steepness = steepness,
																				  .latitude = latitude,
																				  .biome = biomeNoise});
						EXPECT_NEAR(weightSum(weights), 1.f, 1e-5f);
						for (const float weight: weights.layers) {
							EXPECT_GE(weight, 0.f);
							EXPECT_LE(weight, 1.f + 1e-6f);
						}
					}
	}
}

TEST(PlanetLayers, TheSeaIsBelowTheSeaLevel) {
	const auto weights = computePlanetLayerWeights(PlanetSettings{}, {.altitude = -0.1f, .steepness = 0.9f});
	EXPECT_FLOAT_EQ(weights.sea, 1.f);
	EXPECT_FALSE(weights.dominant().has_value());
	EXPECT_FLOAT_EQ(computePlanetLayerWeights(PlanetSettings{}, {.altitude = 0.f}).sea, 1.f);
}

TEST(PlanetLayers, SteepGroundIsRock) {
	const PlanetSettings settings;
	EXPECT_GT(weightAt(settings, "rock", {.altitude = 0.4f, .steepness = 0.8f}), 0.99f);
	EXPECT_GT(weightAt(settings, "rock", {.altitude = 0.95f, .steepness = 0.8f}), 0.99f);
	const auto weights = computePlanetLayerWeights(settings, {.altitude = 0.4f, .steepness = 0.8f});
	EXPECT_EQ(weights.dominant(), findPlanetLayer(settings, "rock"));
}

TEST(PlanetLayers, HighAndFlatGroundIsSnow) {
	EXPECT_GT(weightAt(PlanetSettings{}, "snow", {.altitude = 0.95f, .steepness = 0.f}), 0.99f);
}

TEST(PlanetLayers, LowAndFlatGroundIsSandThenGrass) {
	const PlanetSettings settings;
	EXPECT_GT(weightAt(settings, "sand", {.altitude = 0.005f, .steepness = 0.f}), 0.9f);
	EXPECT_GT(weightAt(settings, "grass", {.altitude = 0.3f, .steepness = 0.f}), 0.99f);
}

TEST(PlanetLayers, TheSnowLineDropsTowardThePoles) {
	const PlanetSettings settings;
	const PlanetLayerInput equator{.altitude = 0.5f, .steepness = 0.f, .latitude = 0.f, .biome = 0.5f};
	PlanetLayerInput pole = equator;
	pole.latitude = 1.f;
	EXPECT_LT(weightAt(settings, "snow", equator), 0.01f);
	EXPECT_GT(weightAt(settings, "snow", pole), 0.5f);
}

TEST(PlanetLayers, TheRegionalBiasMovesTheSnowLine) {
	const PlanetSettings settings;
	const PlanetLayerInput cold{.altitude = 0.7f, .steepness = 0.f, .latitude = 0.f, .biome = 0.f};
	PlanetLayerInput warm = cold;
	warm.biome = 1.f;
	EXPECT_GT(weightAt(settings, "snow", cold), weightAt(settings, "snow", warm));
}

TEST(PlanetLayers, ANoiseBandPaintsALayerOverSomeRegionsOnly) {
	PlanetSettings settings;
	settings.layers = makePlanetBiomeLayers(PlanetBiome::Desert);
	const PlanetLayerInput flat{.altitude = 0.4f, .steepness = 0.f, .latitude = 0.f, .biome = 0.9f};
	PlanetLayerInput elsewhere = flat;
	elsewhere.biome = 0.2f;
	EXPECT_GT(weightAt(settings, "dunes", flat), 0.99f);
	EXPECT_LT(weightAt(settings, "dunes", elsewhere), 0.01f);
	EXPECT_GT(weightAt(settings, "sand", elsewhere), 0.99f);
}

TEST(PlanetLayers, ALatitudeBandKeepsALayerToItsLatitudes) {
	PlanetSettings settings;
	PlanetLayer caps;
	caps.name = "caps";
	caps.minLatitude = 0.8f;
	caps.latitudeBlend = 0.05f;
	settings.layers.push_back(caps);
	EXPECT_LT(weightAt(settings, "caps", {.altitude = 0.3f, .latitude = 0.5f}), 0.01f);
	EXPECT_GT(weightAt(settings, "caps", {.altitude = 0.3f, .latitude = 0.95f}), 0.99f);
}

TEST(PlanetLayers, LaterLayersCoverTheEarlierOnes) {
	PlanetSettings settings;
	settings.layers.assign(3, PlanetLayer{});
	settings.layers[0].name = "base";
	settings.layers[1].name = "middle";
	settings.layers[2].name = "top";
	settings.layers[2].minAltitude = 0.5f;
	const auto low = computePlanetLayerWeights(settings, {.altitude = 0.2f});
	EXPECT_FLOAT_EQ(low.layers[1], 1.f);
	EXPECT_FLOAT_EQ(low.layers[0], 0.f);
	const auto high = computePlanetLayerWeights(settings, {.altitude = 0.7f});
	EXPECT_FLOAT_EQ(high.layers[2], 1.f);
}

TEST(PlanetLayers, ABandRisesAndFallsOverItsBlend) {
	EXPECT_FLOAT_EQ(getPlanetBandPresence(0.5f, 0.f, 1.f, 0.f), 1.f);
	EXPECT_FLOAT_EQ(getPlanetBandPresence(1.f, 0.f, 1.f, 0.f), 1.f);
	EXPECT_FLOAT_EQ(getPlanetBandPresence(1.01f, 0.f, 1.f, 0.f), 0.f);
	EXPECT_FLOAT_EQ(getPlanetBandPresence(-0.01f, 0.f, 1.f, 0.f), 0.f);
	EXPECT_FLOAT_EQ(getPlanetBandPresence(0.f, 0.f, 1.f, 0.1f), 1.f);
	EXPECT_NEAR(getPlanetBandPresence(-0.05f, 0.f, 1.f, 0.1f), 0.5f, 1e-5f);
	EXPECT_NEAR(getPlanetBandPresence(1.05f, 0.f, 1.f, 0.1f), 0.5f, 1e-5f);
	EXPECT_FLOAT_EQ(getPlanetBandPresence(1.2f, 0.f, 1.f, 0.1f), 0.f);
}

TEST(PlanetLayers, TheRegionalNoiseStaysInItsRangeAndFollowsTheSeed) {
	const PlanetSettings settings;
	bool differs = false;
	for (double angle = 0.0; angle < 6.0; angle += 0.37) {
		const math::vec3d direction = math::vec3d{std::cos(angle), 0.3, std::sin(angle)}.normalized();
		const float noise = getPlanetRegionalNoise(settings, 1, direction);
		EXPECT_GE(noise, 0.f);
		EXPECT_LE(noise, 1.f);
		EXPECT_FLOAT_EQ(noise, getPlanetRegionalNoise(settings, 1, direction));
		differs = differs || std::abs(noise - getPlanetRegionalNoise(settings, 2, direction)) > 0.f;
	}
	EXPECT_TRUE(differs);
}

TEST(PlanetLayers, TheRulesTableHoldsEveryLayer) {
	PlanetSettings settings;
	settings.layers = makePlanetBiomeLayers(PlanetBiome::Tundra);
	settings.layers[2].texture = "nam:textures/ice.png";
	settings.layers[2].tiling = 64.f;
	settings.layers[3].normal = "nam:textures/rock_normal.png";
	settings.textureFadeStart = 100.f;
	settings.textureFadeEnd = 900.f;
	const auto rules = buildPlanetLayerRules(settings, 5);
	EXPECT_FLOAT_EQ(rules[0], 4.f);
	EXPECT_FLOAT_EQ(rules[1], settings.biomeStrength);
	EXPECT_FLOAT_EQ(rules[2], settings.biomeFrequency);
	EXPECT_FLOAT_EQ(rules[4], 100.f);
	EXPECT_FLOAT_EQ(rules[5], 900.f);
	EXPECT_FLOAT_EQ(rules[6], 2.f);
	EXPECT_FLOAT_EQ(rules[7], 1.f);
	EXPECT_FLOAT_EQ(rule(rules, 2, 0, 0), settings.layers[2].color.x());
	EXPECT_FLOAT_EQ(rule(rules, 2, 0, 3), g_planetTexturePeriod / 64.f);
	EXPECT_FLOAT_EQ(rule(rules, 2, 1, 0), settings.layers[2].minAltitude);
	EXPECT_FLOAT_EQ(rule(rules, 2, 1, 3), settings.layers[2].polarDrop);
	EXPECT_FLOAT_EQ(rule(rules, 3, 2, 0), settings.layers[3].minSlope);
	EXPECT_FLOAT_EQ(rule(rules, 2, 2, 3), settings.layers[2].noiseShift);
	EXPECT_FLOAT_EQ(rule(rules, 1, 3, 3), settings.layers[1].roughness);
	EXPECT_FLOAT_EQ(rule(rules, 1, 4, 0), settings.layers[1].minNoise);
	EXPECT_FLOAT_EQ(rule(rules, 2, 4, 3), 1.f);
	EXPECT_FLOAT_EQ(rule(rules, 3, 4, 3), 2.f);
	EXPECT_FLOAT_EQ(rule(rules, 0, 4, 3), 0.f);
	// Past the layer count the table is empty.
	EXPECT_FLOAT_EQ(rule(rules, 4, 0, 3), 0.f);
}

TEST(PlanetLayers, TheSeaTableHoldsTheSeaOnly) {
	PlanetSettings settings;
	settings.seaLevel = 0.3f;
	const auto table = buildPlanetLayerTable(settings, 5);
	EXPECT_FLOAT_EQ(table[0], settings.getSeaLiquid().deepColor.x());
	EXPECT_FLOAT_EQ(table[3], 0.3f);
	for (size_t index = 4; index < table.size(); ++index) EXPECT_FLOAT_EQ(table[index], 0.f);
}

TEST(PlanetLayers, TheSurfaceTableHoldsTheRoughnessOfTheSea) {
	PlanetSettings settings;
	EXPECT_FLOAT_EQ(buildPlanetSurfaceTable(settings)[4], 0.06f);
	settings.liquids.front().roughness = 0.15f;
	settings.layers[1].normal = "nam:textures/grass_normal.png";
	const auto table = buildPlanetSurfaceTable(settings);
	EXPECT_FLOAT_EQ(table[4], 0.15f);
	EXPECT_FLOAT_EQ(table[5], 0.f);
}

TEST(PlanetLayers, TheSurfaceTableHoldsTheAtmosphereInMetres) {
	PlanetSettings settings;
	settings.radius = 30000.0;
	settings.atmosphereHeight = 4000.f;
	settings.mieDepth = 0.03f;
	const auto table = buildPlanetSurfaceTable(settings);
	EXPECT_FLOAT_EQ(table[12], 30000.f);
	EXPECT_FLOAT_EQ(table[13], 34000.f);
	EXPECT_FLOAT_EQ(table[14], 400.f);
	EXPECT_FLOAT_EQ(table[15], 60.f);
	EXPECT_FLOAT_EQ(table[16], settings.rayleighDepth.x() / 400.f);
	EXPECT_FLOAT_EQ(table[19], 0.03f / 60.f);
	// The meshes get the same air.
	const auto air = getPlanetAir(settings);
	for (size_t index = 0; index < 4; ++index) {
		EXPECT_FLOAT_EQ(air.shape[index], table[12 + index]);
		EXPECT_FLOAT_EQ(air.scattering[index], table[16 + index]);
	}
}

TEST(PlanetLayers, TheAtlasHasARowOfCellsPerTwoLayers) {
	EXPECT_EQ(getPlanetAtlasRows(0), 1u);
	EXPECT_EQ(getPlanetAtlasRows(2), 1u);
	EXPECT_EQ(getPlanetAtlasRows(3), 2u);
	EXPECT_EQ(getPlanetAtlasRows(8), 4u);
	EXPECT_EQ(getPlanetAtlasRows(20), 4u);
}

TEST(PlanetLayers, TheLayerAtlasHoldsEachImageInItsCellAndFillsTheMissingOnes) {
	std::vector<DecodedImage> images(5);
	images[2].size = {4, 4};
	images[2].pixels.assign(size_t{4} * 4 * 4, 0);
	for (size_t texel = 0; texel < 16; ++texel) {
		images[2].pixels[texel * 4] = 200;
		images[2].pixels[texel * 4 + 3] = 255;
	}
	images[2].valid = true;
	const auto levels = buildPlanetLayerAtlas(images, {128, 128, 255, 255});
	constexpr uint32_t side = g_planetAtlasColumns * g_planetAtlasCell;
	constexpr uint32_t high = 3 * g_planetAtlasCell;
	ASSERT_EQ(levels.size, (math::vec2ui{side, high}));
	ASSERT_GT(levels.levels.size(), 1u);
	const auto& top = levels.levels.front();
	ASSERT_EQ(top.size(), size_t{side} * high * 4);
	const auto texel = [&](const uint32_t iX, const uint32_t iY) -> const uint8_t* {
		return top.data() + (size_t{iY} * side + iX) * 4;
	};
	// The third layer is the first cell of the second row of cells.
	EXPECT_EQ(texel(10, g_planetAtlasCell + 10)[0], 200);
	EXPECT_EQ(texel(10, g_planetAtlasCell + 10)[1], 0);
	EXPECT_EQ(texel(10, 10)[2], 255);
	EXPECT_EQ(texel(g_planetAtlasCell + 10, g_planetAtlasCell + 10)[0], 128);
	EXPECT_EQ(texel(10, 2 * g_planetAtlasCell + 10)[0], 128);
}

TEST(PlanetLayers, TheLayerSettingsAreClamped) {
	PlanetSettings settings;
	settings.layers[0].tiling = -4.f;
	settings.layers[1].color = {2.f, -1.f, 0.5f};
	settings.layers[2].minAltitude = 50.f;
	settings.layers[2].maxAltitude = -50.f;
	settings.layers[3].slopeBlend = 7.f;
	settings.textureFadeStart = 500.f;
	settings.textureFadeEnd = 100.f;
	settings.layers.resize(g_planetMaxLayers + 3);
	settings.scatter.emplace_back();
	settings.scatter.back().layers = {"rock", ""};
	const auto clamped = settings.clamped();
	EXPECT_EQ(clamped.layers.size(), g_planetMaxLayers);
	EXPECT_GT(clamped.layers[0].tiling, 0.f);
	EXPECT_FLOAT_EQ(clamped.layers[1].color.x(), 1.f);
	EXPECT_FLOAT_EQ(clamped.layers[1].color.y(), 0.f);
	EXPECT_FLOAT_EQ(clamped.layers[2].minAltitude, g_planetLayerAltitudeLimit);
	EXPECT_FLOAT_EQ(clamped.layers[2].maxAltitude, g_planetLayerAltitudeLimit);
	EXPECT_FLOAT_EQ(clamped.layers[3].slopeBlend, 2.f);
	EXPECT_GE(clamped.textureFadeEnd, clamped.textureFadeStart);
	EXPECT_EQ(clamped.scatter.front().layers, std::vector<std::string>{"rock"});
}

TEST(PlanetLayers, TheFacingBandCoversOneHemisphere) {
	PlanetSettings settings;
	settings.layers = {namedLayer("base"), namedLayer("dark")};
	auto& dark = settings.layers[1];
	dark.facingAxis = {2.f, 0.f, 0.f};
	dark.minFacing = 0.f;
	dark.maxFacing = 1.f;
	dark.facingBlend = 0.2f;
	PlanetLayerInput leading;
	leading.altitude = 0.5f;
	leading.up = {1.f, 0.f, 0.f};
	PlanetLayerInput trailing = leading;
	trailing.up = {-1.f, 0.f, 0.f};
	PlanetLayerInput edge = leading;
	edge.up = math::vec3{-0.1f, 1.f, 0.f}.normalized();
	EXPECT_NEAR(weightAt(settings, "dark", leading), 1.f, 1e-6f);
	EXPECT_NEAR(weightAt(settings, "dark", trailing), 0.f, 1e-6f);
	const float faded = weightAt(settings, "dark", edge);
	EXPECT_GT(faded, 0.f);
	EXPECT_LT(faded, 1.f);
	// The default band covers every direction.
	settings.layers[1] = namedLayer("all");
	EXPECT_NEAR(weightAt(settings, "all", trailing), 1.f, 1e-6f);
}

TEST(PlanetLayers, TheFacingBandIsClampedAndWrittenInTheRules) {
	PlanetLayer layer;
	layer.facingAxis = {0.f, 0.f, 0.f};
	layer.minFacing = 3.f;
	layer.maxFacing = -4.f;
	const auto clamped = layer.clamped();
	EXPECT_EQ(clamped.facingAxis, PlanetLayer{}.facingAxis);
	EXPECT_FLOAT_EQ(clamped.minFacing, 1.f);
	EXPECT_FLOAT_EQ(clamped.maxFacing, 1.f);
	PlanetSettings settings;
	settings.layers = {namedLayer("base"), namedLayer("side")};
	settings.layers[1].facingAxis = {0.f, 3.f, 4.f};
	settings.layers[1].minFacing = 0.25f;
	settings.layers[1].facingBlend = 0.1f;
	const auto rules = buildPlanetLayerRules(settings, 0);
	EXPECT_NEAR(rule(rules, 1, 5, 1), 0.6f, 1e-6f);
	EXPECT_NEAR(rule(rules, 1, 5, 2), 0.8f, 1e-6f);
	EXPECT_NEAR(rule(rules, 1, 5, 3), 0.1f, 1e-6f);
	EXPECT_NEAR(rule(rules, 1, 6, 0), 0.25f, 1e-6f);
	EXPECT_NEAR(rule(rules, 1, 6, 1), 1.f, 1e-6f);
}
