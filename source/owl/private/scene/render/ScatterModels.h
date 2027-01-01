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

#include <cstddef>
#include <utility>
#include <vector>

namespace owl::core::task {
class Scheduler;
}// namespace owl::core::task

namespace owl::renderer {
struct PlanetScatterCell;
class MeshResource;
}// namespace owl::renderer

namespace owl::scene::render {

/**
 * @brief
 *  What the matrices of the scattered objects of a rule share in a pass.
 */
struct OWL_API ScatterView {
	/// World axes of the planet, in single precision.
	math::vec3 axisX{1.f, 0.f, 0.f};
	/// Second axis.
	math::vec3 axisY{0.f, 1.f, 0.f};
	/// Third axis.
	math::vec3 axisZ{0.f, 0.f, 1.f};
	/// Last row of the view-projection of the levels of detail, giving the depth of a point.
	math::vec4 depthRow{0.f, 0.f, 0.f, 1.f};
	/// Screen size of a unit sphere at depth 1, the quality bias included.
	float sizeScale = 0.f;
	/// Distance the objects are drawn up to in this pass, in metres.
	float reach = 0.f;
	/// Distance of the rule, over the last tenth of which the objects shrink, in metres.
	float fadeReach = 0.f;
	/// The mesh of the rule, giving the levels of detail.
	const renderer::MeshResource* mesh = nullptr;
};

/**
 * @brief
 *  The model matrices of the scattered objects of a rule, by level of detail, in the order of the cells.
 */
class OWL_API ScatterModels final {
public:
	/// Objects under which the matrices are computed on the calling thread alone.
	static constexpr size_t g_parallelObjects = 4096;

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
	/// Range of cells of each lane.
	std::vector<std::pair<size_t, size_t>> m_ranges;
	/// Matrices of each lane, joined in order (kept for their capacity).
	std::vector<Levels> m_lanes;
};

}// namespace owl::scene::render
