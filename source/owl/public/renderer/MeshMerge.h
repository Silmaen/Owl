/**
 * @file MeshMerge.h
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "math/matrices.h"
#include "math/vectors.h"
#include "renderer/MeshCache.h"

#include <cstdint>
#include <span>
#include <vector>

namespace owl::renderer {

/**
 * @brief
 *  One piece of a merge: a range of triangles of a mesh, placed in the frame of the merge.
 */
struct MeshMergePiece {
	/// The mesh the triangles are read from.
	const MeshGeometry* geometry = nullptr;
	/// First index of the range in `geometry->indices`.
	uint32_t firstIndex = 0;
	/// Number of indices of the range.
	uint32_t indexCount = 0;
	/// Transform from the frame of the mesh to the frame of the merge.
	math::mat4 transform = math::identity<float, 4>();
	/// Entity id each vertex of the piece carries for picking (`packVertexEntityId`).
	int32_t entityId = -1;
	/// Batch (one material and tint) the piece is drawn with.
	uint32_t batch = 0;
};

/**
 * @brief
 *  The meshes of a merge: one geometry holding every batch, one after the other.
 */
struct MergedMesh {
	/// Vertices and indices of the batches in order; the bounds hold every piece.
	MeshGeometry geometry;
	/// Number of indices of each batch (`MeshResource::setGeometry` submesh counts).
	std::vector<uint32_t> batchIndexCounts;
};

/**
 * @brief
 *  Merge pieces of meshes into one geometry per batch: positions and normals placed by each transform (a mirroring
 *  one taking the corners the other way round), the uv sub-rect of each vertex baked into its uv, and the entity id of
 *  its piece packed into its tile rect.
 * @param[in] iPieces The pieces; a piece without geometry or out of its range is skipped.
 * @param[in] iBatchCount The number of batches.
 * @return The merged geometry; a batch without pieces has no index.
 */
OWL_API auto mergeMeshes(std::span<const MeshMergePiece> iPieces, uint32_t iBatchCount) -> MergedMesh;

/**
 * @brief
 *  The tile rect a merged vertex carries in place of its uv sub-rect: its entity id, as two exact 16-bit halves.
 * @param[in] iEntityId The entity id.
 * @return The tile rect (low half, high half, 0, 0).
 */
[[nodiscard]] OWL_API auto packVertexEntityId(int32_t iEntityId) -> math::vec4;

/**
 * @brief
 *  The entity id of a merged vertex, as the `mesh3d` shader reads it from the tile rect.
 * @param[in] iTileRect The tile rect of the vertex.
 * @return The entity id.
 */
[[nodiscard]] OWL_API auto unpackVertexEntityId(const math::vec4& iTileRect) -> int32_t;

}// namespace owl::renderer
