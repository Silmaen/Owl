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
#include <math/matrixCreation.h>
#include <math/trigonometry.h>
#include <renderer/Camera.h>
#include <renderer/PlanetScatter.h>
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
#include <span>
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
	PlanetHeightMap map{.size = {4, 4}, .values = std::vector<float>(16, 0.8f), .packed = {}};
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

TEST(PlanetTerrain, ABodyWithoutASeaKeepsItsReliefAndLayersBelowTheSeaLevel) {
	auto settings = flatSettings();
	settings.heightScale = 100.f;
	settings.seaLevel = 0.3f;
	EXPECT_TRUE(settings.hasSea());
	// No ocean and no sea liquid: no sea.
	settings.seaLiquid.clear();
	EXPECT_FALSE(settings.hasSea());
	settings.seaLiquid = "water";
	settings.sea = false;
	EXPECT_FALSE(settings.hasSea());
	settings.ocean = true;
	EXPECT_FALSE(settings.hasSea());
	settings.ocean = false;
	const PlanetHeightMap map{.size = {4, 4}, .values = std::vector<float>(16, 0.1f), .packed = {}};
	const PlanetSurface dry{settings, map, 7};
	EXPECT_NEAR(dry.getSurfaceRadius({0.0, 0.0, 1.0}), 1000.0 - 20.0, 1e-3);
	EXPECT_FALSE(dry.hasLiquidMeshes());
	EXPECT_LE(dry.getMinSurfaceRadius(), 980.0);
	// The layers, not the sea, below the sea level.
	const auto weights = computePlanetLayerWeights(
			settings, {.altitude = -0.3f, .steepness = 0.f, .latitude = 0.f, .biome = 0.5f, .up = {0.f, 1.f, 0.f}});
	EXPECT_FLOAT_EQ(weights.sea, 0.f);
	// The colour ramp has no sea colour.
	const auto ramp = buildPlanetColorRamp(settings, 64);
	EXPECT_EQ(ramp.front(), ramp[static_cast<size_t>(0.3f * 63.f)]);
	// The objects stand below the sea level.
	PlanetScatterRule rule{.mesh = "meshes/rock.glb", .density = 0.01f, .layers = {}, .distance = 200.f, .seed = 5};
	rule.minAltitude = -1.f;
	rule.maxSlope = 2.f;
	const auto cell = PlanetChunkKey{.face = 4, .level = getScatterCellLevel(settings, rule), .x = 0, .y = 0};
	const auto points = scatterPlanetCell(dry, rule, cell);
	ASSERT_FALSE(points.empty());
	for (const auto& point: points) EXPECT_LT(point.position.norm(), 1000.0);
	settings.sea = true;
	const PlanetSurface wet{settings, map, 7};
	EXPECT_TRUE(scatterPlanetCell(wet, rule, cell).empty());
}

TEST(PlanetTerrain, AMapWiderThan2048CellsIsPackedIn16Bits) {
	// One side past 2048 packs the map: two rows keep the test small.
	constexpr uint32_t side = 2049;
	constexpr uint32_t rows = 2;
	std::vector<float> values;
	values.reserve(size_t{side} * rows);
	for (uint32_t y = 0; y < rows; ++y)
		for (uint32_t x = 0; x < side; ++x) values.push_back(static_cast<float>(x) / static_cast<float>(side - 1));
	const auto wide = PlanetHeightMap::fromValues({side, rows}, values);
	EXPECT_TRUE(wide.values.empty());
	ASSERT_EQ(wide.packed.size(), size_t{side} * rows);
	EXPECT_FALSE(wide.empty());
	EXPECT_NEAR(wide.getCell(size_t{side} + 300), values[size_t{side} + 300], 1e-5f);
	EXPECT_NEAR(wide.sampleGrid(0.25f, 0.5f), 0.25f, 1e-4f);
	EXPECT_NEAR(wide.sampleGrid(1.f, 1.f), 1.f, 1e-5f);
	// Up to 2048 cells the values stay in single precision, clamped to [0, 1].
	const auto narrow = PlanetHeightMap::fromValues({2, 2}, {-1.f, 0.25f, 2.f, 0.5f});
	EXPECT_TRUE(narrow.packed.empty());
	EXPECT_EQ(narrow.values, (std::vector<float>{0.f, 0.25f, 1.f, 0.5f}));
	EXPECT_TRUE(PlanetHeightMap{}.empty());
}

