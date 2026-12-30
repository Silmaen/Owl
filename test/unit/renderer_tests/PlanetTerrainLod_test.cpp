/**
 * @file PlanetTerrainLod_test.cpp
 * @author Silmaen
 * @date 23/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <renderer/PlanetTerrain.h>
#include <renderer/QualitySettings.h>
#include <renderer/Renderer.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <unordered_set>
#include <vector>

using namespace owl;
using namespace owl::renderer;

namespace {

auto toDouble(const math::vec3& iVector) -> math::vec3d {
	return {static_cast<double>(iVector.x()), static_cast<double>(iVector.y()), static_cast<double>(iVector.z())};
}

auto roughSettings() -> PlanetSettings {
	PlanetSettings settings;
	settings.radius = 1000.0;
	settings.heightScale = 200.f;
	settings.detailAmplitude = 0.5f;
	settings.detailFrequency = 40.f;
	settings.maxLevel = 6;
	settings.chunkResolution = 8;
	return settings;
}

auto isAncestor(const PlanetChunkKey& iAncestor, PlanetChunkKey iNode) -> bool {
	if (iNode.level < iAncestor.level)
		return false;
	while (iNode.level > iAncestor.level) iNode = iNode.getParent();
	return iNode == iAncestor;
}

auto drawnKeys(const PlanetTerrain& iTerrain) -> std::vector<PlanetChunkKey> {
	std::vector<PlanetChunkKey> keys;
	for (const auto& chunk: iTerrain.getDrawList()) keys.push_back(chunk.key);
	return keys;
}

// No drawn chunk lies under another one.
auto overlaps(const std::vector<PlanetChunkKey>& iKeys) -> bool {
	for (const auto& a: iKeys)
		for (const auto& b: iKeys)
			if (!(a == b) && isAncestor(a, b))
				return true;
	return false;
}

auto vertexNormal(const PlanetChunkMesh& iMesh, const uint32_t iSide, const uint32_t iI, const uint32_t iJ)
		-> math::vec3d {
	return toDouble(iMesh.vertices[size_t{iJ} * iSide + iI].normal).normalized();
}

}// namespace

TEST(PlanetGeomorph, AChunkCarriesTheNormalAndTheHeightValueOfItsParent) {
	auto settings = roughSettings();
	settings.geomorphRange = 0.5f;
	const PlanetSurface surface{settings, {}, 3};
	// The second column, first row of its parent.
	const PlanetChunkKey key{.face = 2, .level = 3, .x = 5, .y = 2};
	const auto child = buildPlanetChunk(surface, key);
	const auto parent = buildPlanetChunk(surface, key.getParent());
	const uint32_t res = settings.chunkResolution;
	const uint32_t side = res + 1;
	const uint32_t offsetX = res;
	double largestTurn = 0.0;
	for (uint32_t j = 0; j < side; ++j) {
		for (uint32_t i = 0; i < side; ++i) {
			const auto& vertex = child.vertices[size_t{j} * side + i];
			const math::vec3d carried =
					toDouble(math::vec3{vertex.tileRect.x(), vertex.tileRect.y(), vertex.tileRect.z()});
			const uint32_t gx = i + offsetX;
			const uint32_t oddX = gx & 1u;
			const uint32_t oddY = j & 1u;
			// The parent vertices on both sides (the same one for an even vertex).
			const uint32_t ax = (gx - oddX) / 2;
			const uint32_t ay = (j - oddY) / 2;
			const uint32_t bx = (gx + oddX) / 2;
			const uint32_t by = (j + oddY) / 2;
			const math::vec3d expected =
					(vertexNormal(parent, side, ax, ay) + vertexNormal(parent, side, bx, by)).normalized();
			EXPECT_NEAR((carried.normalized() - expected).norm(), 0.0, 1e-3) << i << ", " << j;
			const float parentValue =
					(parent.vertices[size_t{ay} * side + ax].uv.x() + parent.vertices[size_t{by} * side + bx].uv.x()) *
					0.5f;
			EXPECT_NEAR(vertex.tileRect.w(), parentValue, 1e-4f);
			if (oddX == 0 && oddY == 0) {
				const math::vec3d here = child.center + toDouble(vertex.position);
				const math::vec3d there = parent.center + toDouble(parent.vertices[size_t{ay} * side + ax].position);
				EXPECT_NEAR((here - there).norm(), 0.0, 1e-3);
			}
			largestTurn = std::max(largestTurn, (carried.normalized() - toDouble(vertex.normal).normalized()).norm());
		}
	}
	// The detail of the child bends its normals away from those of its parent.
	EXPECT_GT(largestTurn, 0.01);
	// Without geomorphing, the vertices keep the whole texture as their sub-rect.
	settings.geomorphRange = 0.f;
	for (const auto& vertex: buildPlanetChunk(PlanetSurface{settings, {}, 3}, key).vertices)
		EXPECT_EQ(vertex.tileRect, (math::vec4{0.f, 0.f, 1.f, 1.f}));
}

TEST(PlanetGeomorph, ASplitKeepsTheParentUntilItsFourChildrenAreBuilt) {
	Renderer renderer{gpu::RenderAPI::Type::Null};
	PlanetTerrain terrain;
	terrain.setSurface(mkShared<const PlanetSurface>(roughSettings(), PlanetHeightMap{}, 3));
	terrain.update(renderer, {0.0, 3000.0, 0.0}, false, nullptr);
	// Near the ground, the builds of a frame cover a part of the selection only.
	bool waited = false;
	for (int frame = 0; frame < 60; ++frame) {
		terrain.update(renderer, {0.0, 1003.0, 0.0}, false, nullptr);
		const auto drawn = drawnKeys(terrain);
		ASSERT_FALSE(overlaps(drawn));
		const auto selection = terrain.getSelection();
		std::unordered_set<uint64_t> drawnSet;
		for (const auto& key: drawn) drawnSet.insert(key.packed());
		for (const auto& key: drawn) {
			if (key.level == 0)
				continue;
			// A drawn chunk below its parent: every selected leaf under that parent is drawn as itself or covered by
			// another child, never by a chunk standing in above the parent.
			const auto parent = key.getParent();
			for (const auto& leaf: selection) {
				if (!isAncestor(parent, leaf))
					continue;
				const bool covered = std::ranges::any_of(drawn, [&](const PlanetChunkKey& iDrawn) -> bool {
					return isAncestor(iDrawn, leaf) || isAncestor(leaf, iDrawn);
				});
				EXPECT_TRUE(covered);
				const bool standIn = std::ranges::any_of(drawn, [&](const PlanetChunkKey& iDrawn) -> bool {
					return iDrawn.level < parent.level && isAncestor(iDrawn, leaf);
				});
				EXPECT_FALSE(standIn);
			}
		}
		waited = waited || terrain.getStats().drawn != terrain.getStats().selected;
		if (frame > 2 && terrain.getStats().drawn == terrain.getStats().selected)
			break;
	}
	EXPECT_TRUE(waited);
	EXPECT_EQ(terrain.getStats().drawn, terrain.getStats().selected);
}

TEST(PlanetGeomorph, AMergeKeepsTheChildrenUntilTheParentIsBuilt) {
	Renderer renderer{gpu::RenderAPI::Type::Null};
	PlanetTerrain terrain;
	terrain.setSurface(mkShared<const PlanetSurface>(roughSettings(), PlanetHeightMap{}, 3));
	// Straight to the ground: the levels between the roots and the leaves are never built.
	for (int frame = 0; frame < 60; ++frame) terrain.update(renderer, {0.0, 1003.0, 0.0}, false, nullptr);
	ASSERT_EQ(terrain.getStats().drawn, terrain.getStats().selected);
	const auto before = drawnKeys(terrain);
	// A coarser quality merges the leaves where they are, the horizon unchanged.
	renderer.setQuality(QualitySettings::fromPreset(QualityPreset::Medium));
	terrain.update(renderer, {0.0, 1003.0, 0.0}, false, nullptr);
	const auto drawn = drawnKeys(terrain);
	EXPECT_FALSE(overlaps(drawn));
	const auto areaOf = [](const PlanetChunkKey& iKey) -> double { return std::ldexp(1.0, -2 * iKey.level); };
	const auto coveredBefore = [&](const PlanetChunkKey& iLeaf) -> bool {
		double covered = 0.0;
		for (const auto& key: before)
			if (isAncestor(iLeaf, key))
				covered += areaOf(key);
		return covered >= areaOf(iLeaf) * (1.0 - 1e-9);
	};
	// A face whose leaves the chunks drawn before covered whole (the horizon moved away elsewhere).
	std::array<bool, g_planetFaces> faceCovered{};
	faceCovered.fill(true);
	for (const auto& leaf: terrain.getSelection())
		faceCovered[leaf.face] = faceCovered[leaf.face] && coveredBefore(leaf);
	size_t merging = 0;
	for (const auto& leaf: terrain.getSelection()) {
		if (!faceCovered[leaf.face])
			continue;
		// The leaf is drawn, or the chunks drawn before still are: never an ancestor instead.
		const bool standIn = std::ranges::any_of(drawn, [&](const PlanetChunkKey& iDrawn) -> bool {
			return iDrawn.level < leaf.level && isAncestor(iDrawn, leaf);
		});
		EXPECT_FALSE(standIn);
		if (std::ranges::any_of(drawn, [&](const PlanetChunkKey& iDrawn) -> bool {
				return iDrawn.level > leaf.level && isAncestor(leaf, iDrawn);
			}))
			++merging;
	}
	EXPECT_GT(merging, 0u);
}

TEST(PlanetGeomorph, TheAncestorsOfTheDrawnChunksStayCached) {
	Renderer renderer{gpu::RenderAPI::Type::Null};
	PlanetTerrain terrain;
	terrain.setSurface(mkShared<const PlanetSurface>(roughSettings(), PlanetHeightMap{}, 3));
	const auto settle = [&]() -> void {
		for (int frame = 0; frame < 60; ++frame) {
			terrain.update(renderer, {0.0, 1003.0, 0.0}, false, nullptr);
			if (terrain.getStats().drawn == terrain.getStats().selected && terrain.getStats().pending == 0)
				break;
		}
	};
	// The coarser levels built first, then the finer ones drawn for longer than a chunk stays cached unused.
	renderer.setQuality(QualitySettings::fromPreset(QualityPreset::Medium));
	settle();
	renderer.setQuality(QualitySettings::fromPreset(QualityPreset::High));
	settle();
	for (uint32_t frame = 0; frame < 2 * PlanetTerrain::g_cacheFrames; ++frame)
		terrain.update(renderer, {0.0, 1003.0, 0.0}, false, nullptr);
	const uint64_t built = terrain.getStats().built;
	renderer.setQuality(QualitySettings::fromPreset(QualityPreset::Medium));
	terrain.update(renderer, {0.0, 1003.0, 0.0}, false, nullptr);
	EXPECT_EQ(terrain.getStats().built, built);
	EXPECT_EQ(terrain.getStats().drawn, terrain.getStats().selected);
}

TEST(PlanetGeomorph, AStillEyeDrawsItsSelection) {
	Renderer renderer{gpu::RenderAPI::Type::Null};
	PlanetTerrain terrain;
	terrain.setSurface(mkShared<const PlanetSurface>(roughSettings(), PlanetHeightMap{}, 3));
	for (int frame = 0; frame < 60; ++frame) terrain.update(renderer, {0.0, 1003.0, 0.0}, false, nullptr);
	const auto drawn = drawnKeys(terrain);
	const auto selection = terrain.getSelection();
	ASSERT_EQ(drawn.size(), selection.size());
	for (size_t index = 0; index < drawn.size(); ++index) EXPECT_EQ(drawn[index], selection[index]);
}

TEST(PlanetQuality, TheLodBiasScalesTheSplitDistanceAndTheDeepestLevel) {
	const auto settings = roughSettings();
	const auto same = biasPlanetDetail(settings, 0.f);
	EXPECT_FLOAT_EQ(same.lodFactor, settings.lodFactor);
	EXPECT_EQ(same.maxLevel, settings.maxLevel);
	const auto low = biasPlanetDetail(settings, 2.f);
	EXPECT_FLOAT_EQ(low.lodFactor, settings.lodFactor * 0.25f);
	EXPECT_EQ(low.maxLevel, settings.maxLevel - 2);
	const auto fine = biasPlanetDetail(settings, -1.f);
	EXPECT_FLOAT_EQ(fine.lodFactor, settings.lodFactor * 2.f);
	EXPECT_EQ(fine.maxLevel, settings.maxLevel + 1);
	auto shallow = settings;
	shallow.maxLevel = 1;
	EXPECT_EQ(biasPlanetDetail(shallow, 4.f).maxLevel, 0u);
}

TEST(PlanetQuality, ALowPresetDrawsACoarserTerrain) {
	const auto surface = mkShared<const PlanetSurface>(roughSettings(), PlanetHeightMap{}, 3);
	const auto deepestOf = [](const std::span<const PlanetChunkKey> iLeaves) -> uint32_t {
		uint32_t deepest = 0;
		for (const auto& leaf: iLeaves) deepest = std::max<uint32_t>(deepest, leaf.level);
		return deepest;
	};
	Renderer high{gpu::RenderAPI::Type::Null};
	PlanetTerrain highTerrain;
	highTerrain.setSurface(surface);
	highTerrain.update(high, {0.0, 1003.0, 0.0}, false, nullptr);
	Renderer low{gpu::RenderAPI::Type::Null};
	low.setQuality(QualitySettings::fromPreset(QualityPreset::Low));
	PlanetTerrain lowTerrain;
	lowTerrain.setSurface(surface);
	lowTerrain.update(low, {0.0, 1003.0, 0.0}, false, nullptr);
	EXPECT_EQ(deepestOf(highTerrain.getSelection()), 6u);
	EXPECT_EQ(deepestOf(lowTerrain.getSelection()), 4u);
	EXPECT_LT(lowTerrain.getSelection().size(), highTerrain.getSelection().size());
}

TEST(PlanetDetail, TheDefaultOctavesKeepTheDetailAndMoreOctavesAddFinerOnes) {
	const auto settings = roughSettings();
	EXPECT_EQ(settings.detailOctaves, 4u);
	EXPECT_FLOAT_EQ(settings.detailLacunarity, 2.f);
	EXPECT_FLOAT_EQ(settings.detailGain, 0.5f);
	const PlanetSurface base{settings, {}, 3};
	auto single = settings;
	single.detailOctaves = 1;
	const PlanetSurface coarse{single, {}, 3};
	auto many = settings;
	many.detailOctaves = 8;
	const PlanetSurface fine{many, {}, 3};
	double coarseDelta = 0.0;
	double fineDelta = 0.0;
	for (int step = 0; step < 64; ++step) {
		const math::vec3d direction = math::vec3d{std::cos(step * 0.1), 1.0, std::sin(step * 0.07)}.normalized();
		coarseDelta = std::max(coarseDelta,
							   static_cast<double>(std::abs(coarse.getValue(direction) - base.getValue(direction))));
		fineDelta =
				std::max(fineDelta, static_cast<double>(std::abs(fine.getValue(direction) - base.getValue(direction))));
	}
	EXPECT_GT(coarseDelta, 1e-3);
	EXPECT_GT(fineDelta, 1e-5);
	auto wild = settings;
	wild.detailOctaves = 40;
	wild.detailLacunarity = 9.f;
	wild.detailGain = -1.f;
	wild.detailMask = 3.f;
	wild.microAmplitude = -2.f;
	const auto clamped = wild.clamped();
	EXPECT_EQ(clamped.detailOctaves, g_planetMaxDetailOctaves);
	EXPECT_FLOAT_EQ(clamped.detailLacunarity, 4.f);
	EXPECT_FLOAT_EQ(clamped.detailGain, 0.f);
	EXPECT_FLOAT_EQ(clamped.detailMask, 1.f);
	EXPECT_FLOAT_EQ(clamped.microAmplitude, 0.f);
}

TEST(PlanetDetail, TheMaskKeepsThePlainsSmoothAndThePeaksRough) {
	auto settings = roughSettings();
	settings.detailMask = 1.f;
	const auto flatMap = [](const float iValue) -> PlanetHeightMap {
		return {.size = {2, 2}, .values = {iValue, iValue, iValue, iValue}, .packed = {}};
	};
	const PlanetSurface plains{settings, flatMap(0.f), 3};
	const PlanetSurface peaks{settings, flatMap(1.f), 3};
	auto unmasked = settings;
	unmasked.detailMask = 0.f;
	const PlanetSurface reference{unmasked, flatMap(1.f), 3};
	for (int step = 0; step < 16; ++step) {
		const math::vec3d direction = math::vec3d{std::cos(step * 0.4), 0.5, std::sin(step * 0.4)}.normalized();
		EXPECT_FLOAT_EQ(plains.getValue(direction), 0.f);
		EXPECT_FLOAT_EQ(peaks.getValue(direction), reference.getValue(direction));
	}
}

TEST(PlanetDetail, TheMicroReliefIsDrawnNearTheGroundAndLeavesTheCollision) {
	auto settings = roughSettings();
	const PlanetSurface smooth{settings, {}, 3};
	settings.microAmplitude = 2.f;
	settings.microWavelength = 16.f;
	const PlanetSurface micro{settings, {}, 3};
	const auto largestGap = [&micro](const PlanetChunkMesh& iMesh) -> double {
		double gap = 0.0;
		for (const auto& vertex: iMesh.vertices) {
			const math::vec3d point = iMesh.center + toDouble(vertex.position);
			gap = std::max(gap, std::abs(point.norm() - micro.getSurfaceRadius(point.normalized())));
		}
		return gap;
	};
	// The quads of the deepest level are finer than the wavelength; those of level 2 are far coarser.
	const PlanetChunkKey deep{.face = 2, .level = 6, .x = 32, .y = 32};
	const PlanetChunkKey coarse{.face = 2, .level = 2, .x = 2, .y = 2};
	// The grid vertices only, the skirts dropped below it.
	const size_t grid = size_t{settings.chunkResolution + 1} * (settings.chunkResolution + 1);
	auto deepMesh = buildPlanetChunk(micro, deep);
	deepMesh.vertices.resize(grid);
	const double deepGap = largestGap(deepMesh);
	EXPECT_GT(deepGap, 0.05);
	EXPECT_LE(deepGap, 2.0 + 1e-3);
	auto coarseMesh = buildPlanetChunk(micro, coarse);
	coarseMesh.vertices.resize(grid);
	EXPECT_LT(largestGap(coarseMesh), 1e-2);
	for (int step = 0; step < 16; ++step) {
		const math::vec3d direction = math::vec3d{std::cos(step * 0.4), 1.0, std::sin(step * 0.4)}.normalized();
		EXPECT_DOUBLE_EQ(micro.getSurfaceRadius(direction), smooth.getSurfaceRadius(direction));
		EXPECT_LE(std::abs(micro.getMicroRelief(direction)), 2.0);
	}
	EXPECT_DOUBLE_EQ(smooth.getMicroRelief({0.0, 1.0, 0.0}), 0.0);
}
