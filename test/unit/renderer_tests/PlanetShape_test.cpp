/**
 * @file PlanetShape_test.cpp
 * @author Silmaen
 * @date 22/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <renderer/PlanetShape.h>
#include <renderer/PlanetTerrain.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

using namespace owl;
using namespace owl::renderer;

namespace {

// A planet without relief: the ground is the base shape.
auto flatSettings() -> PlanetSettings {
	PlanetSettings settings;
	settings.radius = 500.0;
	settings.heightScale = 0.f;
	settings.detailAmplitude = 0.f;
	settings.seaLevel = 0.f;
	return settings;
}

auto peanut() -> PlanetShape {
	PlanetShape shape;
	shape.kind = PlanetShapeKind::Spheres;
	shape.spheres = {PlanetShapeSphere{.centre = {-0.4f, 0.f, 0.f}, .radius = 0.5f},
					 PlanetShapeSphere{.centre = {0.5f, 0.f, 0.f}, .radius = 0.4f}};
	shape.smoothness = 0.2f;
	return shape;
}

// A closed box of the half sizes, twelve triangles facing out.
void makeBox(const math::vec3& iHalf, std::vector<math::vec3>& oPositions, std::vector<uint32_t>& oIndices) {
	oPositions.clear();
	for (uint32_t corner = 0; corner < 8; ++corner)
		oPositions.emplace_back((corner & 1u) != 0 ? iHalf.x() : -iHalf.x(),
								(corner & 2u) != 0 ? iHalf.y() : -iHalf.y(),
								(corner & 4u) != 0 ? iHalf.z() : -iHalf.z());
	oIndices = {0, 2, 1, 1, 2, 3, 4, 5, 6, 5, 7, 6, 0, 1, 4, 1, 5, 4,
				2, 6, 3, 3, 6, 7, 0, 4, 2, 2, 4, 6, 1, 3, 5, 3, 7, 5};
}

}// namespace

TEST(PlanetShape, TheDefaultShapeIsTheSphereOfTheRadius) {
	const PlanetShape shape;
	EXPECT_TRUE(shape.isSphere());
	EXPECT_FLOAT_EQ(shape.getMaxExtent(), 1.f);
	const PlanetSurface surface{flatSettings(), {}, 1};
	const math::vec3d direction = math::vec3d{0.3, -0.5, 0.8}.normalized();
	EXPECT_DOUBLE_EQ(surface.getBaseRadius(direction), 500.0);
	EXPECT_DOUBLE_EQ(surface.getMinSurfaceRadius(), 500.0);
	EXPECT_DOUBLE_EQ(surface.getMaxSurfaceRadius(), 500.0);
}

TEST(PlanetShape, AnEllipsoidFollowsItsAxes) {
	auto settings = flatSettings();
	settings.shape.kind = PlanetShapeKind::Ellipsoid;
	settings.shape.axes = {1.f, 0.5f, 0.75f};
	const PlanetSurface surface{settings, {}, 1};
	EXPECT_NEAR(surface.getBaseRadius({1.0, 0.0, 0.0}), 500.0, 1e-6);
	EXPECT_NEAR(surface.getBaseRadius({0.0, -1.0, 0.0}), 250.0, 1e-6);
	EXPECT_NEAR(surface.getBaseRadius({0.0, 0.0, 1.0}), 375.0, 1e-6);
	EXPECT_LE(surface.getMinSurfaceRadius(), 250.0);
	EXPECT_GE(surface.getMaxSurfaceRadius(), 500.0);
	EXPECT_NEAR(surface.getSurfaceRadius({0.0, 1.0, 0.0}), 250.0, 1e-6);
}

TEST(PlanetShape, TheSpheresAreCentredOnTheirMass) {
	const auto shape = peanut();
	const auto centre = getPlanetShapeCentre(shape);
	// The bigger sphere pulls the centre to its side.
	EXPECT_LT(centre.x(), 0.0);
	EXPECT_GT(centre.x(), -0.4);
	EXPECT_NEAR(centre.y(), 0.0, 1e-9);
	EXPECT_LT(getPlanetShapeDistance(shape, centre), 0.0);
	// Along X the surface is at the outer side of each sphere, seen from the centre of mass.
	EXPECT_NEAR(getPlanetShapeRadius(shape, centre, {1.0, 0.0, 0.0}), 0.9 - centre.x(), 1e-3);
	EXPECT_NEAR(getPlanetShapeRadius(shape, centre, {-1.0, 0.0, 0.0}), 0.9 + centre.x(), 1e-3);
	// The smooth joint fills the waist over the sharp union.
	PlanetShape sharp = shape;
	sharp.smoothness = 0.f;
	const math::vec3d waist{0.0, 1.0, 0.0};
	EXPECT_GT(getPlanetShapeRadius(shape, centre, waist), getPlanetShapeRadius(sharp, centre, waist));
}

TEST(PlanetShape, ASurfaceOfSpheresIsBoundAndMeshedOnItsShape) {
	auto settings = flatSettings();
	settings.shape = peanut();
	const PlanetSurface surface{settings, {}, 1};
	const double tip = surface.getBaseRadius({1.0, 0.0, 0.0});
	const double side = surface.getBaseRadius({0.0, 0.0, 1.0});
	EXPECT_GT(tip, side * 1.4);
	EXPECT_LE(surface.getMinSurfaceRadius(), side);
	EXPECT_GE(surface.getMaxSurfaceRadius(), tip);
	const auto mesh = buildPlanetChunk(surface, {.face = 0, .level = 2, .x = 1, .y = 2});
	const math::vec3d first = mesh.center + math::vec3d{static_cast<double>(mesh.vertices.front().position.x()),
														static_cast<double>(mesh.vertices.front().position.y()),
														static_cast<double>(mesh.vertices.front().position.z())};
	EXPECT_NEAR(first.norm(), surface.getBaseRadius(first.normalized()), 0.05);
	std::vector<PlanetChunkKey> leaves;
	selectPlanetChunks(surface, {tip + 20.0, 0.0, 0.0}, leaves);
	EXPECT_GT(leaves.size(), 6u);
}

TEST(PlanetShape, BumpsMoveTheBaseRadiusWithinTheirAmplitude) {
	auto settings = flatSettings();
	settings.shape.noiseAmplitude = 0.1f;
	settings.shape.noiseFrequency = 4.f;
	EXPECT_FALSE(settings.shape.isSphere());
	const PlanetSurface surface{settings, {}, 3};
	bool moved = false;
	for (double angle = 0.0; angle < 6.0; angle += 0.4) {
		const double radius = surface.getBaseRadius({std::cos(angle), 0.2, std::sin(angle)});
		EXPECT_GE(radius, 500.0 * 0.85);
		EXPECT_LE(radius, 500.0 * 1.15);
		moved = moved || std::abs(radius - 500.0) > 1.0;
	}
	EXPECT_TRUE(moved);
}

TEST(PlanetShape, TheShapeIsClamped) {
	PlanetShape shape = peanut();
	shape.axes = {4.f, -1.f, 0.5f};
	shape.spheres.resize(g_planetMaxShapeSpheres + 2);
	shape.spheres[0].radius = 9.f;
	shape.noiseAmplitude = 3.f;
	const auto clamped = shape.clamped();
	EXPECT_FLOAT_EQ(clamped.axes.x(), 1.f);
	EXPECT_FLOAT_EQ(clamped.axes.y(), 0.05f);
	EXPECT_EQ(clamped.spheres.size(), g_planetMaxShapeSpheres);
	EXPECT_FLOAT_EQ(clamped.spheres[0].radius, 1.f);
	EXPECT_FLOAT_EQ(clamped.noiseAmplitude, 0.5f);
}

TEST(PlanetShape, AMeshMapHoldsTheOuterSurfaceAroundTheCentreOfMass) {
	std::vector<math::vec3> positions;
	std::vector<uint32_t> indices;
	makeBox({2.f, 1.f, 1.f}, positions, indices);
	// The box away from the origin: the map is centred on its mass.
	for (auto& position: positions) position = position + math::vec3{5.f, 0.f, 0.f};
	const auto map = buildPlanetShapeMap(positions, indices, 16);
	ASSERT_EQ(map.resolution, 16u);
	ASSERT_EQ(map.radii.size(), size_t{6} * 16 * 16);
	// Normalised by the farthest grid direction: the ratios follow the box.
	const double alongX = map.sample({1.0, 0.0, 0.0});
	EXPECT_NEAR(map.sample({-1.0, 0.0, 0.0}), alongX, 1e-6);
	EXPECT_NEAR(map.sample({0.0, 1.0, 0.0}) * 2.0, alongX, 1e-4);
	EXPECT_NEAR(map.sample({0.0, 0.0, -1.0}) * 2.0, alongX, 1e-4);
	EXPECT_FLOAT_EQ(*std::ranges::max_element(map.radii), 1.f);
	EXPECT_TRUE(buildPlanetShapeMap(positions, {}, 16).radii.empty());

	auto settings = flatSettings();
	settings.shape.kind = PlanetShapeKind::Mesh;
	const PlanetSurface surface{settings, {}, 1, {}, map};
	EXPECT_NEAR(surface.getBaseRadius({-1.0, 0.0, 0.0}), 500.0 * alongX, 1e-6);
	EXPECT_EQ(surface.getShapeMap(), map);
}
