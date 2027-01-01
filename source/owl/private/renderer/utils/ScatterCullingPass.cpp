/**
 * @file ScatterCullingPass.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "ScatterCullingPass.h"

#include "ImpostorAtlas.h"
#include "renderer/Material.h"
#include "renderer/MeshCache.h"
#include "renderer/gpu/RenderDevice.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <utility>

namespace owl::renderer::utils {

namespace {
constexpr const char* g_renderer = "mesh_culling";
constexpr const char* g_shaderName = "scatter_culling";
constexpr uint32_t g_bindingObjects = 0;
constexpr uint32_t g_bindingPages = 1;
constexpr uint32_t g_bindingParams = 2;
constexpr uint32_t g_bindingCommands = 3;
constexpr uint32_t g_bindingVisible = 4;
constexpr uint32_t g_bindingPyramid = 5;
constexpr uint32_t g_bindingRules = 6;
constexpr uint32_t g_bindingInstances = 7;
// Objects of the first object buffer.
constexpr uint32_t g_minObjects = 16384;
// Passes a cell stays in a new object buffer after its last draw.
constexpr uint64_t g_keptPasses = 1024;
// Depth under which a screen size stops growing.
constexpr float g_minDepth = 1e-4f;

static_assert(sizeof(PlanetScatterInstance) == 52, "PlanetScatterInstance must match ScatterObject.");
static_assert(sizeof(ScatterCullingPass::Level) == 16, "Level must match ScatterLevel in scatter_culling.slang.");
static_assert(sizeof(ScatterCullingPass::Rule) == 256, "Rule must match ScatterRule in scatter_culling.slang.");
static_assert(sizeof(ScatterCullingPass::Page) == 64, "Page must match ScatterPage in scatter_culling.slang.");

auto fadeAt(const float iDistance, const float iReach) -> float {
	return std::clamp((iReach - iDistance) / (iReach * 0.1f), 0.f, 1.f);
}

auto withW(const math::vec3& iVector, const float iW) -> math::vec4 {
	return {iVector.x(), iVector.y(), iVector.z(), iW};
}

auto getRadius(const MeshResource& iMesh) -> float {
	return (iMesh.getGeometry().boundsMax - iMesh.getGeometry().boundsMin).norm() * 0.5f;
}
}// namespace

auto ScatterView::getCardDistance() const -> float {
	return impostor != nullptr && impostorDistance > 0.f ? impostorDistance : std::numeric_limits<float>::max();
}

auto ScatterView::getFade(const float iDistance) const -> float {
	return std::min(fadeAt(iDistance, reach), fadeAt(iDistance, fadeReach));
}

auto getScatterLevels(const ScatterView& iView, const PlanetScatterCell& iCell, const math::vec3& iCentre,
					  const math::vec3& iEye) -> ScatterLevels {
	// Widened for the rounding of the objects themselves.
	constexpr float slack = 1e-3f;
	const float extent = static_cast<float>(iCell.extent) * (1.f + slack) + slack;
	const float distance = iEye.norm();
	const float cardDistance = iView.getCardDistance();
	const float spreadOfCards = extent + distance * 1e-5f;
	ScatterLevels levels{.meshes = distance - spreadOfCards < cardDistance,
						 .cards = distance + spreadOfCards >= cardDistance};
	if (iView.mesh == nullptr || iView.mesh->getLodCount() == 0)
		return levels;
	const math::vec3 row{iView.depthRow.x(), iView.depthRow.y(), iView.depthRow.z()};
	const float depth = row * iCentre + iView.depthRow.w();
	const float spread = row.norm() * extent;
	const float size = getRadius(*iView.mesh) * iView.sizeScale;
	const float largest = size * iView.maxScale * iView.getFade(distance - extent) * (1.f + slack) /
						  std::max(depth - spread, g_minDepth);
	const float smallest = size * iView.minScale * iView.getFade(distance + extent) * (1.f - slack) /
						   std::max(depth + spread, g_minDepth);
	levels.first = iView.mesh->selectLod(largest);
	levels.last = iView.mesh->selectLod(smallest);
	return levels;
}

void ScatterCullingPass::init(gpu::RenderDevice& ioDevice, const MeshCullingPass& iCulling) {
	mp_device = &ioDevice;
	mp_culling = &iCulling;
	if (!iCulling.isGpu() || m_shader)
		return;
	m_shader = gpu::ComputeShader::create(*mp_device, g_shaderName, g_renderer);
	if (!m_shader) {
		OWL_CORE_WARN("ScatterCullingPass: Compute shader unavailable, the scattered objects are placed on the CPU.")
	}
}

void ScatterCullingPass::shutdown() {
	clear();
	m_shader.reset();
	m_objects.reset();
	m_objectCapacity = 0;
	m_objectEnd = 0;
	m_staging.clear();
	m_ranges.clear();
	m_uploadedCount = 0;
	for (auto* const grown:
		 {&m_pageBuffer, &m_ruleBuffer, &m_paramBuffer, &m_commandBuffer, &m_visibleBuffer, &m_instanceBuffer})
		*grown = {};
	mp_culling = nullptr;
	mp_device = nullptr;
}

auto ScatterCullingPass::canDraw(const MeshResource& iMesh) -> bool {
	if (iMesh.getLodCount() >= g_maxLevels)
		return false;
	for (size_t submesh = 0; submesh < iMesh.getSubmeshes().size(); ++submesh)
		if (const auto& material = iMesh.getFileMaterial(submesh); material && material->isBlended())
			return false;
	return true;
}

void ScatterCullingPass::clear() {
	++m_clock;
	m_cells.clear();
	m_pages.clear();
	m_rules.clear();
	m_commandHost.clear();
	m_draws.clear();
	m_objectCount = 0;
	m_visibleCount = 0;
}

void ScatterCullingPass::queue(const ScatterView& iView, MeshResource& ioMesh, const int32_t iEntityId,
							   const std::span<const Cell> iCells) {
	const auto ruleIndex = static_cast<uint32_t>(m_rules.size());
	const size_t firstPage = m_pages.size();
	std::array<uint32_t, g_maxLevels> objects{};
	uint32_t cards = 0;
	for (const auto& cell: iCells) {
		if (!cell.placed || cell.placed->instances.empty())
			continue;
		const auto count = static_cast<uint32_t>(cell.placed->instances.size());
		const auto levels = getScatterLevels(iView, *cell.placed, cell.centre, cell.eye);
		if (levels.meshes)
			for (size_t level = levels.first; level <= levels.last; ++level) objects[level] += count;
		if (levels.cards)
			cards += count;
		m_cells.push_back({.placed = cell.placed, .firstPage = m_pages.size()});
		for (uint32_t offset = 0; offset < count; offset += g_pageObjects)
			m_pages.push_back({.centre = withW(cell.centre, 0.f),
							   .eye = withW(cell.eye, 0.f),
							   .first = offset,
							   .count = std::min(count - offset, g_pageObjects),
							   .rule = ruleIndex,
							   .slot = m_objectCount + offset,
							   .firstLevel = static_cast<uint32_t>(levels.first),
							   .lastLevel = static_cast<uint32_t>(levels.last)});
		m_objectCount += count;
	}
	if (m_pages.size() == firstPage)
		return;
	const auto& geometry = ioMesh.getGeometry();
	auto& rule = m_rules.emplace_back(Rule{.axisX = withW(iView.axisX, iView.reach),
										   .axisY = withW(iView.axisY, iView.fadeReach),
										   .axisZ = withW(iView.axisZ, getRadius(ioMesh)),
										   .depthRow = iView.depthRow,
										   .boxMin = withW(geometry.boundsMin, iView.sizeScale),
										   .boxMax = withW(geometry.boundsMax, iView.getCardDistance()),
										   .entityId = iEntityId});
	for (size_t index = 0; index < rule.levels.size(); ++index) {
		if (objects[index] == 0)
			continue;
		auto& level = rule.levels[index];
		level = {.screenSize = ioMesh.getLodScreenSize(index),
				 .visibleBase = m_visibleCount,
				 .firstCommand = static_cast<uint32_t>(m_commandHost.size()),
				 .commandCount = 0};
		m_visibleCount += objects[index];
		for (size_t submesh = 0; submesh < ioMesh.getSubmeshes().size(); ++submesh) {
			const auto& material = ioMesh.getFileMaterial(submesh);
			const auto& mesh = ioMesh.getSubmeshMesh(submesh, false, index, false);
			if (!material || !mesh)
				continue;
			m_commandHost.push_back({.indexCount = mesh->getIndexCount()});
			m_draws.push_back({.mesh = mesh, .material = material.get(), .visibleBase = level.visibleBase});
			++level.commandCount;
		}
	}
	if (cards == 0 || !iView.impostor->getCardMesh())
		return;
	const auto& quad = iView.impostor->getCardMesh()->getSubmeshMesh(0, false);
	if (!quad)
		return;
	rule.card = {.screenSize = 0.f,
				 .visibleBase = m_visibleCount,
				 .firstCommand = static_cast<uint32_t>(m_commandHost.size()),
				 .commandCount = 1};
	m_visibleCount += cards;
	m_commandHost.push_back({.indexCount = quad->getIndexCount()});
	m_draws.push_back(
			{.mesh = quad, .material = iView.impostor->getMaterial().get(), .visibleBase = rule.card.visibleBase});
}

auto ScatterCullingPass::findRange(const PlanetScatterCell& iCell) -> Range* {
	const auto found = m_ranges.find(&iCell);
	if (found == m_ranges.end() || found->second.cell.expired())
		return nullptr;
	found->second.lastUsed = m_clock;
	return &found->second;
}

void ScatterCullingPass::append(const shared<const PlanetScatterCell>& iCell) {
	const auto count = static_cast<uint32_t>(iCell->instances.size());
	m_ranges[iCell.get()] = {.cell = iCell, .first = m_objectEnd, .count = count, .lastUsed = m_clock};
	m_staging.insert(m_staging.end(), iCell->instances.begin(), iCell->instances.end());
	m_objectEnd += count;
}

auto ScatterCullingPass::rebuild(const uint32_t iMissing) -> bool {
	std::erase_if(m_ranges, [this](const auto& iEntry) -> bool {
		return iEntry.second.cell.expired() || iEntry.second.lastUsed + g_keptPasses < m_clock;
	});
	uint32_t needed = iMissing;
	for (const auto& entry: m_ranges) needed += entry.second.count;
	const uint32_t capacity = std::max(needed + needed / 2, g_minObjects);
	// A new buffer, never the old one rewritten: the passes recorded before in the frame still read that one.
	m_objects = gpu::StorageBuffer::createPersistent(
			*mp_device, capacity * static_cast<uint32_t>(sizeof(PlanetScatterInstance)), g_bindingObjects, g_renderer);
	m_objectEnd = 0;
	if (!m_objects) {
		OWL_CORE_ERROR_ONCE("ScatterCullingPass: Cannot create a buffer of {} scattered objects.", capacity)
		m_objectCapacity = 0;
		m_ranges.clear();
		return false;
	}
	m_objectCapacity = capacity;
	for (auto& [address, range]: m_ranges) {
		const auto cell = range.cell.lock();
		if (!cell)
			continue;
		range.first = m_objectEnd;
		m_staging.insert(m_staging.end(), cell->instances.begin(), cell->instances.end());
		m_objectEnd += range.count;
	}
	return true;
}

auto ScatterCullingPass::upload() -> bool {
	uint32_t missing = 0;
	for (const auto& cell: m_cells)
		if (findRange(*cell.placed) == nullptr)
			missing += static_cast<uint32_t>(cell.placed->instances.size());
	m_staging.clear();
	uint32_t start = m_objectEnd;
	if (!m_objects || m_objectEnd + missing > m_objectCapacity) {
		if (!rebuild(missing))
			return false;
		start = 0;
	}
	for (size_t index = 0; index < m_cells.size(); ++index) {
		const auto& placed = m_cells[index].placed;
		if (findRange(*placed) == nullptr)
			append(placed);
		const uint32_t first = m_ranges.at(placed.get()).first;
		const size_t end = index + 1 < m_cells.size() ? m_cells[index + 1].firstPage : m_pages.size();
		for (size_t page = m_cells[index].firstPage; page < end; ++page) m_pages[page].first += first;
	}
	if (m_staging.empty())
		return true;
	constexpr auto size = static_cast<uint32_t>(sizeof(PlanetScatterInstance));
	m_objects->setData(m_staging.data(), static_cast<uint32_t>(m_staging.size()) * size, start * size);
	m_uploadedCount += m_staging.size();
	return true;
}

auto ScatterCullingPass::reserve(GrownBuffer& ioBuffer, const size_t iCount, const size_t iElementSize,
								 const uint32_t iBinding, const bool iPersistent) const -> bool {
	if (ioBuffer.buffer && iCount <= ioBuffer.capacity)
		return true;
	const size_t capacity = std::max({iCount, ioBuffer.capacity * 2, size_t{g_pageObjects}});
	const auto size = static_cast<uint32_t>(capacity * iElementSize);
	ioBuffer.buffer = iPersistent ? gpu::StorageBuffer::createPersistent(*mp_device, size, iBinding, g_renderer)
								  : gpu::StorageBuffer::create(*mp_device, size, iBinding, g_renderer);
	ioBuffer.capacity = ioBuffer.buffer ? capacity : 0;
	if (!ioBuffer.buffer) {
		OWL_CORE_ERROR_ONCE("ScatterCullingPass: Cannot create a buffer of {} bytes.", size)
	}
	return ioBuffer.buffer != nullptr;
}

auto ScatterCullingPass::cull(const math::Frustum& iFrustum, const bool iOcclusion) -> bool {
	OWL_PROFILE_FUNCTION()

	if (mp_device == nullptr || m_pages.empty() || m_commandHost.empty())
		return false;
	using DrawCommand = MeshCullingPass::DrawCommand;
	using Params = MeshCullingPass::Params;
	if (!upload() || !reserve(m_pageBuffer, m_pages.size(), sizeof(Page), g_bindingPages, false) ||
		!reserve(m_ruleBuffer, m_rules.size(), sizeof(Rule), g_bindingRules, false) ||
		!reserve(m_paramBuffer, 1, sizeof(Params), g_bindingParams, false) ||
		!reserve(m_commandBuffer, m_commandHost.size(), sizeof(DrawCommand), g_bindingCommands, false) ||
		!reserve(m_visibleBuffer, m_visibleCount, sizeof(uint32_t), g_bindingVisible, true) ||
		!reserve(m_instanceBuffer, m_objectCount, sizeof(MeshInstance), g_bindingInstances, true))
		return false;
	const auto pageCount = static_cast<uint32_t>(m_pages.size());
	const Params params = mp_culling->getParams(iFrustum, pageCount, iOcclusion);
	m_pageBuffer.buffer->setData(m_pages.data(), static_cast<uint32_t>(std::span{m_pages}.size_bytes()), 0);
	m_ruleBuffer.buffer->setData(m_rules.data(), static_cast<uint32_t>(std::span{m_rules}.size_bytes()), 0);
	m_paramBuffer.buffer->setData(&params, static_cast<uint32_t>(sizeof(Params)), 0);
	m_commandBuffer.buffer->setData(m_commandHost.data(), static_cast<uint32_t>(std::span{m_commandHost}.size_bytes()),
									0);
	if (!isGpu())
		return false;
	m_shader->bindStorageBuffer(g_bindingObjects, m_objects);
	m_shader->bindStorageBuffer(g_bindingPages, m_pageBuffer.buffer);
	m_shader->bindStorageBuffer(g_bindingParams, m_paramBuffer.buffer);
	m_shader->bindStorageBuffer(g_bindingCommands, m_commandBuffer.buffer);
	m_shader->bindStorageBuffer(g_bindingVisible, m_visibleBuffer.buffer);
	m_shader->bindStorageBuffer(g_bindingPyramid, mp_culling->getPyramidBuffer());
	m_shader->bindStorageBuffer(g_bindingRules, m_ruleBuffer.buffer);
	m_shader->bindStorageBuffer(g_bindingInstances, m_instanceBuffer.buffer);
	// The draws of the previous pass end their reads before the outputs they share are written again.
	mp_device->storageBufferMemoryBarrier();
	m_shader->dispatch(std::min(pageCount, g_dispatchRow), (pageCount + g_dispatchRow - 1) / g_dispatchRow, 1);
	mp_device->storageBufferMemoryBarrier();
	return true;
}

}// namespace owl::renderer::utils
