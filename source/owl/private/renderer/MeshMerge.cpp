/**
 * @file MeshMerge.cpp
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "renderer/MeshMerge.h"

#include "math/matrixCreation.h"
#include "math/quaternion.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <unordered_map>

namespace owl::renderer {

namespace {
// Cofactor of the upper 3x3 of a transform (its inverse transpose times its determinant): it carries the normals.
auto cofactorOf(const math::mat4& iM) -> std::array<math::vec3, 3> {
	std::array<math::vec3, 3> rows{};
	for (size_t row = 0; row < 3; ++row) {
		for (size_t col = 0; col < 3; ++col) {
			const size_t r0 = (row + 1) % 3;
			const size_t r1 = (row + 2) % 3;
			const size_t c0 = (col + 1) % 3;
			const size_t c1 = (col + 2) % 3;
			rows[row][col] = iM(r0, c0) * iM(r1, c1) - iM(r0, c1) * iM(r1, c0);
		}
	}
	return rows;
}

auto determinantOf(const math::mat4& iM) -> float {
	return iM(0, 0) * (iM(1, 1) * iM(2, 2) - iM(1, 2) * iM(2, 1)) -
		   iM(0, 1) * (iM(1, 0) * iM(2, 2) - iM(1, 2) * iM(2, 0)) +
		   iM(0, 2) * (iM(1, 0) * iM(2, 1) - iM(1, 1) * iM(2, 0));
}

// Appends the triangles of one piece to a batch.
void appendPiece(const MeshMergePiece& iPiece, MeshGeometry& ioBatch) {
	const auto& source = *iPiece.geometry;
	const auto& m = iPiece.transform;
	const auto cofactor = cofactorOf(m);
	const bool mirrored = determinantOf(m) < 0.f;
	math::vec4 ids = packVertexEntityId(iPiece.entityId);
	ids.z() = static_cast<float>(iPiece.part);
	std::unordered_map<uint32_t, uint32_t> remap;
	const uint32_t end = iPiece.firstIndex + iPiece.indexCount;
	for (uint32_t corner = iPiece.firstIndex; corner + 2 < end; corner += 3) {
		for (uint32_t k = 0; k < 3; ++k) {
			const uint32_t index = source.indices[corner + (mirrored ? 2 - k : k)];
			const auto [it, fresh] = remap.try_emplace(index, static_cast<uint32_t>(ioBatch.vertices.size()));
			if (fresh) {
				auto vertex = source.vertices[index];
				const math::vec4 placed =
						m * math::vec4{vertex.position.x(), vertex.position.y(), vertex.position.z(), 1.f};
				vertex.position = {placed.x(), placed.y(), placed.z()};
				const math::vec3 normal{cofactor[0] * vertex.normal, cofactor[1] * vertex.normal,
										cofactor[2] * vertex.normal};
				// The cofactor carries the sign of the determinant: a mirror turns it back.
				const float sign = mirrored ? -1.f : 1.f;
				vertex.normal = normal.normSq() > 1e-20f ? normal.normalized() * sign : vertex.normal;
				vertex.uv = math::vec2{vertex.tileRect.x(), vertex.tileRect.y()} +
							math::vec2{vertex.uv.x() * vertex.tileRect.z(), vertex.uv.y() * vertex.tileRect.w()};
				vertex.tileRect = ids;
				ioBatch.vertices.push_back(vertex);
			}
			ioBatch.indices.push_back(it->second);
		}
	}
}
}// namespace

auto mergeMeshes(const std::span<const MeshMergePiece> iPieces, const uint32_t iBatchCount) -> MergedMesh {
	std::vector<MeshGeometry> batches(iBatchCount);
	for (const auto& piece: iPieces) {
		if (piece.geometry == nullptr || piece.batch >= iBatchCount ||
			static_cast<size_t>(piece.firstIndex) + piece.indexCount > piece.geometry->indices.size())
			continue;
		appendPiece(piece, batches[piece.batch]);
	}
	MergedMesh merged;
	constexpr float big = std::numeric_limits<float>::max();
	merged.geometry.boundsMin = math::vec3{big, big, big};
	merged.geometry.boundsMax = math::vec3{-big, -big, -big};
	merged.batchIndexCounts.reserve(iBatchCount);
	for (auto& batch: batches) {
		const auto base = static_cast<uint32_t>(merged.geometry.vertices.size());
		for (const auto& vertex: batch.vertices) {
			for (size_t axis = 0; axis < 3; ++axis) {
				merged.geometry.boundsMin[axis] = std::min(merged.geometry.boundsMin[axis], vertex.position[axis]);
				merged.geometry.boundsMax[axis] = std::max(merged.geometry.boundsMax[axis], vertex.position[axis]);
			}
		}
		merged.geometry.vertices.insert(merged.geometry.vertices.end(), batch.vertices.begin(), batch.vertices.end());
		for (const auto index: batch.indices) merged.geometry.indices.push_back(base + index);
		merged.batchIndexCounts.push_back(static_cast<uint32_t>(batch.indices.size()));
	}
	if (merged.geometry.vertices.empty()) {
		merged.geometry.boundsMin = math::vec3{0.f, 0.f, 0.f};
		merged.geometry.boundsMax = math::vec3{0.f, 0.f, 0.f};
	}
	return merged;
}

auto toMatrix(const PartBend& iBend) -> math::mat4 {
	const math::quat rotation{iBend.rotation.w(), iBend.rotation.x(), iBend.rotation.y(), iBend.rotation.z()};
	math::mat4 matrix = math::identity<float, 4>();
	for (size_t column = 0; column < 3; ++column) {
		math::vec3 axis{0.f, 0.f, 0.f};
		axis[column] = 1.f;
		const math::vec3 turned = math::rotate(rotation, axis);
		for (size_t row = 0; row < 3; ++row) matrix(row, column) = turned[row];
		matrix(column, 3) = iBend.offset[column];
	}
	return matrix;
}

auto packVertexEntityId(const int32_t iEntityId) -> math::vec4 {
	const auto bits = std::bit_cast<uint32_t>(iEntityId);
	return {static_cast<float>(bits & 0xFFFFU), static_cast<float>(bits >> 16U), 0.f, 0.f};
}

auto unpackVertexEntityId(const math::vec4& iTileRect) -> int32_t {
	const auto low = static_cast<uint32_t>(iTileRect.x());
	const auto high = static_cast<uint32_t>(iTileRect.y());
	return std::bit_cast<int32_t>(low | (high << 16U));
}

auto packPartLook(const math::vec3& iLook) -> uint32_t {
	constexpr float levels = 1023.f;
	const auto level = [&iLook](const size_t iAxis) -> uint32_t {
		return static_cast<uint32_t>(std::lround(std::clamp(iLook[iAxis], 0.f, 1.f) * levels));
	};
	return level(0) | (level(1) << 10U) | (level(2) << 20U);
}

}// namespace owl::renderer
