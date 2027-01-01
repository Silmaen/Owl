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
#include "renderer/utils/ImpostorAtlas.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <span>
#include <vector>

namespace owl::scene::render {

namespace {

// Lanes a thread gets, so that a thread whose cells are out of reach takes more of them.
constexpr size_t g_lanesPerThread = 2;

auto turn(const ScatterView& iView, const math::vec3& iVector) -> math::vec3 {
	return iView.axisX * iVector.x() + iView.axisY * iVector.y() + iView.axisZ * iVector.z();
}

// Empties the levels and makes sure there are enough of them.
void resetLevels(std::vector<std::vector<math::mat4>>& ioModels, const size_t iCount) {
	ioModels.resize(std::max(ioModels.size(), iCount));
	for (auto& models: ioModels) models.clear();
}

void resetCards(ScatterModels::Cards& ioCards) {
	ioCards.models.clear();
	ioCards.tiles.clear();
}

// Appends the card of an object, from its model matrix, its axes and the direction of the eye in the planet frame.
void appendCard(const renderer::utils::ImpostorAtlas& iAtlas, const renderer::PlanetScatterInstance& iObject,
				const math::vec3& iToEye, const float iFade, const math::mat4& iModel, ScatterModels::Cards& ioCards) {
	const auto& axes = iObject.axes;
	const auto& centre = iAtlas.getCentre();
	const math::vec3 direction = iToEye - (axes[0] * centre.x() + axes[1] * centre.y() + axes[2] * centre.z()) * iFade;
	const auto cell =
			renderer::utils::ImpostorAtlas::getCell({direction * axes[0], direction * axes[1], direction * axes[2]});
	ioCards.models.push_back(iAtlas.getCardModel(iModel, cell));
	ioCards.tiles.push_back(renderer::utils::ImpostorAtlas::getTile(cell));
}

// Appends the matrices of the objects of a cell within reach to those of their level of detail, or to the cards.
void appendCell(const renderer::PlanetScatterCell& iCell, const ScatterView& iView, const math::vec3& iCentre,
				const math::vec3& iEye, std::vector<std::vector<math::mat4>>& ioModels, ScatterModels::Cards& ioCards) {
	const float reachSq = iView.reach * iView.reach;
	const auto levels = renderer::utils::getScatterLevels(iView, iCell, iCentre, iEye);
	const bool select = levels.first != levels.last;
	const float cardDistance = iView.getCardDistance();
	const float radius =
			select ? (iView.mesh->getGeometry().boundsMax - iView.mesh->getGeometry().boundsMin).norm() * 0.5f : 0.f;
	for (const auto& object: iCell.instances) {
		const float distanceSq = (object.offset - iEye).normSq();
		if (distanceSq >= reachSq)
			continue;
		const float distance = std::sqrt(distanceSq);
		const float fade = iView.getFade(distance);
		if (fade <= 0.f)
			continue;
		const math::vec3 place = iCentre + turn(iView, object.offset);
		math::mat4 model = math::identity<float, 4>();
		for (size_t column = 0; column < 3; ++column) {
			const math::vec3 axis = turn(iView, object.axes[column]) * fade;
			for (size_t row = 0; row < 3; ++row) model(row, column) = axis[row];
		}
		for (size_t row = 0; row < 3; ++row) model(row, 3) = place[row];
		if (distance >= cardDistance) {
			appendCard(*iView.impostor, object, iEye - object.offset, fade, model, ioCards);
			continue;
		}
		size_t lod = levels.first;
		if (select) {
			const float depth = iView.depthRow.x() * place.x() + iView.depthRow.y() * place.y() +
								iView.depthRow.z() * place.z() + iView.depthRow.w();
			lod = iView.mesh->selectLod(radius * object.scale * fade * iView.sizeScale / std::max(depth, 1e-4f));
		}
		ioModels[lod].push_back(model);
	}
}

}// namespace

void ScatterModels::clear() {
	m_items.clear();
	m_objects = 0;
	resetLevels(m_models, 0);
	resetCards(m_cards);
}

void ScatterModels::addCell(const renderer::PlanetScatterCell& iCell, const math::vec3& iCentre,
							const math::vec3& iEye) {
	m_items.push_back({.cell = &iCell, .centre = iCentre, .eye = iEye});
	m_objects += iCell.instances.size();
}

void ScatterModels::compute(const ScatterView& iView, core::task::Scheduler* ioScheduler) {
	const size_t levelCount = iView.mesh == nullptr ? 1 : iView.mesh->getLodCount() + 1;
	resetLevels(m_models, levelCount);
	resetCards(m_cards);
	const auto append = [&](const size_t iBegin, const size_t iEnd, Levels& ioModels, Cards& ioCards) -> void {
		for (size_t index = iBegin; index < iEnd; ++index)
			appendCell(*m_items[index].cell, iView, m_items[index].centre, m_items[index].eye, ioModels, ioCards);
	};
	if (ioScheduler == nullptr || ioScheduler->getWorkerCount() == 0 || m_items.size() < 2 ||
		m_objects < g_parallelObjects) {
		append(0, m_items.size(), m_models, m_cards);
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
	m_laneCards.resize(m_lanes.size());
	ioScheduler->parallelFor(m_ranges.size(), 1, [&](const size_t iBegin, const size_t iEnd) -> void {
		for (size_t lane = iBegin; lane < iEnd; ++lane) {
			resetLevels(m_lanes[lane], levelCount);
			resetCards(m_laneCards[lane]);
			append(m_ranges[lane].first, m_ranges[lane].second, m_lanes[lane], m_laneCards[lane]);
		}
	});
	for (size_t level = 0; level < levelCount; ++level) {
		size_t total = 0;
		for (size_t lane = 0; lane < m_ranges.size(); ++lane) total += m_lanes[lane][level].size();
		m_models[level].reserve(total);
		for (size_t lane = 0; lane < m_ranges.size(); ++lane)
			m_models[level].insert(m_models[level].end(), m_lanes[lane][level].begin(), m_lanes[lane][level].end());
	}
	for (const auto& cards: std::span{m_laneCards}.first(m_ranges.size())) {
		m_cards.models.insert(m_cards.models.end(), cards.models.begin(), cards.models.end());
		m_cards.tiles.insert(m_cards.tiles.end(), cards.tiles.begin(), cards.tiles.end());
	}
}

}// namespace owl::scene::render