TEST(PlanetTerrain, TheMapIsSampledWithoutSeams) {
	PlanetHeightMap map{.size = {32, 32}, .values = {}, .packed = {}};
	for (uint32_t y = 0; y < 32; ++y)
		for (uint32_t x = 0; x < 32; ++x) map.values.push_back(static_cast<float>(x + y) / 62.f);
	// Across every plane where a projection changes side, neighbouring directions give neighbouring values.
	for (const auto& [a, b]: {std::pair{math::vec3d{1e-4, 0.6, 0.8}, math::vec3d{-1e-4, 0.6, 0.8}},
							  std::pair{math::vec3d{0.6, 1e-4, 0.8}, math::vec3d{0.6, -1e-4, 0.8}},
							  std::pair{math::vec3d{0.6, 0.8, 1e-4}, math::vec3d{0.6, 0.8, -1e-4}}}) {
		EXPECT_NEAR(map.sample(a.normalized()), map.sample(b.normalized()), 1e-3);
	}
}

TEST(PlanetTerrain, SixWindowsGiveEachSideItsReliefWithoutSeams) {
	std::vector<float> values;
	for (uint32_t window = 0; window < PlanetHeightMap::g_sides; ++window)
		for (uint32_t cell = 0; cell < 64; ++cell)
			values.push_back((static_cast<float>(window) + static_cast<float>(cell % 8) / 8.f) / 6.f);
	const auto map = PlanetHeightMap::fromValues({8, 48}, values, PlanetHeightMap::g_sides);
	const PlanetHeightMap shared{.size = {8, 8}, .values = {values.begin(), values.begin() + 64}, .packed = {}};
	// Each axis reads its own window, at its centre.
	const std::vector<math::vec3d> axes{{1.0, 0.0, 0.0},  {-1.0, 0.0, 0.0}, {0.0, 1.0, 0.0},
										{0.0, -1.0, 0.0}, {0.0, 0.0, 1.0},  {0.0, 0.0, -1.0}};
	for (uint32_t side = 0; side < PlanetHeightMap::g_sides; ++side)
		EXPECT_FLOAT_EQ(map.sample(axes[side]), map.sampleGrid(0.5f, 0.5f, side));
	EXPECT_GT(map.sample(axes[1]) - map.sample(axes[0]), 0.1f);
	// The shared map reads the same with x and z swapped, the six windows do not.
	const math::vec3d a = math::vec3d{0.9, 0.2, 0.3}.normalized();
	const math::vec3d b{a.z(), a.y(), a.x()};
	EXPECT_NEAR(shared.sample(a), shared.sample(b), 1e-3f);
	EXPECT_GT(std::abs(map.sample(a) - map.sample(b)), 0.1f);
	for (const auto& [left, right]: {std::pair{math::vec3d{1e-4, 0.6, 0.8}, math::vec3d{-1e-4, 0.6, 0.8}},
									 std::pair{math::vec3d{0.6, 1e-4, 0.8}, math::vec3d{0.6, -1e-4, 0.8}},
									 std::pair{math::vec3d{0.6, 0.8, 1e-4}, math::vec3d{0.6, 0.8, -1e-4}}})
		EXPECT_NEAR(map.sample(left.normalized()), map.sample(right.normalized()), 1e-3);
}

