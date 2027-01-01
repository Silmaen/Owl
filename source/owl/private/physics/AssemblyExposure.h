/**
 * @file AssemblyExposure.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "core/UUID.h"
#include "math/Transform.h"
#include "math/matrices.h"
#include "math/vectors.h"
#include "scene/SceneBody.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <entt/entt.hpp>
#include <filesystem>
#include <span>
#include <unordered_map>
#include <vector>

namespace owl::core::task {
class Scheduler;
}// namespace owl::core::task

namespace owl::renderer {
class MeshResource;
}// namespace owl::renderer

namespace owl::scene {
class Scene;
}// namespace owl::scene

namespace owl::physics {

/**
 * @brief
 *  What one part of an assembly shows along a direction.
 */
struct PartArea {
	/// Area reached by the flow or the light, in square metres: what no other part hides.
	double area = 0.0;
	/// Area of the whole outline of the part, hidden or not, in square metres.
	double silhouette = 0.0;
};

/**
 * @brief
 *  A triangle of the exposure raster.
 */
struct ExposureTriangle {
	/// Indices of its vertices.
	std::array<uint32_t, 3> vertices{0, 0, 0};
	/// Index of the part it belongs to.
	uint32_t part = 0;
};

/**
 * @brief
 *  Orthographic raster of an assembly with the index of the part seen at each pixel: the areas are pixel counts.
 *
 * The pixels are fitted to the bounds of the projection, so a part is measured to about one 128th of the assembly. The
 * result is a sum of whole numbers, the same with and without workers.
 */
class OWL_API ExposureRaster final {
public:
	/// Width and height of the raster, in pixels.
	static constexpr uint32_t resolution = 128;
	/// Number of triangles above which the raster runs on the workers.
	static constexpr size_t workerTriangles = 20000;

	/**
	 * @brief
	 *  Measure the parts along a direction.
	 * @param[in] iVertices The vertices.
	 * @param[in] iTriangles The triangles, those of a part together, in the order of the parts.
	 * @param[in] iPartCount Number of parts.
	 * @param[in] iDirection The way the flow or the light goes, a unit vector.
	 * @param[in,out] ioScheduler Workers for a large assembly; may be null.
	 * @param[out] oAreas One entry per part.
	 */
	void measure(std::span<const math::vec3f> iVertices, std::span<const ExposureTriangle> iTriangles,
				 size_t iPartCount, const math::vec3d& iDirection, core::task::Scheduler* ioScheduler,
				 std::vector<PartArea>& oAreas);

private:
	/// A triangle that covers at least one pixel centre, ready to draw.
	struct Record {
		/// Vertices in pixels and depth, ordered so that the area is positive.
		std::array<math::vec3d, 3> corners;
		/// Doubled area of the triangle in pixels, positive.
		double area = 0.0;
		/// Index of the part it belongs to.
		uint32_t part = 0;
		/// First row of the raster it covers.
		int32_t row0 = 0;
		/// Last row of the raster it covers.
		int32_t row1 = 0;
		/// First column of the raster it covers.
		int32_t column0 = 0;
		/// Last column of the raster it covers.
		int32_t column1 = 0;
	};

	/// Rows drawn together by a worker.
	static constexpr uint32_t bandRows = 16;
	/// Number of such bands.
	static constexpr size_t bandCount = resolution / bandRows;

	/// Triangles that follow each other, prepared together by a worker.
	struct Chunk {
		/// The triangles that cover at least one pixel centre, in their order.
		std::vector<Record> records;
		/// Indices into `records` of those of each band, in increasing order.
		std::array<std::vector<uint32_t>, bandCount> bands;
	};

	/**
	 * @brief
	 *  Build the records of a chunk of the triangles and list them by band.
	 * @param[in] iTriangles The triangles of the chunk, in their order.
	 * @param[out] oChunk The chunk.
	 */
	void prepare(std::span<const ExposureTriangle> iTriangles, Chunk& oChunk) const;

	/**
	 * @brief
	 *  Draw the records of one band and count its pixels.
	 * @param[in] iBand Index of the band.
	 * @param[in] iPartCount Number of parts.
	 */
	void drawBand(size_t iBand, size_t iPartCount);

