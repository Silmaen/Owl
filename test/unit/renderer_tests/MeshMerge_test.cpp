/**
 * @file MeshMerge_test.cpp
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <math/linAlgebra.h>
#include <math/matrixCreation.h>
#include <renderer/MeshMerge.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

using namespace owl;
using namespace owl::renderer;

namespace {

// One triangle in the XY plane facing +Z, its uvs in a sub-rect.
auto triangle() -> MeshGeometry {
	MeshGeometry geometry;
	for (const auto& position: {math::vec3{0.f, 0.f, 0.f}, math::vec3{1.f, 0.f, 0.f}, math::vec3{0.f, 1.f, 0.f}}) {
		Mesh3DVertex vertex;
		vertex.position = position;
		vertex.normal = {0.f, 0.f, 1.f};
		vertex.uv = {position.x(), position.y()};
		vertex.textureIndex = 1;
		vertex.tileRect = {0.5f, 0.f, 0.5f, 0.5f};
		geometry.vertices.push_back(vertex);
	}
	geometry.indices = {0, 1, 2};
	return geometry;
}

}// namespace

TEST(MeshMerge, PlacesEachPieceInItsBatch) {
	const auto source = triangle();
	auto moved = math::identity<float, 4>();
	moved(0, 3) = 10.f;
	const std::array pieces{
			MeshMergePiece{.geometry = &source, .indexCount = 3, .entityId = 7, .batch = 1},
			MeshMergePiece{.geometry = &source, .indexCount = 3, .transform = moved, .entityId = 8, .batch = 0},
			MeshMergePiece{.geometry = &source, .indexCount = 3, .entityId = 9, .batch = 1}};
	const auto merged = mergeMeshes(pieces, 2);
	ASSERT_EQ(merged.batchIndexCounts, (std::vector<uint32_t>{3, 6}));
	ASSERT_EQ(merged.geometry.vertices.size(), 9u);
	ASSERT_EQ(merged.geometry.indices.size(), 9u);
	// Batch 0 first (the moved piece), then the two pieces of batch 1.
	EXPECT_FLOAT_EQ(merged.geometry.vertices[0].position.x(), 10.f);
	EXPECT_EQ(unpackVertexEntityId(merged.geometry.vertices[0].tileRect), 8);
	EXPECT_EQ(unpackVertexEntityId(merged.geometry.vertices[3].tileRect), 7);
	EXPECT_EQ(unpackVertexEntityId(merged.geometry.vertices[8].tileRect), 9);
	EXPECT_EQ(merged.geometry.indices[3], 3u);
	EXPECT_EQ(merged.geometry.indices[8], 8u);
	EXPECT_FLOAT_EQ(merged.geometry.boundsMin.x(), 0.f);
	EXPECT_FLOAT_EQ(merged.geometry.boundsMax.x(), 11.f);
	// The uv sub-rect is baked into the uv, the texture slot kept.
	EXPECT_FLOAT_EQ(merged.geometry.vertices[1].uv.x(), 1.f);
	EXPECT_FLOAT_EQ(merged.geometry.vertices[1].uv.y(), 0.f);
	EXPECT_EQ(merged.geometry.vertices[1].textureIndex, 1u);
}

TEST(MeshMerge, TurnsNormalsAndKeepsTheWindingOfAMirror) {
	const auto source = triangle();
	const auto turned = math::rotate(math::identity<float, 4>(), 1.5707964f, math::vec3{0.f, 1.f, 0.f});
	auto mirror = math::identity<float, 4>();
	mirror(0, 0) = -1.f;
	const std::array pieces{MeshMergePiece{.geometry = &source, .indexCount = 3, .transform = turned},
							MeshMergePiece{.geometry = &source, .indexCount = 3, .transform = mirror, .batch = 1}};
	const auto merged = mergeMeshes(pieces, 2);
	ASSERT_EQ(merged.geometry.vertices.size(), 6u);
	EXPECT_NEAR(std::abs(merged.geometry.vertices[0].normal.x()), 1.f, 1e-5f);
	EXPECT_NEAR(merged.geometry.vertices[0].normal.z(), 0.f, 1e-5f);
	// Mirrored: the corners are taken the other way round, so the face still faces its normal.
	const auto& v = merged.geometry.vertices;
	const auto& i = merged.geometry.indices;
	const math::vec3 face = (v[i[4]].position - v[i[3]].position) ^ (v[i[5]].position - v[i[3]].position);
	EXPECT_GT(face * v[i[3]].normal, 0.f);
}

TEST(MeshMerge, SkipsAPieceOutOfItsMesh) {
	const auto source = triangle();
	const std::array pieces{MeshMergePiece{.geometry = &source, .firstIndex = 3, .indexCount = 3},
							MeshMergePiece{.geometry = nullptr, .indexCount = 3},
							MeshMergePiece{.geometry = &source, .indexCount = 3, .batch = 4}};
	const auto merged = mergeMeshes(pieces, 1);
	EXPECT_TRUE(merged.geometry.isEmpty());
	EXPECT_EQ(merged.batchIndexCounts, (std::vector<uint32_t>{0}));
}

TEST(MeshMerge, VerticesCarryTheIndexOfTheirPart) {
	const auto source = triangle();
	const std::array pieces{MeshMergePiece{.geometry = &source, .indexCount = 3, .entityId = 70000, .part = 499}};
	const auto merged = mergeMeshes(pieces, 1);
	ASSERT_EQ(merged.geometry.vertices.size(), 3u);
	EXPECT_FLOAT_EQ(merged.geometry.vertices[2].tileRect.z(), 499.f);
	EXPECT_EQ(unpackVertexEntityId(merged.geometry.vertices[2].tileRect), 70000);
}

TEST(MeshMerge, PacksTheLookOfAPartOnTenBitsEach) {
	EXPECT_EQ(packPartLook({0.f, 0.f, 0.f}), 0u);
	EXPECT_EQ(packPartLook({1.f, 0.f, 0.f}), 1023u);
	EXPECT_EQ(packPartLook({0.f, 1.f, 0.f}), 1023u << 10U);
	EXPECT_EQ(packPartLook({-1.f, 0.f, 2.f}), 1023u << 20U);
}

TEST(MeshMerge, TheMatrixOfABendTurnsThenMoves) {
	// A quarter turn about Z, then two up.
	const float half = std::sqrt(0.5f);
	const auto matrix = toMatrix({.rotation = {0.f, 0.f, half, half}, .offset = {0.f, 2.f, 0.f, 0.f}});
	const auto moved = matrix * math::vec4{1.f, 0.f, 0.f, 1.f};
	EXPECT_NEAR(moved.x(), 0.f, 1e-6f);
	EXPECT_NEAR(moved.y(), 3.f, 1e-6f);
	EXPECT_NEAR(moved.w(), 1.f, 1e-6f);
}

TEST(MeshMerge, PacksEveryEntityIdExactly) {
	for (const int32_t id: {-1, 0, 1, 65535, 65536, 0x7FFFFFFF, std::numeric_limits<int32_t>::min(), 0x12345678})
		EXPECT_EQ(unpackVertexEntityId(packVertexEntityId(id)), id);
}
