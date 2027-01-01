/**
 * @file AssemblyHeat.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "AssemblyExposure.h"
#include "core/Core.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <entt/entt.hpp>
#include <limits>
#include <span>
#include <utility>
#include <vector>

namespace owl::scene {
class Scene;
}// namespace owl::scene

namespace owl::physics {

/**
 * @brief
 *  A body of uniform temperature in a heat graph, and what it exchanges outside the graph.
 */
struct HeatNode {
	/// Temperature, in kelvins.
	double temperature = 293.15;
	/// Heat capacity, in joules per kelvin.
	double capacity = 1000.0;
	/// Heat received, in watts.
	double power = 0.0;
	/// Conductance to the air, in watts per kelvin.
	double airConductance = 0.0;
	/// Temperature the air brings it to, in kelvins.
	double airTemperature = 0.0;
	/// Heat radiated per fourth power of the temperature, in watts per kelvin to the fourth.
	double radiation = 0.0;
	/// Temperature of what it radiates to, in kelvins.
	double surroundings = 2.7;
};

/**
 * @brief
 *  A conductance between two nodes of a heat graph.
 */
struct HeatLink {
	/// First node.
	uint32_t first = 0;
	/// Second node, another one.
	uint32_t second = 0;
	/// Conductance, in watts per kelvin.
	double conductance = 0.0;
};

/**
 * @brief
 *  Implicit step of a heat graph: backward Euler solved by Newton's method, each linear system by a sparse
 *  factorisation whose elimination order is kept until the links change.
 *
 * The step is stable at any length and loses no heat; a step long against the time constants goes to the equilibrium.
 */
class OWL_API HeatSolver final {
public:
	/**
	 * @brief
	 *  Move the temperatures over a step.
	 * @param[in,out] ioNodes The nodes; their temperature is written, never below 0.
	 * @param[in] iLinks The links.
	 * @param[in] iSeconds Length of the step, in seconds; nothing moves when it is not positive.
	 */
	void solve(std::span<HeatNode> ioNodes, std::span<const HeatLink> iLinks, double iSeconds);

private:
	/**
	 * @brief
	 *  Whether the elimination order was made for these links.
	 * @param[in] iNodes Number of nodes.
	 * @param[in] iLinks The links.
	 * @return True when it still holds.
	 */
	[[nodiscard]] auto isCurrent(size_t iNodes, std::span<const HeatLink> iLinks) const -> bool;
	/**
	 * @brief
	 *  Choose the elimination order and lay the factor out.
	 * @param[in] iNodes Number of nodes.
	 * @param[in] iLinks The links.
	 */
	void analyse(size_t iNodes, std::span<const HeatLink> iLinks);
	/**
	 * @brief
	 *  Solve the linear system of `m_diagonal`, `m_values` and `m_right`, the solution in `m_right`.
	 */
	void solveLinear();

	/// Column of the factor: a node and its entries, one per neighbour still there when it is eliminated.
	struct Column {
		uint32_t node = 0;
		size_t firstEntry = 0;
		size_t entryCount = 0;
		size_t firstTarget = 0;
	};
	std::vector<Column> m_columns;
	/// Node of each entry.
	std::vector<uint32_t> m_rows;
	/// Entry changed by each pair of entries of a column, pairs in order.
	std::vector<size_t> m_targets;
	/// Nodes of each link, as analysed.
	std::vector<std::array<uint32_t, 2>> m_ends;
	/// Entry of each link.
	std::vector<size_t> m_entryOf;
	std::vector<double> m_linkValues;
	std::vector<double> m_values;
	std::vector<double> m_fixed;
	std::vector<double> m_diagonal;
	std::vector<double> m_right;
	std::vector<double> m_start;
};

/**
 * @brief
 *  The air around an assembly, as its parts exchange heat with it.
 */
struct HeatAir {
	/// Heat the air carries per square metre and kelvin: density times speed times heat capacity, in W/(m2 K).
	double flux = 0.0;
	/// Temperature of the air stopped against a part, in kelvins.
	double recoveryTemperature = 0.0;
	/// Temperature the parts radiate to, in kelvins.
	double surroundings = 2.7;
};

/**
 * @brief
 *  The heat graph of an assembly: a node for each `ThermalPart`, a link from each to its nearest ancestor with one and
 *  to the part it names.
 */
class OWL_API AssemblyHeat final {
public:
	/**
	 * @brief
	 *  Read the components of an assembly.
	 * @param[in] iScene The scene.
	 * @param[in] iRoot The root.
	 * @param[in] iParts The parts merged into the root, in a stable order.
	 * @return False when no part has an enabled `ThermalPart`.
	 */
	auto gather(const scene::Scene& iScene, entt::entity iRoot, std::span<const entt::entity> iParts) -> bool;

	/**
	 * @brief
	 *  Put the assembly in the air, or in space.
	 * @param[in] iAir The air; a null flux leaves the radiation alone.
	 * @param[in] iAreas Area each part shows to the wind, the root first then the parts as given to `gather`; may be
	 *  empty without flux.
	 */
	void expose(const HeatAir& iAir, std::span<const PartArea> iAreas);

	/**
	 * @brief
	 *  Move the temperatures over a step and write them in the components.
	 * @param[in,out] ioScene The scene.
	 * @param[in] iSeconds Length of the step, in seconds.
	 */
	void step(scene::Scene& ioScene, double iSeconds);

private:
	/**
	 * @brief
	 *  Get the index of the node of an entity of the assembly.
	 * @param[in] iEntity The entity.
	 * @return The index, `noNode` without one.
	 */
	[[nodiscard]] auto nodeOf(entt::entity iEntity) const -> uint32_t;

	/// The index of no node.
	static constexpr uint32_t noNode = std::numeric_limits<uint32_t>::max();

	/// Entity and index in the assembly of each node.
	std::vector<std::pair<entt::entity, size_t>> m_parts;
	/// Share of the heat of the air each node takes.
	std::vector<double> m_transfers;
	/// The nodes of the last step.
	std::vector<HeatNode> m_nodes;
	/// The links between them.
	std::vector<HeatLink> m_links;
	/// Nodes by entity, sorted, for the look-ups.
	std::vector<std::pair<entt::entity, uint32_t>> m_sorted;
	/// The solver, which keeps the elimination order of the assembly.
	HeatSolver m_solver;
};

}// namespace owl::physics
