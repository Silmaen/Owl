/**
 * @file PlanetTerrain_test.cpp
 * @author Silmaen
 * @date 30/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <renderer/Renderer.h>

#include <core/task/Scheduler.h>
#include <renderer/PlanetTerrain.h>
#include <renderer/RendererPlanet.h>
#include <renderer/RendererSet.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <utility>
#include <vector>

using namespace owl;
using namespace owl::renderer;

namespace {

auto toDouble(const math::vec3& iVector) -> math::vec3d {
	return {static_cast<double>(iVector.x()), static_cast<double>(iVector.y()), static_cast<double>(iVector.z())};
}

auto flatSettings() -> PlanetSettings {
	PlanetSettings settings;
	settings.radius = 1000.0;
	settings.detailAmplitude = 0.f;
	settings.maxLevel = 6;
	settings.chunkResolution = 8;
	return settings;
}

auto isAncestor(const PlanetChunkKey& iAncestor, PlanetChunkKey iNode) -> bool {
	while (iNode.level > iAncestor.level) iNode = iNode.getParent();
	return iNode == iAncestor;
}

// Area of the leaves in face units: the leaves cover the sphere once when the sum is the number of faces.
auto coveredFaces(const std::vector<PlanetChunkKey>& iLeaves) -> double {
	double sum = 0.0;
	for (const auto& leaf: iLeaves) sum += std::ldexp(1.0, -2 * static_cast<int>(leaf.level));
	return sum;
}

}// namespace

TEST(PlanetTerrain, CubeFacesMapOntoTheUnitSphere) {
	for (uint8_t face = 0; face < g_planetFaces; ++face) {
		for (const double u: {-1.0, -0.3, 0.0, 0.7, 1.0}) {
			for (const double v: {-1.0, 0.5, 1.0}) EXPECT_NEAR(cubeToSphere(face, u, v).norm(), 1.0, 1e-12);
		}
	}
	EXPECT_NEAR(cubeToSphere(0, 0.0, 0.0).x(), 1.0, 1e-12);
	EXPECT_NEAR(cubeToSphere(5, 0.0, 0.0).z(), -1.0, 1e-12);
	// The +X face at its left edge and the +Z face at its right edge share their points.
	for (const double v: {-1.0, -0.2, 0.6}) {
		const auto a = cubeToSphere(0, -1.0, v);
		const auto b = cubeToSphere(4, 1.0, v);
		EXPECT_NEAR((a - b).norm(), 0.0, 1e-12);
	}
}

TEST(PlanetTerrain, KeysPackAndClimbToTheirParent) {
	const PlanetChunkKey key{.face = 3, .level = 4, .x = 9, .y = 13};
	EXPECT_EQ(key.getParent(), (PlanetChunkKey{.face = 3, .level = 3, .x = 4, .y = 6}));
	EXPECT_NE(key.packed(), key.getParent().packed());
	EXPECT_NE(key.packed(), (PlanetChunkKey{.face = 2, .level = 4, .x = 9, .y = 13}).packed());
	const PlanetChunkKey root{.face = 1, .level = 0, .x = 0, .y = 0};
	EXPECT_EQ(root.getParent(), root);
	EXPECT_NEAR(getChunkSize(root, 1000.0), 1000.0 * std::numbers::pi / 2.0, 1e-9);
}

TEST(PlanetTerrain, AFarEyeSelectsTheSixRoots) {
	std::vector<PlanetChunkKey> leaves;
	selectPlanetChunks(flatSettings(), {1e7, 0.0, 0.0}, leaves);
	ASSERT_EQ(leaves.size(), 6u);
	for (const auto& leaf: leaves) EXPECT_EQ(leaf.level, 0);
}

TEST(PlanetTerrain, ANearEyeRefinesUnderItAndCoversTheSphereOnce) {
	auto settings = flatSettings();
	std::vector<PlanetChunkKey> leaves;
	selectPlanetChunks(settings, {0.0, 1002.0, 0.0}, leaves);
	EXPECT_GT(leaves.size(), 6u);
	// Near the ground the horizon hides most of the sphere.
	EXPECT_LT(coveredFaces(leaves), 6.0);
	std::vector<PlanetChunkKey> above;
	selectPlanetChunks(settings, {0.0, 1500.0, 0.0}, above);
	// Higher, the horizon hides less: the far side is still left out, the leaves never overlap.
	EXPECT_GT(coveredFaces(above), coveredFaces(leaves));
	EXPECT_LE(coveredFaces(above), 6.0 + 1e-9);
	uint8_t deepest = 0;
	PlanetChunkKey deepestKey;
	for (const auto& leaf: leaves) {
		EXPECT_LE(leaf.level, settings.maxLevel);
		if (leaf.level > deepest) {
			deepest = leaf.level;
			deepestKey = leaf;
		}
	}
	EXPECT_EQ(deepest, settings.maxLevel);
	EXPECT_EQ(deepestKey.face, 2);// +Y, under the eye.
	for (size_t i = 0; i < leaves.size(); ++i)
		for (size_t j = 0; j < leaves.size(); ++j) {
			if (i != j) {
				EXPECT_FALSE(isAncestor(leaves[i], leaves[j]));
			}
		}
	settings.maxLevel = 2;
	selectPlanetChunks(settings, {0.0, 1002.0, 0.0}, leaves);
	EXPECT_TRUE(std::ranges::all_of(leaves, [](const PlanetChunkKey& iLeaf) -> bool { return iLeaf.level <= 2; }));
}

TEST(PlanetTerrain, AChunkMeshesItsGridAndSkirtsOutward) {
	const PlanetSurface surface{flatSettings(), {}, 1};
	const PlanetChunkKey key{.face = 4, .level = 2, .x = 1, .y = 2};
	const auto mesh = buildPlanetChunk(surface, key);
	const uint32_t res = surface.getSettings().chunkResolution;
	EXPECT_EQ(mesh.vertices.size(), size_t{res + 1} * (res + 1) + size_t{4} * (res + 1));
	EXPECT_EQ(mesh.indices.size(), size_t{6} * res * res + size_t{24} * res);
	EXPECT_TRUE(std::ranges::all_of(mesh.indices,
									[&](const uint32_t iIndex) -> bool { return iIndex < mesh.vertices.size(); }));
	// A flat planet: the ground at the radius (the height map of a missing graph is 0.5, above the sea).
	const double expected = 1000.0 + surface.getHeightOf(0.5f);
	for (size_t index = 0; index < size_t{res + 1} * (res + 1); ++index) {
		const auto& p = mesh.vertices[index].position;
		const math::vec3d world = mesh.center + toDouble(p);
		EXPECT_NEAR(world.norm(), expected, 1e-2);
		EXPECT_EQ(mesh.vertices[index].textureIndex, 1u);
	}
	// The first triangle faces away from the centre.
	const auto& a = mesh.vertices[mesh.indices[0]].position;
	const auto& b = mesh.vertices[mesh.indices[1]].position;
	const auto& c = mesh.vertices[mesh.indices[2]].position;
	const math::vec3 normal = (b - a) ^ (c - a);
	const math::vec3d outward = mesh.center + toDouble(a);
	EXPECT_GT(static_cast<double>(normal.x()) * outward.x() + static_cast<double>(normal.y()) * outward.y() +
					  static_cast<double>(normal.z()) * outward.z(),
			  0.0);
	EXPECT_NEAR(mesh.radiusRange.x(), expected, 1e-2);
	EXPECT_NEAR(mesh.radiusRange.y(), expected, 1e-2);
}

TEST(PlanetTerrain, AGeomorphingChunkCarriesTheHeightToItsParentSurface) {
	auto settings = flatSettings();
	settings.heightScale = 200.f;
	settings.detailAmplitude = 0.5f;
	settings.detailFrequency = 40.f;
	const PlanetChunkKey key{.face = 2, .level = 3, .x = 5, .y = 2};
	const auto still = buildPlanetChunk(PlanetSurface{settings, {}, 3}, key);
	for (const auto& vertex: still.vertices) EXPECT_FLOAT_EQ(vertex.uv.y(), 0.5f);
	settings.geomorphRange = 0.5f;
	const auto morphing = buildPlanetChunk(PlanetSurface{settings, {}, 3}, key);
	ASSERT_EQ(morphing.vertices.size(), still.vertices.size());
	const uint32_t side = settings.chunkResolution + 1;
	const auto groundRadius = [&morphing](const uint32_t iI, const uint32_t iJ, const uint32_t iSide) -> double {
		return (morphing.center + toDouble(morphing.vertices[size_t{iJ} * iSide + iI].position)).norm();
	};
	const auto groundPoint = [&morphing](const uint32_t iI, const uint32_t iJ, const uint32_t iSide) -> math::vec3d {
		return morphing.center + toDouble(morphing.vertices[size_t{iJ} * iSide + iI].position);
	};
	bool moved = false;
	for (uint32_t j = 1; j + 1 < side; ++j) {
		for (uint32_t i = 1; i + 1 < side; ++i) {
			const auto& vertex = morphing.vertices[size_t{j} * side + i];
			EXPECT_FLOAT_EQ(vertex.position.x(), still.vertices[size_t{j} * side + i].position.x());
			// The chunk is the second column of its parent: its odd columns sit between two vertices of the parent.
			const uint32_t oddX = (i + settings.chunkResolution) & 1u;
			const uint32_t oddY = j & 1u;
			if (oddX == 0 && oddY == 0) {
				EXPECT_FLOAT_EQ(vertex.uv.y(), 0.f);
				continue;
			}
			const math::vec3d parent =
					(groundPoint(i - oddX, j - oddY, side) + groundPoint(i + oddX, j + oddY, side)) * 0.5;
			EXPECT_NEAR(vertex.uv.y(), parent.norm() - groundRadius(i, j, side), 2e-2);
			moved = moved || std::abs(vertex.uv.y()) > 0.01f;
		}
	}
	EXPECT_TRUE(moved);
	PlanetSettings wild;
	wild.geomorphRange = 4.f;
	EXPECT_FLOAT_EQ(wild.clamped().geomorphRange, 1.f);
	wild.geomorphRange = -1.f;
	EXPECT_FLOAT_EQ(wild.clamped().geomorphRange, 0.f);
}

TEST(PlanetTerrain, HeightsComeFromTheMapAndTheSeaFlattensTheLowGround) {
	PlanetHeightMap map{.size = {4, 4}, .values = std::vector<float>(16, 0.8f)};
	EXPECT_FLOAT_EQ(map.sample({0.0, 1.0, 0.0}), 0.8f);
	EXPECT_FLOAT_EQ(map.sample(math::vec3d{1.0, 1.0, 1.0}.normalized()), 0.8f);
	EXPECT_FLOAT_EQ(PlanetHeightMap{}.sample({1.0, 0.0, 0.0}), 0.5f);
	auto settings = flatSettings();
	settings.heightScale = 100.f;
	settings.seaLevel = 0.3f;
	const PlanetSurface high{settings, map, 7};
	EXPECT_NEAR(high.getSurfaceRadius({0.0, 0.0, 1.0}), 1000.0 + 50.0, 1e-3);
	map.values.assign(16, 0.1f);
	const PlanetSurface low{settings, map, 7};
	EXPECT_NEAR(low.getSurfaceRadius({0.0, 0.0, 1.0}), 1000.0, 1e-9);
	EXPECT_DOUBLE_EQ(low.getHeightOf(0.1f), 0.0);
}

TEST(PlanetTerrain, TheMapIsSampledWithoutSeams) {
	PlanetHeightMap map{.size = {32, 32}, .values = {}};
	for (uint32_t y = 0; y < 32; ++y)
		for (uint32_t x = 0; x < 32; ++x) map.values.push_back(static_cast<float>(x + y) / 62.f);
	// Across every plane where a projection changes side, neighbouring directions give neighbouring values.
	for (const auto& [a, b]: {std::pair{math::vec3d{1e-4, 0.6, 0.8}, math::vec3d{-1e-4, 0.6, 0.8}},
							  std::pair{math::vec3d{0.6, 1e-4, 0.8}, math::vec3d{0.6, -1e-4, 0.8}},
							  std::pair{math::vec3d{0.6, 0.8, 1e-4}, math::vec3d{0.6, 0.8, -1e-4}}}) {
		EXPECT_NEAR(map.sample(a.normalized()), map.sample(b.normalized()), 1e-3);
	}
}

TEST(PlanetTerrain, SettingsAreClamped) {
	PlanetSettings settings;
	settings.radius = -5.0;
	settings.maxLevel = 99;
	settings.chunkResolution = 1000;
	settings.seaLevel = 4.f;
	settings.lodFactor = std::numeric_limits<float>::quiet_NaN();
	settings.scaledSpaceDistance = 10.0;
	settings.aerialDistance = -3.f;
	settings.nightIntensity = -8.f;
	settings.liquids.front().depth = -2.f;
	settings.liquids.front().shallowColor = {2.f, -1.f, 0.5f};
	settings.liquids.resize(g_planetMaxLiquids + 3);
	settings.waveLength = -1.f;
	const auto clamped = settings.clamped();
	EXPECT_DOUBLE_EQ(clamped.radius, 1.0);
	EXPECT_EQ(clamped.maxLevel, g_planetMaxLevel);
	EXPECT_EQ(clamped.chunkResolution, g_planetMaxChunkResolution);
	EXPECT_FLOAT_EQ(clamped.seaLevel, 1.f);
	EXPECT_FLOAT_EQ(clamped.lodFactor, PlanetSettings{}.lodFactor);
	EXPECT_DOUBLE_EQ(clamped.scaledSpaceDistance, 10.0);
	EXPECT_FLOAT_EQ(clamped.aerialDistance, 0.f);
	EXPECT_FLOAT_EQ(clamped.nightIntensity, 0.f);
	EXPECT_FLOAT_EQ(clamped.liquids.front().depth, 0.01f);
	EXPECT_EQ(clamped.liquids.front().shallowColor, (math::vec3{1.f, 0.f, 0.5f}));
	EXPECT_EQ(clamped.liquids.size(), g_planetMaxLiquids);
	EXPECT_FLOAT_EQ(clamped.waveLength, 0.1f);
	EXPECT_EQ(clamped, clamped.clamped());
	EXPECT_NE(clamped, settings);
}

TEST(PlanetTerrain, AFarPlanetGoesToScaledSpaceAndKeepsItsAngularSize) {
	auto settings = flatSettings();
	settings.scaledSpaceDistance = 20000.0;
	const auto near = placePlanet(settings, {0.0, 0.0, -5000.0});
	EXPECT_FALSE(near.scaledSpace);
	EXPECT_DOUBLE_EQ(near.scale, 1.0);
	const math::vec3d far{3e6, 0.0, -4e6};
	const auto placed = placePlanet(settings, far);
	ASSERT_TRUE(placed.scaledSpace);
	EXPECT_NEAR(placed.center.norm(), 20000.0, 1e-6);
	EXPECT_NEAR(settings.radius * placed.scale / placed.center.norm(), settings.radius / far.norm(), 1e-12);
	settings.scaledSpaceDistance = 0.0;
	EXPECT_FALSE(placePlanet(settings, far).scaledSpace);
}

TEST(PlanetTerrain, TheColorRampGoesFromTheSeaToThePeaks) {
	auto settings = flatSettings();
	settings.liquids.front().deepColor = {0.f, 0.f, 1.f};
	settings.peakColor = {1.f, 1.f, 1.f};
	const auto ramp = buildPlanetColorRamp(settings, 64);
	ASSERT_EQ(ramp.size(), 64u);
	EXPECT_EQ(ramp.back(), 0xffffffffu);
	EXPECT_EQ(ramp.front() & 0xffffu, 0u);// no red nor green in the deep sea.
	EXPECT_EQ(ramp.front() >> 24u, 0xffu);
}

TEST(PlanetTerrain, TheTerrainBuildsWithoutSchedulerAndNeverOverlaps) {
	Renderer renderer{gpu::RenderAPI::Type::Null};
	PlanetTerrain terrain;
	terrain.update(renderer, {0.0, 2000.0, 0.0}, false, nullptr);
	EXPECT_TRUE(terrain.getDrawList().empty());
	terrain.setSurface(mkShared<const PlanetSurface>(flatSettings(), PlanetHeightMap{}, 3));
	for (int frame = 0; frame < 40; ++frame) terrain.update(renderer, {0.0, 1003.0, 0.0}, false, nullptr);
	const auto& stats = terrain.getStats();
	EXPECT_GT(stats.selected, 6u);
	EXPECT_EQ(stats.drawn, stats.selected);
	EXPECT_EQ(stats.pending, 0u);
	const auto list = terrain.getDrawList();
	for (const auto& a: list)
		for (const auto& b: list) {
			if (!(a.key == b.key)) {
				EXPECT_FALSE(isAncestor(a.key, b.key));
			}
		}
	terrain.update(renderer, {0.0, 1e7, 0.0}, true, nullptr);
	EXPECT_EQ(terrain.getStats().selected, 6u);
	EXPECT_EQ(terrain.getDrawList().size(), 6u);
}

TEST(PlanetTerrain, TheTerrainBuildsOnTheSchedulerWorkers) {
	core::task::Scheduler scheduler;
	Renderer renderer{gpu::RenderAPI::Type::Null};
	PlanetTerrain terrain;
	terrain.setSurface(mkShared<const PlanetSurface>(flatSettings(), PlanetHeightMap{}, 3));
	terrain.update(renderer, {0.0, 1003.0, 0.0}, false, &scheduler);
	EXPECT_GT(terrain.getStats().pending, 0u);
	for (int frame = 0; frame < 20 && terrain.getStats().drawn < terrain.getStats().selected; ++frame) {
		terrain.waitForBuilds(&scheduler);
		terrain.update(renderer, {0.0, 1003.0, 0.0}, false, &scheduler);
	}
	EXPECT_EQ(terrain.getStats().drawn, terrain.getStats().selected);
	EXPECT_GT(terrain.getStats().built, 6u);
	// Another surface drops every chunk.
	auto settings = flatSettings();
	settings.radius = 500.0;
	terrain.setSurface(mkShared<const PlanetSurface>(settings, PlanetHeightMap{}, 3));
	terrain.update(renderer, {0.0, 503.0, 0.0}, false, &scheduler);
	EXPECT_TRUE(terrain.getDrawList().empty());
	terrain.waitForBuilds(&scheduler);
}

TEST(PlanetTerrain, ThePlanetLayerBelongsToThe3DFamily) {
	Renderer renderer{gpu::RenderAPI::Type::Null};
	EXPECT_TRUE(RendererSet::forLayerType("RendererPlanet").renderer3D);
	const auto folders = RendererSet{.raycast = false, .isometric = false, .renderer3D = true}.getShaderFolders();
	EXPECT_NE(std::ranges::find(folders, "planet"), folders.end());
	EXPECT_FALSE(renderer.getPlanet().isReady());
	renderer.getPlanet().resetStats();
	renderer.getPlanet().setSun({.toSun = {0.f, 0.f, 0.f}, .illuminance = {1.f, 1.f, 1.f}});
	EXPECT_FLOAT_EQ(renderer.getPlanet().getSun().toSun.y(), 1.f);
	renderer.getPlanet().endScene();
	EXPECT_EQ(renderer.getPlanet().getStats().atmospheres, 0u);
}

TEST(PlanetTerrain, SphereToCubeInvertsCubeToSphere) {
	for (uint8_t face = 0; face < g_planetFaces; ++face)
		for (const double u: {-0.99, -0.5, 0.0, 0.31, 0.98})
			for (const double v: {-0.97, -0.2, 0.0, 0.66, 0.99}) {
				const auto point = sphereToCube(cubeToSphere(face, u, v) * 37.0);
				EXPECT_EQ(point.face, face);
				EXPECT_NEAR(point.u, u, 1e-12);
				EXPECT_NEAR(point.v, v, 1e-12);
			}
}

TEST(PlanetTerrain, TheDeepestLevelGivesCentimetreQuadsOnALargePlanet) {
	PlanetSettings settings;
	settings.radius = 600'000.0;
	settings.heightScale = 3000.f;
	settings.chunkResolution = 16;
	settings.maxLevel = g_planetMaxLevel;
	const PlanetSurface surface{settings, {}, 11};
	const PlanetChunkKey deepest{.face = 4, .level = g_planetMaxLevel, .x = 312'345, .y = 701'234};
	const double quad = getChunkSize(deepest, settings.radius) / settings.chunkResolution;
	EXPECT_LT(quad, 0.06);
	const auto defaultLevel = static_cast<uint8_t>(PlanetSettings{}.maxLevel);
	EXPECT_GT(getChunkSize({.face = 4, .level = defaultLevel, .x = 0, .y = 0}, settings.radius) /
					  settings.chunkResolution,
			  200.0);
	const auto mesh = buildPlanetChunk(surface, deepest);
	// Every ground vertex sits on the height function to the tenth of a millimetre, the quads stay distinct.
	for (uint32_t index = 0; index < 17 * 17; ++index) {
		const auto& vertex = mesh.vertices[index].position;
		const math::vec3d point = mesh.center + toDouble(vertex);
		EXPECT_NEAR(point.norm(), surface.getSurfaceRadius(point.normalized()), 1e-4);
	}
	const auto& first = mesh.vertices[0].position;
	const auto& second = mesh.vertices[1].position;
	EXPECT_NEAR((second - first).norm(), static_cast<float>(quad), 0.01f);
}

TEST(PlanetTerrain, TheGroundNormalPointsUpOnAFlatPlanet) {
	PlanetSettings settings;
	settings.heightScale = 0.f;
	const PlanetSurface surface{settings, {}, 1};
	const math::vec3d direction = math::vec3d{0.2, -0.7, 0.4}.normalized();
	EXPECT_LT((surface.getGroundNormal(direction) - direction).norm(), 1e-6);
	EXPECT_DOUBLE_EQ(surface.getMaxSurfaceRadius(), settings.radius);
}

namespace {

auto weightSum(const PlanetLayerWeights& iWeights) -> float {
	return iWeights.sea + iWeights.sand + iWeights.grass + iWeights.rock + iWeights.snow;
}

}// namespace

TEST(PlanetLayers, TheWeightsSumToOneEverywhere) {
	const PlanetSettings settings;
	for (float altitude = -0.2f; altitude <= 1.f; altitude += 0.05f)
		for (float steepness = 0.f; steepness <= 1.f; steepness += 0.1f)
			for (float latitude = 0.f; latitude <= 1.f; latitude += 0.25f)
				for (float biome = 0.f; biome <= 1.f; biome += 0.5f) {
					const auto weights = computePlanetLayerWeights(
							settings,
							{.altitude = altitude, .steepness = steepness, .latitude = latitude, .biome = biome});
					EXPECT_NEAR(weightSum(weights), 1.f, 1e-5f);
					for (const float weight: {weights.sea, weights.sand, weights.grass, weights.rock, weights.snow}) {
						EXPECT_GE(weight, 0.f);
						EXPECT_LE(weight, 1.f + 1e-6f);
					}
				}
}

TEST(PlanetLayers, TheSeaIsBelowTheSeaLevel) {
	const auto weights = computePlanetLayerWeights(PlanetSettings{}, {.altitude = -0.1f, .steepness = 0.9f});
	EXPECT_FLOAT_EQ(weights.sea, 1.f);
	EXPECT_FLOAT_EQ(computePlanetLayerWeights(PlanetSettings{}, {.altitude = 0.f}).sea, 1.f);
}

TEST(PlanetLayers, SteepGroundIsRock) {
	const auto weights = computePlanetLayerWeights(PlanetSettings{}, {.altitude = 0.4f, .steepness = 0.8f});
	EXPECT_GT(weights.rock, 0.99f);
	const auto steepPeak = computePlanetLayerWeights(PlanetSettings{}, {.altitude = 0.95f, .steepness = 0.8f});
	EXPECT_GT(steepPeak.rock, 0.99f);
}

TEST(PlanetLayers, HighAndFlatGroundIsSnow) {
	const auto weights = computePlanetLayerWeights(PlanetSettings{}, {.altitude = 0.95f, .steepness = 0.f});
	EXPECT_GT(weights.snow, 0.99f);
}

TEST(PlanetLayers, LowAndFlatGroundIsSandThenGrass) {
	const PlanetSettings settings;
	const auto shore = computePlanetLayerWeights(settings, {.altitude = 0.005f, .steepness = 0.f});
	EXPECT_GT(shore.sand, 0.9f);
	const auto lowland = computePlanetLayerWeights(settings, {.altitude = 0.3f, .steepness = 0.f});
	EXPECT_GT(lowland.grass, 0.99f);
}

TEST(PlanetLayers, TheSnowLineDropsTowardThePoles) {
	const PlanetSettings settings;
	const PlanetLayerInput equator{.altitude = 0.5f, .steepness = 0.f, .latitude = 0.f, .biome = 0.5f};
	PlanetLayerInput pole = equator;
	pole.latitude = 1.f;
	EXPECT_LT(computePlanetLayerWeights(settings, equator).snow, 0.01f);
	EXPECT_GT(computePlanetLayerWeights(settings, pole).snow, 0.5f);
}

TEST(PlanetLayers, TheRegionalNoiseMovesTheSnowLine) {
	const PlanetSettings settings;
	const PlanetLayerInput cold{.altitude = 0.7f, .steepness = 0.f, .latitude = 0.f, .biome = 0.f};
	PlanetLayerInput warm = cold;
	warm.biome = 1.f;
	EXPECT_GT(computePlanetLayerWeights(settings, cold).snow, computePlanetLayerWeights(settings, warm).snow);
}

TEST(PlanetLayers, TheTableHoldsTheLayersAndOnlyTexturedLayersTile) {
	PlanetSettings settings;
	settings.layers[2].texture = "nam:textures/rock.png";
	settings.layers[2].tiling = 64.f;
	settings.seaLevel = 0.3f;
	const auto table = buildPlanetLayerTable(settings, 5);
	EXPECT_FLOAT_EQ(table[3], 0.3f);
	EXPECT_FLOAT_EQ(table[(1 + 3) * 4 + 3], 0.f);
	EXPECT_FLOAT_EQ(table[(1 + 2) * 4 + 3], g_planetTexturePeriod / 64.f);
	EXPECT_FLOAT_EQ(table[(1 + 2) * 4], settings.layers[2].color.x());
	EXPECT_FLOAT_EQ(table[5 * 4 + 2], settings.snowAltitude);
}

TEST(PlanetLayers, TheSurfaceTableHoldsTheRoughnessOfTheLayersAndTheSea) {
	PlanetSettings settings;
	const auto defaults = buildPlanetSurfaceTable(settings);
	for (size_t layer = 0; layer < g_planetLayerCount; ++layer) EXPECT_FLOAT_EQ(defaults[layer], 0.5f);
	EXPECT_FLOAT_EQ(defaults[4], 0.06f);
	settings.layers[3].roughness = 0.2f;
	settings.layers[1].roughness = 3.f;
	settings.liquids.front().roughness = 0.15f;
	const auto table = buildPlanetSurfaceTable(settings);
	EXPECT_FLOAT_EQ(table[3], 0.2f);
	EXPECT_FLOAT_EQ(table[1], 1.f);
	EXPECT_FLOAT_EQ(table[4], 0.15f);
}

TEST(PlanetLayers, TheSurfaceTableMasksTheLayersWithANormalMapAndHoldsTheirRepeats) {
	PlanetSettings settings;
	EXPECT_FLOAT_EQ(buildPlanetSurfaceTable(settings)[5], 0.f);
	settings.layers[1].normal = "nam:textures/grass_normal.png";
	settings.layers[3].normal = "nam:textures/snow_normal.png";
	settings.layers[2].tiling = 64.f;
	const auto table = buildPlanetSurfaceTable(settings);
	EXPECT_FLOAT_EQ(table[5], 10.f);
	EXPECT_FLOAT_EQ(table[8 + 2], g_planetTexturePeriod / 64.f);
	EXPECT_GE(table[8], 1.f);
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
}

TEST(PlanetLayers, TheLayerAtlasHoldsEachImageInItsCellAndFillsTheMissingOnes) {
	std::array<DecodedImage, g_planetLayerCount> images;
	images[2].size = {4, 4};
	images[2].pixels.assign(size_t{4} * 4 * 4, 0);
	for (size_t texel = 0; texel < 16; ++texel) {
		images[2].pixels[texel * 4] = 200;
		images[2].pixels[texel * 4 + 3] = 255;
	}
	images[2].valid = true;
	const auto levels = buildPlanetLayerAtlas(images, {128, 128, 255, 255});
	constexpr uint32_t side = 2 * g_planetAtlasCell;
	ASSERT_EQ(levels.size, (math::vec2ui{side, side}));
	ASSERT_GT(levels.levels.size(), 1u);
	const auto& top = levels.levels.front();
	ASSERT_EQ(top.size(), size_t{side} * side * 4);
	const auto texel = [&](const uint32_t iX, const uint32_t iY) -> const uint8_t* {
		return top.data() + (size_t{iY} * side + iX) * 4;
	};
	// Rock is the first cell of the second row of cells.
	EXPECT_EQ(texel(10, g_planetAtlasCell + 10)[0], 200);
	EXPECT_EQ(texel(10, g_planetAtlasCell + 10)[1], 0);
	EXPECT_EQ(texel(10, 10)[2], 255);
	EXPECT_EQ(texel(g_planetAtlasCell + 10, g_planetAtlasCell + 10)[0], 128);
}

TEST(PlanetLayers, TheLayerSettingsAreClamped) {
	PlanetSettings settings;
	settings.layers[0].tiling = -4.f;
	settings.layers[1].color = {2.f, -1.f, 0.5f};
	settings.rockBlend = 7.f;
	settings.textureFadeStart = 500.f;
	settings.textureFadeEnd = 100.f;
	const auto clamped = settings.clamped();
	EXPECT_GT(clamped.layers[0].tiling, 0.f);
	EXPECT_FLOAT_EQ(clamped.layers[1].color.x(), 1.f);
	EXPECT_FLOAT_EQ(clamped.layers[1].color.y(), 0.f);
	EXPECT_FLOAT_EQ(clamped.rockBlend, 1.f);
	EXPECT_GE(clamped.textureFadeEnd, clamped.textureFadeStart);
}

TEST(PlanetLayers, ALayeredPlanetBuildsItsTerrainOnTheNullBackend) {
	Renderer renderer{gpu::RenderAPI::Type::Null};
	auto settings = flatSettings();
	settings.layered = true;
	PlanetTerrain terrain;
	terrain.setSurface(mkShared<const PlanetSurface>(settings, PlanetHeightMap{}, 3));
	for (int frame = 0; frame < 5; ++frame) terrain.update(renderer, {0.0, 1003.0, 0.0}, false, nullptr);
	EXPECT_GT(terrain.getStats().drawn, 0u);
	EXPECT_FALSE(terrain.getLayerTable());
}
