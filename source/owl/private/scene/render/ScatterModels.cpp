/**
 * @file ScatterModels.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "scene/render/ScatterModels.h"

#include "core/task/Scheduler.h"
#include "math/matrixCreation.h"
#include "renderer/MeshCache.h"
#include "renderer/PlanetScatter.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace owl::scene::render {

namespace {

// Lanes a thread gets, so that a thread whose cells are out of reach takes more of them.
constexpr size_t g_lanesPerThread = 2;

auto turn(const ScatterView& iView, const math::vec3& iVector) -> math::vec3 {
	return iView.axisX * iVector.x() + iView.axisY * iVector.y() + iView.axisZ * iVector.z();
}

// Size of an object at a distance: whole, then shrinking to nothing over the last tenth of its reach.
auto getFade(const float iDistance, const float iReach) -> float {
	return std::clamp((iReach - iDistance) / (iReach * 0.1f), 0.f, 1.f);
}

// Empties the levels and makes sure there are enough of them.
void resetLevels(std::vector<std::vector<math::mat4>>& ioModels, const size_t iCount) {
	ioModels.resize(std::max(ioModels.size(), iCount));
	for (auto& models: ioModels) models.clear();
}

// Appends the matrices of the objects of a cell within reach to those of their level of detail.
void appendCell(const renderer::PlanetScatterCell& iCell, const ScatterView& iView, const math::vec3& iCentre,
				const math::vec3& iEye, std::vector<std::vector<math::mat4>>& ioModels) {
	const float reachSq = iView.reach * iView.reach;
	const bool levels = iView.mesh != nullptr && iView.mesh->getLodCount() > 0;
	const float radius =
			levels ? (iView.mesh->getGeometry().boundsMax - iView.mesh->getGeometry().boundsMin).norm() * 0.5f : 0.f;
	for (const auto& object: iCell.instances) {
		const float distanceSq = (object.offset - iEye).normSq();
		if (distanceSq >= reachSq)
			continue;
		const float distance = std::sqrt(distanceSq);
		const float fade = std::min(getFade(distance, iView.reach), getFade(distance, iView.fadeReach));
		if (fade <= 0.f)
			continue;
		const math::vec3 place = iCentre + turn(iView, object.offset);
		size_t lod = 0;
		if (levels) {
			const float depth = iView.depthRow.x() * place.x() + iView.depthRow.y() * place.y() +
								iView.depthRow.z() * place.z() + iView.depthRow.w();
			lod = iView.mesh->selectLod(radius * object.scale * fade * iView.sizeScale / std::max(depth, 1e-4f));
		}
		auto& model = ioModels[lod].emplace_back(math::identity<float, 4>());
		for (size_t column = 0; column < 3; ++column) {
			const math::vec3 axis = turn(iView, object.axes[column]) * fade;
			for (size_t row = 0; row < 3; ++row) model(row, column) = axis[row];
		}
		for (size_t row = 0; row < 3; ++row) model(row, 3) = place[row];
	}
}

}// namespace

void ScatterModels::clear() {
	m_items.clear();
	m_objects = 0;
	resetLevels(m_models, 0);
}

void ScatterModels::addCell(const renderer::PlanetScatterCell& iCell, const math::vec3& iCentre,
							const math::vec3& iEye) {
	m_items.push_back({.cell = &iCell, .centre = iCentre, .eye = iEye});
	m_objects += iCell.instances.size();
}

void ScatterModels::compute(const ScatterView& iView, core::task::Scheduler* ioScheduler) {
	const size_t levelCount = iView.mesh == nullptr ? 1 : iView.mesh->getLodCount() + 1;
	resetLevels(m_models, levelCount);
	const auto append = [&](const size_t iBegin, const size_t iEnd, Levels& ioModels) -> void {
		for (size_t index = iBegin; index < iEnd; ++index)
			appendCell(*m_items[index].cell, iView, m_items[index].centre, m_items[index].eye, ioModels);
	};
	if (ioScheduler == nullptr || ioScheduler->getWorkerCount() == 0 || m_items.size() < 2 ||
		m_objects < g_parallelObjects) {
		append(0, m_items.size(), m_models);
		return;
	}
	// Contiguous lanes of about the same number of objects.
	const size_t threads = size_t{ioScheduler->getWorkerCount()} + 1;
	const size_t share = std::max(m_objects / (threads * g_lanesPerThread), g_parallelObjects / 4);
	m_ranges.clear();
	size_t begin = 0;
	size_t objects = 0;
	for (size_t index = 0; index < m_items.size(); ++index) {
		objects += m_items[index].cell->instances.size();
		if (objects < share && index + 1 < m_items.size())
			continue;
		m_ranges.emplace_back(begin, index + 1);
		begin = index + 1;
		objects = 0;
	}
	m_lanes.resize(std::max(m_lanes.size(), m_ranges.size()));
	ioScheduler->parallelFor(m_ranges.size(), 1, [&](const size_t iBegin, const size_t iEnd) -> void {
		for (size_t lane = iBegin; lane < iEnd; ++lane) {
			resetLevels(m_lanes[lane], levelCount);
			append(m_ranges[lane].first, m_ranges[lane].second, m_lanes[lane]);
		}
	});
	for (size_t level = 0; level < levelCount; ++level) {
		size_t total = 0;
		for (size_t lane = 0; lane < m_ranges.size(); ++lane) total += m_lanes[lane][level].size();
		m_models[level].reserve(total);
		for (size_t lane = 0; lane < m_ranges.size(); ++lane)
			m_models[level].insert(m_models[level].end(), m_lanes[lane][level].begin(), m_lanes[lane][level].end());
	}
}

}// namespace owl::scene::render
