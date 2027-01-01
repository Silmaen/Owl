/**
 * @file ScatterModels.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "math/matrices.h"
#include "math/vectors.h"
#include "renderer/utils/ScatterCullingPass.h"

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace owl::core::task {
class Scheduler;
}// namespace owl::core::task

namespace owl::scene::render {

/// What the scattered objects of a rule share in a pass.
using ScatterView = renderer::utils::ScatterView;

/**
 * @brief
 *  The model matrices of the scattered objects of a rule, by level of detail, in the order of the cells: what
 *  `renderer::utils::ScatterCullingPass` computes on the GPU, for a device without compute and the meshes it leaves.
 *  The objects past the impostor distance are apart, as cards.
 */
class OWL_API ScatterModels final {
public:
	/// Objects under which the matrices are computed on the calling thread alone.
	static constexpr size_t g_parallelObjects = 4096;

	/**
	 * @brief
	 *  The objects drawn as cards of the impostor atlas of the rule.
	 */
	struct Cards {
		/// Model matrix of each card (`ImpostorAtlas::getCardModel`).
		std::vector<math::mat4> models;
		/// Tile of each card (`ImpostorAtlas::getTile`).
		std::vector<int32_t> tiles;
	};

	/**
	 * @brief
	 *  Forget the cells and the matrices, keeping the memory.
	 */
	void clear();

	/**
	 * @brief
	 *  Add a cell to draw.
	 * @param[in] iCell The cell, alive until `compute` returns.
	 * @param[in] iCentre Its centre, from the view origin, on the world axes.
	 * @param[in] iEye The eye from its centre, in the planet frame.
	 */
	void addCell(const renderer::PlanetScatterCell& iCell, const math::vec3& iCentre, const math::vec3& iEye);

	/**
	 * @brief
	 *  Compute the matrices of the objects of the cells within reach. The result does not depend on the scheduler.
	 * @param[in] iView What the objects share.
	 * @param[in] ioScheduler Shares the work from `g_parallelObjects` objects, null for the calling thread alone.
	 */
	void compute(const ScatterView& iView, core::task::Scheduler* ioScheduler);

	/**
	 * @brief
	 *  Get the matrices.
	 * @return The matrices by level of detail; levels may be empty.
	 */
	[[nodiscard]] auto getModels() const -> const std::vector<std::vector<math::mat4>>& { return m_models; }

	/**
	 * @brief
	 *  Get the cards.
	 * @return The cards, none without an impostor atlas.
	 */
	[[nodiscard]] auto getCards() const -> const Cards& { return m_cards; }

private:
	/// Matrices by level of detail.
	using Levels = std::vector<std::vector<math::mat4>>;
	/// A cell to draw.
	struct Item {
		/// The cell.
		const renderer::PlanetScatterCell* cell = nullptr;
		/// Its centre, from the view origin, on the world axes.
		math::vec3 centre;
		/// The eye from its centre, in the planet frame.
		math::vec3 eye;
	};
	/// The cells to draw.
	std::vector<Item> m_items;
	/// Objects of the cells.
	size_t m_objects = 0;
	/// The matrices.
	Levels m_models;
	/// The cards.
	Cards m_cards;
	/// Range of cells of each lane.
	std::vector<std::pair<size_t, size_t>> m_ranges;
	/// Matrices of each lane, joined in order (kept for their capacity).
	std::vector<Levels> m_lanes;
	/// Cards of each lane, joined in order (kept for their capacity).
	std::vector<Cards> m_laneCards;
};

}// namespace owl::scene::render
