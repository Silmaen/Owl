/**
 * @file PlanetSeaPatch_test.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <renderer/PlanetTerrain.h>
#include <renderer/Renderer.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

using namespace owl;
using namespace owl::renderer;

namespace {

// A planet under 20 m of sea everywhere.
auto seaSettings() -> PlanetSettings {
	PlanetSettings settings;
	settings.radius = 1000.0;
	settings.heightScale = 100.f;
	settings.seaLevel = 0.5f;
	settings.detailAmplitude = 0.f;
	settings.maxLevel = 4;
	settings.chunkResolution = 4;
	settings.ocean = true;
	settings.seabed = true;
	return settings;
}

auto seaHeights() -> PlanetHeightMap { return {.size = {4, 4}, .values = std::vector<float>(16, 0.3f), .packed = {}}; }

auto seaSurface(const PlanetSettings& iSettings) -> PlanetSurface { return {iSettings, seaHeights(), 1}; }

// The axes of a face of the planet cube: across, along, outward.
auto faceAxes(const uint8_t iFace) -> std::array<math::vec3, 3> {
	const auto toFloat = [](const math::vec3d& iVector) -> math::vec3 {
		return {static_cast<float>(iVector.x()), static_cast<float>(iVector.y()), static_cast<float>(iVector.z())};
	};
	const auto out = cubeToSphere(iFace, 0.0, 0.0);
	const auto axis = [&](const double iU, const double iV) -> math::vec3 {
		const auto edge = cubeToSphere(iFace, iU, iV);
		return toFloat((edge - out * (edge * out)).normalized());
	};
	return {axis(1.0, 0.0), axis(0.0, 1.0), toFloat(out)};
}

// What `evaluateInstanceVertex` of planet_effects.slangh computes, in single precision: the position and the normal.
auto placeVertex(const math::vec4& iSquare, const math::vec3& iGrid) -> std::pair<math::vec3, math::vec3> {
	const auto code = static_cast<uint32_t>(std::lround(iSquare.w()));
	const auto [right, up, out] = faceAxes(static_cast<uint8_t>(code % g_planetFaces));
	const float cx = iSquare.x();
	const float cy = iSquare.y();
	const float dx = iGrid.x() * iSquare.z();
	const float dy = iGrid.y() * iSquare.z();
	const float ax = cx + dx;
	const float ay = cy + dy;
	const float gx = dx * (2.f * cx + dx);
	const float gy = dy * (2.f * cy + dy);
	const float crx = std::sqrt(0.5f - cy * cy / 6.f);
	const float cry = std::sqrt(0.5f - cx * cx / 6.f);
	const float arx = std::sqrt(0.5f - ay * ay / 6.f);
	const float ary = std::sqrt(0.5f - ax * ax / 6.f);
	const float co = std::sqrt(1.f - 0.5f * (cx * cx + cy * cy) + cx * cx * cy * cy / 3.f);
	const float ao = std::sqrt(1.f - 0.5f * (ax * ax + ay * ay) + ax * ax * ay * ay / 3.f);
	const float across = dx * arx - cx * (gy / (6.f * (crx + arx)));
	const float along = dy * ary - cy * (gx / (6.f * (cry + ary)));
	const float outward = ((gx * ay * ay + cx * cx * gy) / 3.f - 0.5f * (gx + gy)) / (co + ao);
	const math::vec3 position = right * across + up * along + out * outward;
	return {position, right * (cx * crx) + up * (cy * cry) + out * co + position};
}

}// namespace

TEST(PlanetSeaPatch, TheOpenDepthCoversTheColourTheFoamAndTheBend) {
	auto settings = seaSettings();
	settings.liquids = {PlanetLiquid{}};
	settings.liquids.front().depth = 12.f;
	settings.foamDepth = 30.f;
	EXPECT_FLOAT_EQ(getPlanetOpenSeaDepth(settings), 12.f);
	settings.waves = true;
	EXPECT_FLOAT_EQ(getPlanetOpenSeaDepth(settings), 30.f);
	settings.waves = false;
	settings.liquids.front().depth = 1.f;
	EXPECT_FLOAT_EQ(getPlanetOpenSeaDepth(settings), 4.f);
}

TEST(PlanetSeaPatch, OnlyAChunkTheSeaOfASphereCoversWholeIsOpen) {
	const PlanetChunkKey key{.face = 2, .level = 1, .x = 0, .y = 0};
	auto settings = seaSettings();
	EXPECT_NEAR(buildPlanetChunk(seaSurface(settings), key).openSeaDepth, 20.f, 1e-2f);
	// Land over a corner of the face: the chunk there has a shore, the opposite one stays open.
	auto shore = settings;
	shore.landforms.push_back(
			{.kind = PlanetLandformKind::Cap, .axis = {-1.f, 1.f, 1.f}, .angle = 20.f, .width = 10.f, .height = 1.f});
	const auto land = seaSurface(shore);
	size_t open = 0;
	for (uint32_t child = 0; child < 4; ++child) {
		const auto chunk = buildPlanetChunk(land, {.face = 2, .level = 1, .x = child & 1u, .y = child >> 1u});
		open += chunk.openSeaDepth > 0.f ? 1u : 0u;
	}
	EXPECT_GT(open, 0u);
	EXPECT_LT(open, 4u);
	// The sea of a free shape is no sphere.
	auto ellipsoid = settings;
	ellipsoid.shape.kind = PlanetShapeKind::Ellipsoid;
	EXPECT_LT(buildPlanetChunk(seaSurface(ellipsoid), key).openSeaDepth, 0.f);
	settings.seabed = false;
	EXPECT_LT(buildPlanetChunk(seaSurface(settings), key).openSeaDepth, 0.f);
}

TEST(PlanetSeaPatch, TheGridLandsOnTheVerticesOfTheChunkMesh) {
	auto settings = seaSettings();
	settings.radius = 6.4e6;
	const auto surface = seaSurface(settings);
	std::vector<uint32_t> indices;
	const auto grid = buildPlanetSeaPatch(settings.chunkResolution, indices);
	for (uint8_t face = 0; face < g_planetFaces; ++face) {
		for (const auto& [level, x, y]:
			 {std::array{0u, 0u, 0u}, std::array{2u, 3u, 0u}, std::array{14u, 9000u, 12345u}}) {
			const PlanetChunkKey key{.face = face, .level = static_cast<uint8_t>(level), .x = x, .y = y};
			const auto chunk = buildPlanetChunk(surface, key);
			const auto square = getPlanetSeaPatch(key, 3);
			EXPECT_EQ(static_cast<uint32_t>(square.w()) / g_planetFaces, 3u);
			ASSERT_EQ(chunk.liquidIndices.size(), indices.size());
			const double tolerance = 2e-6 * getChunkSize(key, settings.radius);
			for (size_t index = 0; index < indices.size(); ++index) {
				const auto& expected = chunk.liquidVertices[chunk.liquidIndices[index]];
				const auto [position, normal] = placeVertex(square, grid[indices[index]].position);
				const float away = (position * 6.4e6f - expected.position).norm();
				ASSERT_LT(static_cast<double>(away), tolerance) << "face " << int{face} << " level " << level;
				ASSERT_LT((normal - expected.normal).norm(), 2e-6f);
			}
		}
	}
}

TEST(PlanetSeaPatch, TheDrawListCarriesTheDepthOfItsOpenSea) {
	Renderer renderer{gpu::RenderAPI::Type::Null};
	PlanetTerrain terrain;
	terrain.setSurface(mkShared<const PlanetSurface>(seaSettings(), seaHeights(), 1));
	for (int frame = 0; frame < 20; ++frame) terrain.update(renderer, {0.0, 1100.0, 0.0}, false, nullptr);
	ASSERT_FALSE(terrain.getDrawList().empty());
	EXPECT_TRUE(std::ranges::all_of(terrain.getDrawList(), [](const PlanetTerrain::DrawChunk& iChunk) -> bool {
		return std::abs(iChunk.openSeaDepth - 20.f) < 1e-2f;
	}));
	// Nothing runs the terrain shader here.
	EXPECT_EQ(terrain.getSeaPatch(), nullptr);
}
