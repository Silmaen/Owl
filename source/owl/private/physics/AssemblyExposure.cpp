/**
 * @file AssemblyExposure.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "AssemblyExposure.h"

#include "app/EngineContext.h"
#include "core/task/Scheduler.h"
#include "debug/Profiler.h"
#include "math/elementaryFunctions.h"
#include "physics/VectorPrecision.h"
#include "renderer/MeshCache.h"
#include "scene/Entity.h"
#include "scene/RegistryAccess.h"
#include "scene/Scene.h"
#include "scene/component/Hierarchy.h"
#include "scene/component/MeshRenderer.h"
#include "scene/component/PhysicBody.h"
#include "scene/component/Transform.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <utility>

namespace owl::physics {

namespace {

// Triangles a worker prepares at once.
constexpr size_t g_ChunkTriangles = 8192;
constexpr uint32_t g_NoPart = std::numeric_limits<uint32_t>::max();
// Steps of the grid of directions along half a side of its cube: 2.5 degrees at most to the nearest one.
constexpr double g_DirectionSteps = 16.0;
// Smallest doubled area of a drawn triangle, and how far outside an edge a pixel still belongs to it, in pixels.
constexpr double g_MinArea = 1e-9;
constexpr double g_EdgeTolerance = 1e-7;
// Sides of the round shapes, and rings of half a sphere.
constexpr uint32_t g_Sides = 32;
constexpr uint32_t g_Rings = 8;

// Entry of a view that holds no direction: every direction of the grid has a coordinate at `g_DirectionSteps`.
constexpr std::array<int32_t, 3> g_NoDirection{0, 0, 0};

auto snapDirection(const math::vec3d& iDirection) -> std::array<int32_t, 3> {
	const double largest = std::max({std::abs(iDirection.x()), std::abs(iDirection.y()), std::abs(iDirection.z())});
	if (!(largest > 0.0))
		return {static_cast<int32_t>(g_DirectionSteps), 0, 0};
	const auto snap = [largest](const double iValue) -> int32_t {
		return static_cast<int32_t>(std::lround(iValue / largest * g_DirectionSteps));
	};
	return {snap(iDirection.x()), snap(iDirection.y()), snap(iDirection.z())};
}

auto place(const math::mat4& iMatrix, const math::vec3f& iPoint) -> math::vec3f {
	const math::vec4 placed = iMatrix * math::vec4{iPoint.x(), iPoint.y(), iPoint.z(), 1.f};
	return {placed.x(), placed.y(), placed.z()};
}

// Radius and height of the outline of a round shape turned about Y, from bottom to top.
auto roundProfile(const scene::SceneBody::Shape iShape, const math::vec3f& iSize) -> std::vector<math::vec2f> {
	const float radius = iSize.x() * 0.5f;
	const float half = iSize.y() * 0.5f;
	if (iShape == scene::SceneBody::Shape::Cylinder)
		return {{0.f, -half}, {radius, -half}, {radius, half}, {0.f, half}};
	const float straight = iShape == scene::SceneBody::Shape::Capsule ? std::max(half - radius, 0.f) : 0.f;
	std::vector<math::vec2f> profile;
	for (const float side: {-1.f, 1.f})
		for (uint32_t ring = 0; ring <= g_Rings; ++ring) {
			const uint32_t step = side < 0.f ? ring : g_Rings - ring;
			const float angle =
					static_cast<float>(step) / static_cast<float>(g_Rings) * std::numbers::pi_v<float> * 0.5f;
			profile.emplace_back(radius * math::sin(angle), side * (straight + radius * math::cos(angle)));
		}
	return profile;
}

// Corners of a unit box and its twelve triangles.
constexpr std::array<std::array<uint32_t, 3>, 12> g_BoxTriangles{{{0, 1, 3},
																  {0, 3, 2},
																  {4, 6, 7},
																  {4, 7, 5},
																  {0, 4, 5},
																  {0, 5, 1},
																  {2, 3, 7},
																  {2, 7, 6},
																  {0, 2, 6},
																  {0, 6, 4},
																  {1, 5, 7},
																  {1, 7, 3}}};

auto isRound(const scene::SceneBody::Shape iShape) -> bool {
	using enum scene::SceneBody::Shape;
	return iShape == Sphere || iShape == Capsule || iShape == Cylinder;
}

// Product of the local scales of an entity and its ancestors: exact from step to step, unlike a decomposed matrix.
auto worldScale(const scene::Scene& iScene, const entt::entity iEntity) -> math::vec3f {
	const auto& registry = scene::RegistryAccess::get(iScene);
	math::vec3f scale{1.f, 1.f, 1.f};
	entt::entity entity = iEntity;
	while (registry.valid(entity)) {
		const auto& local = registry.get<scene::component::Transform>(entity).transform.scale();
		scale = {scale.x() * local.x(), scale.y() * local.y(), scale.z() * local.z()};
		const auto parentId = registry.get<scene::component::Hierarchy>(entity).parentId;
		const auto parent = parentId == core::UUID{0} ? scene::Entity{} : iScene.findEntityByUUID(parentId);
		if (!parent)
			break;
		entity = static_cast<entt::entity>(parent);
	}
	return scale;
}

}// namespace

void ExposureRaster::measure(const std::span<const math::vec3f> iVertices,
							 const std::span<const ExposureTriangle> iTriangles, const size_t iPartCount,
							 const math::vec3d& iDirection, core::task::Scheduler* ioScheduler,
							 std::vector<PartArea>& oAreas) {
	OWL_PROFILE_FUNCTION()

	oAreas.assign(iPartCount, PartArea{});
	if (iTriangles.empty())
		return;
	// The view stands on the Y axis of the root, on Z when it looks along Y.
	const bool alongY = std::abs(iDirection.y()) > 0.9;
	const math::vec3d up = alongY ? math::vec3d{0.0, 0.0, 1.0} : math::vec3d{0.0, 1.0, 0.0};
	const math::vec3d right = (up ^ iDirection).normalized();
	const math::vec3d top = iDirection ^ right;
	m_projected.resize(iVertices.size());
	constexpr double infinity = std::numeric_limits<double>::infinity();
	math::vec2d lowest{infinity, infinity};
	math::vec2d highest{-infinity, -infinity};
	for (size_t index = 0; index < iVertices.size(); ++index) {
		const math::vec3d point = toDouble(iVertices[index]);
		const math::vec3d seen{point * right, point * top, point * iDirection};
		m_projected[index] = seen;
		lowest = {std::min(lowest.x(), seen.x()), std::min(lowest.y(), seen.y())};
		highest = {std::max(highest.x(), seen.x()), std::max(highest.y(), seen.y())};
	}
	const math::vec2d size = highest - lowest;
	if (!(size.x() > g_MinArea) || !(size.y() > g_MinArea))
		return;
	constexpr double pixels = resolution;
	for (auto& point: m_projected)
		point = {(point.x() - lowest.x()) / size.x() * pixels, (point.y() - lowest.y()) / size.y() * pixels, point.z()};
	m_depth.assign(size_t{resolution} * resolution, infinity);
	m_owner.assign(size_t{resolution} * resolution, g_NoPart);
	m_stamp.assign(size_t{resolution} * resolution, g_NoPart);
	m_counts.assign(bandCount * iPartCount, {0, 0});
	m_chunks.resize((iTriangles.size() + g_ChunkTriangles - 1) / g_ChunkTriangles);
	const auto sort = [&](const size_t iBegin, const size_t iEnd) -> void {
		for (size_t chunk = iBegin; chunk < iEnd; ++chunk) {
			const size_t first = chunk * g_ChunkTriangles;
			prepare(iTriangles.subspan(first, std::min(g_ChunkTriangles, iTriangles.size() - first)), m_chunks[chunk]);
		}
	};
	const auto draw = [&](const size_t iBegin, const size_t iEnd) -> void {
		for (size_t band = iBegin; band < iEnd; ++band) drawBand(band, iPartCount);
	};
	if (ioScheduler != nullptr && iTriangles.size() >= workerTriangles) {
		ioScheduler->parallelFor(m_chunks.size(), 1, sort);
		ioScheduler->parallelFor(bandCount, 1, draw);
	} else {
		sort(0, m_chunks.size());
		draw(0, bandCount);
	}
	const double pixelArea = size.x() * size.y() / (pixels * pixels);
	for (size_t part = 0; part < iPartCount; ++part) {
		uint64_t seen = 0;
		uint64_t covered = 0;
		for (size_t band = 0; band < bandCount; ++band) {
			seen += m_counts[band * iPartCount + part][0];
			covered += m_counts[band * iPartCount + part][1];
		}
		oAreas[part] = {.area = static_cast<double>(seen) * pixelArea,
						.silhouette = static_cast<double>(covered) * pixelArea};
	}
}

void ExposureRaster::prepare(const std::span<const ExposureTriangle> iTriangles, Chunk& oChunk) const {
	constexpr int32_t lastRow = static_cast<int32_t>(resolution) - 1;
	constexpr int32_t lastColumn = static_cast<int32_t>(resolution) - 1;
	constexpr auto rows = static_cast<int32_t>(bandRows);
	oChunk.records.clear();
	for (auto& band: oChunk.bands) band.clear();
	for (const auto& triangle: iTriangles) {
		const auto& a = m_projected[triangle.vertices[0]];
		auto b = m_projected[triangle.vertices[1]];
		auto c = m_projected[triangle.vertices[2]];
		// A pixel belongs to a triangle when its centre does: the first and last centres between the bounds.
		const int32_t row0 = std::max(static_cast<int32_t>(std::ceil(std::min({a.y(), b.y(), c.y()}) - 0.5)), 0);
		const int32_t row1 = std::min(static_cast<int32_t>(std::floor(std::max({a.y(), b.y(), c.y()}) - 0.5)), lastRow);
		if (row0 > row1)
			continue;
		const int32_t column0 = std::max(static_cast<int32_t>(std::ceil(std::min({a.x(), b.x(), c.x()}) - 0.5)), 0);
		const int32_t column1 =
				std::min(static_cast<int32_t>(std::floor(std::max({a.x(), b.x(), c.x()}) - 0.5)), lastColumn);
		if (column0 > column1)
			continue;
		double area = (b.x() - a.x()) * (c.y() - a.y()) - (b.y() - a.y()) * (c.x() - a.x());
		if (std::abs(area) < g_MinArea)
			continue;
		if (area < 0.0) {
			std::swap(b, c);
			area = -area;
		}
		oChunk.records.push_back({.corners = {a, b, c},
								  .area = area,
								  .part = triangle.part,
								  .row0 = row0,
								  .row1 = row1,
								  .column0 = column0,
								  .column1 = column1});
		const auto record = static_cast<uint32_t>(oChunk.records.size() - 1);
		for (int32_t band = row0 / rows; band <= row1 / rows; ++band)
			oChunk.bands[static_cast<size_t>(band)].push_back(record);
	}
}

void ExposureRaster::drawBand(const size_t iBand, const size_t iPartCount) {
	const auto counts = std::span{m_counts}.subspan(iBand * iPartCount, iPartCount);
	const auto firstRow = static_cast<int32_t>(iBand * bandRows);
	const int32_t lastRow = firstRow + static_cast<int32_t>(bandRows) - 1;
	for (const auto& chunk: m_chunks)
		for (const uint32_t index: chunk.bands[iBand]) {
			const Record& record = chunk.records[index];
			const auto& a = record.corners[0];
			const auto& b = record.corners[1];
			const auto& c = record.corners[2];
			const double area = record.area;
			const int32_t rowBegin = std::max(record.row0, firstRow);
			const int32_t rowEnd = std::min(record.row1, lastRow);
			for (int32_t row = rowBegin; row <= rowEnd; ++row) {
				const double y = static_cast<double>(row) + 0.5;
				// Each weight is constant - slope * (x - vertex.x) along the row.
				const double constantA = (c.x() - b.x()) * (y - b.y());
				const double slopeA = c.y() - b.y();
				const double constantB = (a.x() - c.x()) * (y - c.y());
				const double slopeB = a.y() - c.y();
				const double constantC = (b.x() - a.x()) * (y - a.y());
				const double slopeC = b.y() - a.y();
				// The weights are monotonic along the row, so the pixels inside a convex triangle are contiguous.
				bool inside = false;
				for (int32_t column = record.column0; column <= record.column1; ++column) {
					const double x = static_cast<double>(column) + 0.5;
					const double weightA = constantA - slopeA * (x - b.x());
					const double weightB = constantB - slopeB * (x - c.x());
					const double weightC = constantC - slopeC * (x - a.x());
					if (weightA < -g_EdgeTolerance || weightB < -g_EdgeTolerance || weightC < -g_EdgeTolerance) {
						if (inside)
							break;
						continue;
					}
					inside = true;
					const size_t pixel = static_cast<size_t>(row) * resolution + static_cast<size_t>(column);
					if (m_stamp[pixel] != record.part) {
						m_stamp[pixel] = record.part;
						++counts[record.part][1];
					}
					// At equal depth the first part keeps the pixel.
					const double depth = (weightA * a.z() + weightB * b.z() + weightC * c.z()) / area;
					if (depth < m_depth[pixel]) {
						m_depth[pixel] = depth;
						m_owner[pixel] = record.part;
					}
				}
			}
		}
	const size_t begin = static_cast<size_t>(firstRow) * resolution;
	for (size_t pixel = begin; pixel < begin + size_t{bandRows} * resolution; ++pixel)
		if (m_owner[pixel] != g_NoPart)
			++counts[m_owner[pixel]][0];
}

void AssemblyExposure::update(const scene::Scene& iScene, const entt::entity iRoot,
							  const std::span<const entt::entity> iParts) {
	if (!isCurrent(iScene, iRoot, iParts))
		rebuild(iScene, iRoot, iParts);
}

auto AssemblyExposure::isCurrent(const scene::Scene& iScene, const entt::entity iRoot,
								 const std::span<const entt::entity> iParts) const -> bool {
	if (m_sources.size() != iParts.size() + 1 || m_sources.front().entity != iRoot ||
		m_rootScale != worldScale(iScene, iRoot))
		return false;
	const auto& registry = scene::RegistryAccess::get(iScene);
	for (size_t index = 1; index < m_nodes.size(); ++index) {
		const auto& node = m_nodes[index];
		if (!registry.valid(node.entity) ||
			registry.get<scene::component::Hierarchy>(node.entity).parentId != node.parentId)
			return false;
		const auto& local = registry.get<scene::component::Transform>(node.entity).transform;
		if (local.translation() != node.local.translation() || local.rotation() != node.local.rotation() ||
			local.scale() != node.local.scale())
			return false;
	}
	for (size_t index = 0; index < m_sources.size(); ++index) {
		const auto& source = m_sources[index];
		if (index > 0 && source.entity != iParts[index - 1])
			return false;
		const auto* body = registry.try_get<scene::component::PhysicBody>(source.entity);
		if (body == nullptr || body->body.shape != source.shape || body->body.dimension != source.dimension ||
			body->body.colliderSize != source.size)
			return false;
		const auto* renderer = registry.try_get<scene::component::MeshRenderer>(source.entity);
		if (renderer == nullptr) {
			if (source.mesh != nullptr || !source.meshPath.empty())
				return false;
			continue;
		}
		if (renderer->meshPath != source.meshPath || (renderer->mesh != nullptr && renderer->mesh != source.mesh))
			return false;
		if (source.mesh != nullptr) {
			const auto& geometry = source.mesh->getGeometry();
			if (geometry.vertices.data() != source.vertices || geometry.vertices.size() != source.vertexCount ||
				geometry.indices.size() != source.indexCount)
				return false;
		}
	}
	return true;
}

void AssemblyExposure::rebuild(const scene::Scene& iScene, const entt::entity iRoot,
							   const std::span<const entt::entity> iParts) {
	OWL_PROFILE_FUNCTION()

	m_nodes.clear();
	m_nodeOf.clear();
	m_sources.clear();
	m_vertices.clear();
	m_triangles.clear();
	for (auto& view: m_views) view.direction = g_NoDirection;
	m_rootScale = worldScale(iScene, iRoot);
	m_nodes.push_back({.entity = iRoot, .parent = 0, .parentId = core::UUID{0}, .local = {}});
	m_nodeOf.emplace(iRoot, 0);
	addSource(iScene, iRoot);
	for (const auto part: iParts) addSource(iScene, part);
	std::vector<math::mat4> matrices(m_nodes.size());
	matrices.front() = math::Transform{{0.f, 0.f, 0.f}, {0.f, 0.f, 0.f}, m_rootScale}();
	for (size_t index = 1; index < m_nodes.size(); ++index)
		matrices[index] = matrices[m_nodes[index].parent] * m_nodes[index].local();
	m_places.clear();
	for (const auto& source: m_sources) m_places.push_back(matrices[source.node]);
	for (size_t index = 0; index < m_sources.size(); ++index)
		appendShape(m_sources[index], static_cast<uint32_t>(index));
}

auto AssemblyExposure::addNode(const scene::Scene& iScene, const entt::entity iEntity) -> size_t {
	const auto& registry = scene::RegistryAccess::get(iScene);
	std::vector<entt::entity> chain;
	size_t node = 0;
	entt::entity entity = iEntity;
	while (true) {
		if (const auto it = m_nodeOf.find(entity); it != m_nodeOf.end()) {
			node = it->second;
			break;
		}
		chain.push_back(entity);
		const auto parent = iScene.findEntityByUUID(registry.get<scene::component::Hierarchy>(entity).parentId);
		if (!parent)
			break;
		entity = static_cast<entt::entity>(parent);
	}
	for (size_t index = chain.size(); index-- > 0;) {
		const entt::entity child = chain[index];
		m_nodes.push_back({.entity = child,
						   .parent = node,
						   .parentId = registry.get<scene::component::Hierarchy>(child).parentId,
						   .local = registry.get<scene::component::Transform>(child).transform});
		node = m_nodes.size() - 1;
		m_nodeOf.emplace(child, node);
	}
	return node;
}

void AssemblyExposure::addSource(const scene::Scene& iScene, const entt::entity iEntity) {
	const auto& registry = scene::RegistryAccess::get(iScene);
	const size_t node = addNode(iScene, iEntity);
	auto& source = m_sources.emplace_back();
	source.entity = iEntity;
	source.node = node;
	if (const auto* body = registry.try_get<scene::component::PhysicBody>(iEntity); body != nullptr) {
		source.shape = body->body.shape;
		source.dimension = body->body.dimension;
		source.size = body->body.colliderSize;
	}
	const auto* renderer = registry.try_get<scene::component::MeshRenderer>(iEntity);
	if (renderer == nullptr)
		return;
	source.meshPath = renderer->meshPath;
	source.mesh = renderer->mesh;
	if (source.mesh == nullptr && !source.meshPath.empty() && iScene.getEngineContext() != nullptr)
		source.mesh = iScene.getEngineContext()->getMeshCache().get(source.meshPath);
	if (source.mesh == nullptr)
		return;
	const auto& geometry = source.mesh->getGeometry();
	source.vertices = geometry.vertices.data();
	source.vertexCount = geometry.vertices.size();
	source.indexCount = geometry.indices.size();
}

void AssemblyExposure::appendShape(const Source& iSource, const uint32_t iPart) {
	const auto& matrix = m_places[iPart];
	const auto first = static_cast<uint32_t>(m_vertices.size());
	const auto triangle = [&](const uint32_t iA, const uint32_t iB, const uint32_t iC) -> void {
		m_triangles.push_back({.vertices = {first + iA, first + iB, first + iC}, .part = iPart});
	};
	if (iSource.mesh != nullptr && !iSource.mesh->getGeometry().isEmpty()) {
		const auto& geometry = iSource.mesh->getGeometry();
		for (const auto& vertex: geometry.vertices) m_vertices.push_back(place(matrix, vertex.position));
		for (size_t index = 0; index + 2 < geometry.indices.size(); index += 3)
			triangle(geometry.indices[index], geometry.indices[index + 1], geometry.indices[index + 2]);
		return;
	}
	if (isRound(iSource.shape)) {
		const auto profile = roundProfile(iSource.shape, iSource.size);
		for (const auto& ring: profile)
			for (uint32_t side = 0; side < g_Sides; ++side) {
				const float angle =
						static_cast<float>(side) / static_cast<float>(g_Sides) * 2.f * std::numbers::pi_v<float>;
				m_vertices.push_back(
						place(matrix, {ring.x() * math::cos(angle), ring.y(), ring.x() * math::sin(angle)}));
			}
		for (uint32_t ring = 0; ring + 1 < static_cast<uint32_t>(profile.size()); ++ring)
			for (uint32_t side = 0; side < g_Sides; ++side) {
				const uint32_t next = (side + 1) % g_Sides;
				triangle(ring * g_Sides + side, ring * g_Sides + next, (ring + 1) * g_Sides + side);
				triangle(ring * g_Sides + next, (ring + 1) * g_Sides + next, (ring + 1) * g_Sides + side);
			}
		return;
	}
	// A 2D box has a depth of one unit.
	const bool space = iSource.dimension == scene::SceneBody::Dimension::Space;
	const math::vec3f half{iSource.size.x() * 0.5f, iSource.size.y() * 0.5f, space ? iSource.size.z() * 0.5f : 0.5f};
	for (uint32_t corner = 0; corner < 8; ++corner)
		m_vertices.push_back(
				place(matrix, {(corner & 1u) != 0 ? half.x() : -half.x(), (corner & 2u) != 0 ? half.y() : -half.y(),
							   (corner & 4u) != 0 ? half.z() : -half.z()}));
	for (const auto& corners: g_BoxTriangles) triangle(corners[0], corners[1], corners[2]);
}

auto AssemblyExposure::getAreas(const math::vec3d& iDirection, ExposureRaster& ioRaster,
								core::task::Scheduler* ioScheduler) -> std::span<const PartArea> {
	const auto direction = snapDirection(iDirection);
	++m_uses;
	auto* oldest = m_views.data();
	for (auto& view: m_views) {
		if (view.direction == direction) {
			view.lastUse = m_uses;
			return view.areas;
		}
		if (view.lastUse < oldest->lastUse)
			oldest = &view;
	}
	oldest->direction = direction;
	oldest->lastUse = m_uses;
	++m_rasters;
	const math::vec3d axis = math::vec3d{static_cast<double>(direction[0]), static_cast<double>(direction[1]),
										 static_cast<double>(direction[2])}
									 .normalized();
	ioRaster.measure(m_vertices, m_triangles, m_sources.size(), axis, ioScheduler, oldest->areas);
	return oldest->areas;
}

}// namespace owl::physics
