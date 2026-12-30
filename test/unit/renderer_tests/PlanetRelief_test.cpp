/**
 * @file PlanetRelief_test.cpp
 * @author Silmaen
 * @date 28/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <renderer/PlanetRelief.h>
#include <renderer/PlanetTerrain.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

using namespace owl;
using namespace owl::renderer;

namespace {

auto smoothSettings() -> PlanetSettings {
	PlanetSettings settings;
	settings.radius = 1000.0;
	settings.detailAmplitude = 0.f;
	settings.maxLevel = 6;
	settings.chunkResolution = 8;
	return settings;
}

auto decode(const std::vector<uint8_t>& iTexels, const size_t iTexel) -> math::vec3d {
	const auto component = [&](const size_t iOffset) -> double {
		return static_cast<double>(iTexels[iTexel * 4 + iOffset]) / 255.0 * 2.0 - 1.0;
	};
	return math::vec3d{component(0), component(1), component(2)}.normalized();
}

}// namespace

TEST(PlanetRelief, SideFollowsTheHeightMapAndTheDetail) {
	const PlanetSurface smooth{smoothSettings(), {}, 1};
	EXPECT_EQ(getPlanetReliefSide(smooth), 0u);
	PlanetHeightMap map{.size = {256, 256}, .values = std::vector<float>(size_t{256} * 256, 0.5f), .packed = {}};
	const PlanetSurface mapped{smoothSettings(), map, 1};
	EXPECT_EQ(getPlanetReliefSide(mapped), 192u);
	map = {.size = {2048, 2048}, .values = std::vector<float>(size_t{2048} * 2048, 0.5f), .packed = {}};
	EXPECT_EQ(getPlanetReliefSide(PlanetSurface{smoothSettings(), map, 1}), g_planetReliefSmallSide);
	// A large body: the side follows its size, up to the widest.
	auto large = smoothSettings();
	large.radius = 6.5e5;
	EXPECT_EQ(getPlanetReliefSide(PlanetSurface{large, map, 1}), 1536u);
	large.detailAmplitude = 0.1f;
	large.detailFrequency = 300.f;
	large.detailOctaves = 6;
	EXPECT_EQ(getPlanetReliefSide(PlanetSurface{large, map, 1}), g_planetReliefMaxSide);
	large.radius = 2.5e5;
	EXPECT_EQ(getPlanetReliefSide(PlanetSurface{large, map, 1}), 800u);
	auto detailed = smoothSettings();
	detailed.detailAmplitude = 0.1f;
	detailed.detailFrequency = 3.f;
	detailed.detailOctaves = 1;
	EXPECT_EQ(getPlanetReliefSide(PlanetSurface{detailed, {}, 1}), g_planetReliefMinSide);
}

TEST(PlanetRelief, FacesCoverTheSphereByTheirMajorAxis) {
	const std::array<math::vec3d, g_planetReliefFaces> centres{math::vec3d{1.0, 0.0, 0.0}, math::vec3d{-1.0, 0.0, 0.0},
															   math::vec3d{0.0, 1.0, 0.0}, math::vec3d{0.0, -1.0, 0.0},
															   math::vec3d{0.0, 0.0, 1.0}, math::vec3d{0.0, 0.0, -1.0}};
	for (uint8_t face = 0; face < g_planetReliefFaces; ++face) {
		const auto centre = getPlanetReliefDirection(face, 0.0, 0.0);
		EXPECT_NEAR((centre - centres[face]).norm(), 0.0, 1e-12) << int{face};
		EXPECT_NEAR(getPlanetReliefDirection(face, 1.0, -1.0).norm(), 1.0, 1e-12);
	}
	const auto corner = getPlanetReliefDirection(2, 1.0, 1.0);
	EXPECT_NEAR(corner.x(), corner.y(), 1e-12);
	EXPECT_NEAR(corner.z(), corner.y(), 1e-12);
}

TEST(PlanetRelief, NormalsMatchTheGroundNormals) {
	const PlanetSurface smooth{smoothSettings(), {}, 1};
	constexpr uint32_t side = 32;
	for (uint8_t face = 0; face < g_planetReliefFaces; ++face) {
		const auto texels = buildPlanetReliefFace(smooth, face, side);
		ASSERT_EQ(texels.size(), size_t{side} * side * 4);
		for (const auto& [i, j]: {std::pair{0u, 0u}, std::pair{side / 2, side / 3}, std::pair{side - 1, side - 1}}) {
			const double u = -1.0 + 2.0 * (static_cast<double>(i) + 0.5) / side;
			const double v = -1.0 + 2.0 * (static_cast<double>(j) + 0.5) / side;
			const auto up = getPlanetReliefDirection(face, u, v);
			const auto normal = decode(texels, static_cast<size_t>(j) * side + i);
			EXPECT_GT(normal * smooth.getGroundNormal(up), 0.9999) << int{face} << " " << i << " " << j;
			EXPECT_EQ(texels[(static_cast<size_t>(j) * side + i) * 4 + 3], 255);
		}
	}
	EXPECT_TRUE(buildPlanetReliefFace(smooth, 0, 0).empty());
}

TEST(PlanetRelief, AtlasPlacesTheFacesThreeAcrossTwoDown) {
	constexpr uint32_t side = 2;
	std::array<std::vector<uint8_t>, g_planetReliefFaces> faces;
	for (uint8_t face = 0; face < g_planetReliefFaces; ++face) faces[face].assign(size_t{side} * side * 4, face);
	const auto atlas = assemblePlanetReliefAtlas(faces, side);
	ASSERT_EQ(atlas.size(), size_t{3} * side * 2 * side * 4);
	const auto at = [&](const size_t iX, const size_t iY) -> uint8_t { return atlas[(iY * 3 * side + iX) * 4]; };
	EXPECT_EQ(at(0, 0), 0);
	EXPECT_EQ(at(3, 1), 1);
	EXPECT_EQ(at(5, 0), 2);
	EXPECT_EQ(at(0, 2), 3);
	EXPECT_EQ(at(2, 3), 4);
	EXPECT_EQ(at(5, 3), 5);
}

TEST(PlanetRelief, DistanceStartsWhereChunksOutgrowTheTexels) {
	auto settings = smoothSettings();
	settings.lodFactor = 2.f;
	EXPECT_FLOAT_EQ(getPlanetReliefDistance(settings, 0), 0.f);
	// Texel 2 R / side = 15.625 m; the deepest cell R pi / 2 / 64 / 8 = 3.07 m is finer.
	EXPECT_NEAR(getPlanetReliefDistance(settings, 128), 2.f * 8.f * 15.625f, 1e-3f);
	settings.maxLevel = 1;
	EXPECT_FLOAT_EQ(getPlanetReliefDistance(settings, 128), 0.f);
}