	/// Vertices in pixels, with their depth along the direction.
	std::vector<math::vec3d> m_projected;
	/// The chunks of the triangles, in their order.
	std::vector<Chunk> m_chunks;
	/// Depth of the nearest part at each pixel.
	std::vector<double> m_depth;
	/// Nearest part at each pixel.
	std::vector<uint32_t> m_owner;
	/// Last part drawn at each pixel, to count an outline once.
	std::vector<uint32_t> m_stamp;
	/// Pixels seen and covered, by band then part.
	std::vector<std::array<uint32_t, 2>> m_counts;
};

/**
 * @brief
 *  The shape of an assembly in the frame of its root, and the areas its parts show along the last directions asked.
 *
 * A part has the shape of the mesh of its `MeshRenderer`, else of its collider. The directions are rounded to a fixed
 * grid (2.5 degrees at most), so that the areas depend on the state alone, never on the directions asked before.
 */
class OWL_API AssemblyExposure final {
public:
	/**
	 * @brief
	 *  Follow the assembly: the shape is built again when a part, its place, its collider or its mesh changed.
	 * @param[in] iScene The scene.
	 * @param[in] iRoot The root.
	 * @param[in] iParts The parts merged into the root, in a stable order.
	 */
	void update(const scene::Scene& iScene, entt::entity iRoot, std::span<const entt::entity> iParts);

	/**
	 * @brief
	 *  What each part shows along a direction.
	 * @param[in] iDirection The way the flow or the light goes, in the frame of the root (any length but zero).
	 * @param[in,out] ioRaster The raster, shared by the assemblies.
	 * @param[in,out] ioScheduler Workers for a large assembly; may be null.
	 * @return The root first, then the parts in the order given to `update`.
	 */
	[[nodiscard]] auto getAreas(const math::vec3d& iDirection, ExposureRaster& ioRaster,
								core::task::Scheduler* ioScheduler) -> std::span<const PartArea>;

	/**
	 * @brief
	 *  Matrices from each part to the unscaled frame of the root.
	 * @return The root first, then the parts in the order given to `update`.
	 */
	[[nodiscard]] auto getPlaces() const -> std::span<const math::mat4> { return m_places; }

	/**
	 * @brief
	 *  Number of rasters drawn.
	 * @return The count.
	 */
	[[nodiscard]] auto getRasterCount() const -> uint64_t { return m_rasters; }

private:
	/// An entity between the root and a part, parents first.
	struct Node {
		entt::entity entity{entt::null};
		size_t parent = 0;
		core::UUID parentId{0};
		math::Transform local;
	};
	/// What gives a part its shape.
	struct Source {
		entt::entity entity{entt::null};
		size_t node = 0;
		scene::SceneBody::Shape shape = scene::SceneBody::Shape::Box;
		scene::SceneBody::Dimension dimension = scene::SceneBody::Dimension::Space;
		math::vec3f size{0.f, 0.f, 0.f};
		std::filesystem::path meshPath;
		shared<renderer::MeshResource> mesh;
		const void* vertices = nullptr;
		size_t vertexCount = 0;
		size_t indexCount = 0;
	};
	/// The areas along one direction of the grid.
	struct View {
		std::array<int32_t, 3> direction{0, 0, 0};
		uint64_t lastUse = 0;
		std::vector<PartArea> areas;
	};

	[[nodiscard]] auto isCurrent(const scene::Scene& iScene, entt::entity iRoot,
								 std::span<const entt::entity> iParts) const -> bool;
	void rebuild(const scene::Scene& iScene, entt::entity iRoot, std::span<const entt::entity> iParts);
	auto addNode(const scene::Scene& iScene, entt::entity iEntity) -> size_t;
	void addSource(const scene::Scene& iScene, entt::entity iEntity);
	void appendShape(const Source& iSource, uint32_t iPart);

	std::vector<Node> m_nodes;
	std::vector<Source> m_sources;
	/// Index of the node of an entity, for the look-ups of a rebuild.
	std::unordered_map<entt::entity, size_t> m_nodeOf;
	math::vec3f m_rootScale{1.f, 1.f, 1.f};
	std::vector<math::mat4> m_places;
	std::vector<math::vec3f> m_vertices;
	std::vector<ExposureTriangle> m_triangles;
	std::array<View, 4> m_views;
	uint64_t m_uses = 0;
	uint64_t m_rasters = 0;
};

}// namespace owl::physics