TEST(PlanetTerrain, TheMapIsSampledThroughItsCellsWithAContinuousSlope) {
	PlanetHeightMap map{.size = {8, 8}, .values = {}, .packed = {}};
	for (uint32_t y = 0; y < 8; ++y)
		for (uint32_t x = 0; x < 8; ++x) map.values.push_back(static_cast<float>(x * x % 5 + y) / 12.f);
	const float step = 1.f / 7.f;
	// The sample passes through the value of each cell.
	EXPECT_NEAR(map.sampleGrid(3.f * step, 2.f * step), map.values[2 * 8 + 3], 1e-5f);
	// The slope is the same on both sides of a cell edge, where a bilinear sample turns sharply.
	const float edge = 3.f * step;
	const float delta = step * 1e-2f;
	const float left = (map.sampleGrid(edge, 0.5f) - map.sampleGrid(edge - delta, 0.5f)) / delta;
	const float right = (map.sampleGrid(edge + delta, 0.5f) - map.sampleGrid(edge, 0.5f)) / delta;
	EXPECT_NEAR(left, right, 0.05f * (std::abs(left) + std::abs(right)) + 1e-2f);
	// A steep step does not overshoot past the range of the map.
	const PlanetHeightMap cliff{.size = {4, 1}, .values = {0.f, 0.f, 1.f, 1.f}, .packed = {}};
	for (float u = 0.f; u <= 1.f; u += 0.05f) {
		EXPECT_GE(cliff.sampleGrid(u, 0.f), 0.f);
		EXPECT_LE(cliff.sampleGrid(u, 0.f), 1.f);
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

TEST(PlanetTerrain, ThePlanetsInScaledSpaceShareOneScaleAndKeepTheirOrder) {
	auto planet = flatSettings();
	planet.radius = 1e6;
	planet.scaledSpaceDistance = 1e7;
	auto moon = flatSettings();
	moon.radius = 2e5;
	moon.scaledSpaceDistance = 2e6;
	const math::vec3d planetCentre{0.0, 0.0, -2e7};
	const math::vec3d moonCentre{0.0, 0.0, -4e7};
	// Each at its own scale, the moon behind the planet would be drawn in front of it.
	EXPECT_LT(placePlanet(moon, moonCentre).center.norm(), placePlanet(planet, planetCentre).center.norm());
	const std::array views{PlanetInView{.settings = &planet, .centerFromEye = planetCentre},
						   PlanetInView{.settings = &moon, .centerFromEye = moonCentre}};
	const double scale = getScaledSpaceScale(views);
	EXPECT_DOUBLE_EQ(scale, 0.5);
	const auto drawnPlanet = placePlanet(planet, planetCentre, scale);
	const auto drawnMoon = placePlanet(moon, moonCentre, scale);
	ASSERT_TRUE(drawnMoon.scaledSpace);
	EXPECT_GT(drawnMoon.center.norm() - moon.radius * drawnMoon.scale,
			  drawnPlanet.center.norm() + planet.radius * drawnPlanet.scale);
	EXPECT_NEAR(moon.radius * drawnMoon.scale / drawnMoon.center.norm(), moon.radius / moonCentre.norm(), 1e-12);
	EXPECT_DOUBLE_EQ(getScaledSpaceScale({}), 1.0);
	EXPECT_DOUBLE_EQ(getScaledSpaceScale(std::span{views}.first(0)), 1.0);
}

TEST(PlanetTerrain, AScaledPlanetStaysBehindANearerFullScalePlanet) {
	auto home = flatSettings();
	home.radius = 6e6;
	home.scaledSpaceDistance = 1e8;
	auto moon = flatSettings();
	moon.radius = 1e6;
	moon.scaledSpaceDistance = 2e6;
	const math::vec3d homeCentre{0.0, 0.0, -1.5e7};
	const math::vec3d moonCentre{0.0, 0.0, -4e8};
	const std::array views{PlanetInView{.settings = &home, .centerFromEye = homeCentre},
						   PlanetInView{.settings = &moon, .centerFromEye = moonCentre}};
	const double scale = getScaledSpaceScale(views);
	const auto drawnMoon = placePlanet(moon, moonCentre, scale);
	EXPECT_FALSE(placePlanet(home, homeCentre, scale).scaledSpace);
	EXPECT_GE(drawnMoon.center.norm() - moon.radius * drawnMoon.scale, homeCentre.norm() + home.radius - 1e-6);
	EXPECT_LE(scale, 1.0);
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

TEST(PlanetTerrain, AFarTerrainKeepsItsRootChunksOnly) {
	Renderer renderer{gpu::RenderAPI::Type::Null};
	PlanetTerrain terrain;
	terrain.setSurface(mkShared<const PlanetSurface>(flatSettings(), PlanetHeightMap{}, 3));
	const math::vec3d eye{0.0, 1003.0, 0.0};
	for (int frame = 0; frame < 40; ++frame) terrain.update(renderer, eye, false, nullptr);
	const auto whole = terrain.getMemory();
	const auto drawn = terrain.getStats().drawn;
	EXPECT_GT(whole.roots, 0u);
	EXPECT_GT(whole.chunks, whole.roots);
	terrain.setFar(true);
	terrain.update(renderer, eye, false, nullptr);
	EXPECT_TRUE(terrain.isFar());
	EXPECT_EQ(terrain.getMemory().chunks, whole.roots);
	EXPECT_EQ(terrain.getDrawList().size(), 6u);
	// Back near, the root chunks are drawn until the finer ones are built: never a hole.
	terrain.setFar(false);
	terrain.update(renderer, eye, false, nullptr);
	std::vector<PlanetChunkKey> standIns;
	for (const auto& chunk: terrain.getDrawList()) standIns.push_back(chunk.key);
	for (int frame = 0; frame < 40; ++frame) terrain.update(renderer, eye, false, nullptr);
	EXPECT_EQ(terrain.getStats().drawn, drawn);
	for (const auto& chunk: terrain.getDrawList())
		EXPECT_TRUE(std::ranges::any_of(standIns, [&chunk](const PlanetChunkKey& iKey) -> bool {
			return iKey == chunk.key || isAncestor(iKey, chunk.key);
		}));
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

TEST(PlanetTerrain, ACloudLayerIsMarchedWithinItsRange) {
	const auto settings = flatSettings();
	PlanetShell clouds;
	clouds.height = 100.f;
	clouds.thickness = 200.f;
	clouds.volumetric = true;
	clouds.volumetricRange = 5000.f;
	const PlanetPlacement near{.center = {0.0, -1300.0, 0.0}, .scale = 1.0, .scaledSpace = false};
	const PlanetPlacement far{.center = {0.0, -7000.0, 0.0}, .scale = 1.0, .scaledSpace = false};
	EXPECT_TRUE(isCloudLayerMarched(settings, clouds, near));
	EXPECT_FALSE(isCloudLayerMarched(settings, clouds, far));
	PlanetShell flat = clouds;
	flat.volumetric = false;
	EXPECT_FALSE(isCloudLayerMarched(settings, flat, near));
	PlanetShell ring = clouds;
	ring.kind = PlanetShellKind::Ring;
	EXPECT_FALSE(isCloudLayerMarched(settings, ring, near));
	PlanetShell hidden = clouds;
	hidden.opacity = 0.f;
	EXPECT_FALSE(isCloudLayerMarched(settings, hidden, near));
}

TEST(PlanetTerrain, ADepthPassKeepsTheCloudLayersForTheCloudTarget) {
	Renderer renderer{gpu::RenderAPI::Type::Null};
	auto settings = flatSettings();
	PlanetShell clouds;
	clouds.height = 100.f;
	clouds.thickness = 200.f;
	clouds.volumetric = true;
	settings.shells.push_back(clouds);
	PlanetTerrain terrain;
	terrain.setSurface(mkShared<const PlanetSurface>(settings, PlanetHeightMap{}, 3));
	PlanetDrawParams params;
	params.settings = &settings;
	params.placement = {.center = {0.0, -1010.0, 0.0}, .scale = 1.0, .scaledSpace = false};
	auto& planet = renderer.getPlanet();
	planet.resetStats();
	const Camera camera;
	// The depth pass keeps the layer, draws no shell and counts no planet; marching the layer empties the list.
	planet.setCloudCapture(true);
	planet.beginScene(camera);
	planet.drawPlanet(terrain, params);
	planet.endScene();
	planet.setCloudCapture(false);
	EXPECT_EQ(planet.getStats().planets, 0u);
	EXPECT_EQ(planet.getStats().shells, 0u);
	planet.drawClouds(nullptr);
	EXPECT_EQ(planet.getStats().marchedClouds, 1u);
	planet.drawClouds(nullptr);
	EXPECT_EQ(planet.getStats().marchedClouds, 1u);
	// The colour pass queues the layer and keeps nothing for the cloud target.
	planet.beginScene(camera);
	planet.drawPlanet(terrain, params);
	planet.endScene();
	EXPECT_EQ(planet.getStats().planets, 1u);
	EXPECT_EQ(planet.getStats().shells, 1u);
	EXPECT_EQ(planet.getStats().cloudComposites, 0u);
	planet.drawClouds(nullptr);
	EXPECT_EQ(planet.getStats().marchedClouds, 1u);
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

TEST(PlanetTerrain, LandformsRaiseAndLowerTheGroundAtTheirPlace) {
	auto settings = flatSettings();
	settings.heightScale = 100.f;
	settings.seaLevel = 0.f;
	PlanetLandform basin;
	basin.axis = {0.f, 0.f, 2.f};
	basin.angle = 20.f;
	basin.width = 10.f;
	basin.height = -0.2f;
	PlanetLandform ridge;
	ridge.kind = PlanetLandformKind::Band;
	ridge.axis = {0.f, 1.f, 0.f};
	ridge.angle = 90.f;
	ridge.width = 5.f;
	ridge.height = 0.3f;
	settings.landforms = {basin, ridge};
	const PlanetSurface surface{settings, {}, 1};
	const math::vec3d inBasin{0.0, 0.0, 1.0};
	const math::vec3d onRidge{1.0, 0.0, 0.0};
	const math::vec3d elsewhere = math::vec3d{1.0, 1.0, 0.0}.normalized();
	EXPECT_NEAR(surface.getValue(inBasin), 0.5f - 0.2f + 0.3f, 1e-5f);
	EXPECT_NEAR(surface.getValue(onRidge), 0.8f, 1e-5f);
	EXPECT_NEAR(surface.getValue(elsewhere), 0.5f, 1e-5f);
	EXPECT_NEAR(basin.getPresence(math::vec3d{0.0, std::sin(0.4363), std::cos(0.4363)}), 0.5f, 1e-3f);
	EXPECT_GE(surface.getMaxSurfaceRadius(), surface.getSurfaceRadius(onRidge));
	EXPECT_LE(surface.getMinSurfaceRadius(), surface.getSurfaceRadius(inBasin));
	PlanetLandform wild;
	wild.axis = {0.f, 0.f, 0.f};
	wild.angle = 400.f;
	wild.height = 9.f;
	const auto clamped = wild.clamped();
	EXPECT_EQ(clamped.axis, PlanetLandform{}.axis);
	EXPECT_FLOAT_EQ(clamped.angle, 180.f);
	EXPECT_FLOAT_EQ(clamped.height, 2.f);
}

TEST(PlanetTerrain, StampsFlattenRaiseAndDigTheGroundInOrder) {
	auto settings = flatSettings();
	settings.heightScale = 100.f;
	settings.seaLevel = 0.f;
	const double radius = settings.radius;
	const auto at = [radius](const double iMetres) -> math::vec3d {
		return math::vec3d{std::sin(iMetres / radius), 0.0, std::cos(iMetres / radius)};
	};
	const PlanetStamp pad{.kind = PlanetStampKind::Flatten,
						  .direction = {0.f, 0.f, 1.f},
						  .radius = 20.f,
						  .falloff = 10.f,
						  .height = 80.f};
	const PlanetStamp pit{.kind = PlanetStampKind::Dig,
						  .direction = {0.f, 0.f, 1.f},
						  .radius = 5.f,
						  .falloff = 0.f,
						  .height = 30.f};
	settings.stamps = {pad, pit};
	const PlanetSurface surface{settings, {}, 1};
	EXPECT_NEAR(surface.getValue(at(10.0)), 0.8f, 1e-4f) << "flattened to 80 m";
	EXPECT_NEAR(surface.getValue(at(0.0)), 0.5f, 1e-4f) << "then dug 30 m";
	EXPECT_NEAR(surface.getValue(at(25.0)), 0.65f, 1e-3f) << "half way through the falloff";
	EXPECT_NEAR(surface.getValue(at(40.0)), 0.5f, 1e-5f) << "untouched beyond";
	EXPECT_GE(surface.getMaxSurfaceRadius(), surface.getSurfaceRadius(at(10.0)));
	EXPECT_LE(surface.getMinSurfaceRadius(), surface.getSurfaceRadius(at(0.0)));
	settings.stamps = {PlanetStamp{.kind = PlanetStampKind::Raise,
								   .direction = {0.f, 0.f, 1.f},
								   .radius = 5.f,
								   .falloff = 0.f,
								   .height = 10.f}};
	EXPECT_NEAR(PlanetSurface(settings, {}, 1).getValue(at(0.0)), 0.6f, 1e-4f);
	const auto clamped = PlanetStamp{.direction = {0.f, 0.f, 0.f}, .radius = -3.f}.clamped();
	EXPECT_FLOAT_EQ(clamped.radius, 0.f);
	EXPECT_FLOAT_EQ(clamped.direction.y(), 1.f);
}

TEST(PlanetTerrain, AChunkIsHeldByItsExtentAndCulledOutOfTheView) {
	auto settings = flatSettings();
	settings.heightScale = 80.f;
	settings.detailAmplitude = 0.3f;
	settings.detailFrequency = 20.f;
	settings.geomorphRange = 1.f;
	const PlanetSurface surface{settings, {}, 4};
	const auto mesh = buildPlanetChunk(surface, {.face = 2, .level = 3, .x = 2, .y = 5});
	ASSERT_FALSE(mesh.vertices.empty());
	EXPECT_GT(mesh.extent, 0.0);
	for (const auto& vertex: mesh.vertices) EXPECT_LE(static_cast<double>(vertex.position.norm()), mesh.extent);
	// A camera at the origin looking down -Z.
	const auto frustum =
			math::Frustum::fromViewProjection(math::perspectiveReversedZ(math::radians(90.f), 1.f, 1.f, 1e6f));
	EXPECT_TRUE(isPlanetChunkInView(frustum, {0.0, 0.0, -100.0}, 10.0));
	EXPECT_FALSE(isPlanetChunkInView(frustum, {0.0, 0.0, 100.0}, 10.0));
	EXPECT_FALSE(isPlanetChunkInView(frustum, {500.0, 0.0, -100.0}, 10.0));
	// A chunk round the eye, or reaching into the view, stays.
	EXPECT_TRUE(isPlanetChunkInView(frustum, {0.0, 0.0, 5.0}, 10.0));
	EXPECT_TRUE(isPlanetChunkInView(frustum, {150.0, 0.0, -100.0}, 60.0));
	// Behind the camera on the ground of a large planet, most of the drawn chunks go.
	PlanetTerrain terrain;
	auto large = flatSettings();
	large.radius = 6.4e6;
	large.heightScale = 2000.f;
	large.maxLevel = 12;
	terrain.setSurface(mkShared<const PlanetSurface>(large, PlanetHeightMap{}, 3));
	const math::vec3d eye{0.0, 6.4e6 + 1500.0, 0.0};
	Renderer renderer{gpu::RenderAPI::Type::Null};
	for (int frame = 0; frame < 60; ++frame) terrain.update(renderer, eye, false, nullptr);
	ASSERT_FALSE(terrain.getDrawList().empty());
	size_t kept = 0;
	for (const auto& chunk: terrain.getDrawList()) {
		EXPECT_GT(chunk.extent, 0.0);
		// Looking down -Z from the eye: the chunks relative to it.
		kept += isPlanetChunkInView(frustum, chunk.center - eye, chunk.extent) ? 1u : 0u;
	}
	EXPECT_LT(kept, terrain.getDrawList().size());
}
