/**
 * @file AssemblyHeat.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "AssemblyHeat.h"

#include "debug/Profiler.h"
#include "scene/Entity.h"
#include "scene/RegistryAccess.h"
#include "scene/Scene.h"
#include "scene/component/Hierarchy.h"
#include "scene/component/ThermalPart.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace owl::physics {

namespace {

// Stefan-Boltzmann constant, in W/(m2 K4).
constexpr double g_StefanBoltzmann = 5.670374419e-8;
// Newton's method stops when no temperature moves by more than this share, or after this many iterations.
constexpr double g_Tolerance = 1e-9;
constexpr uint32_t g_MaxIterations = 100;

auto cube(const double iValue) -> double { return iValue * iValue * iValue; }

auto fourth(const double iValue) -> double { return iValue * iValue * iValue * iValue; }

}// namespace

auto HeatSolver::isCurrent(const size_t iNodes, const std::span<const HeatLink> iLinks) const -> bool {
	return m_columns.size() == iNodes &&
		   std::ranges::equal(m_ends, iLinks, [](const std::array<uint32_t, 2>& iEnds, const HeatLink& iLink) -> bool {
			   return iEnds[0] == iLink.first && iEnds[1] == iLink.second;
		   });
}

void HeatSolver::analyse(const size_t iNodes, const std::span<const HeatLink> iLinks) {
	OWL_PROFILE_FUNCTION()

	m_columns.clear();
	m_rows.clear();
	m_targets.clear();
	m_ends.clear();
	m_entryOf.clear();
	std::vector<std::set<uint32_t>> neighbours(iNodes);
	for (const auto& link: iLinks) {
		m_ends.push_back({link.first, link.second});
		neighbours[link.first].insert(link.second);
		neighbours[link.second].insert(link.first);
	}
	// The node with the fewest neighbours goes first, the first one at equality: a tree gets no new entry.
	std::set<std::pair<size_t, uint32_t>> waiting;
	for (uint32_t node = 0; node < iNodes; ++node) waiting.emplace(neighbours[node].size(), node);
	std::vector<size_t> columnOf(iNodes, 0);
	while (!waiting.empty()) {
		const uint32_t node = waiting.begin()->second;
		waiting.erase(waiting.begin());
		const auto& around = neighbours[node];
		columnOf[node] = m_columns.size();
		m_columns.push_back({.node = node, .firstEntry = m_rows.size(), .entryCount = around.size(), .firstTarget = 0});
		m_rows.insert(m_rows.end(), around.begin(), around.end());
		for (const uint32_t other: around) {
			waiting.erase({neighbours[other].size(), other});
			neighbours[other].erase(node);
			for (const uint32_t third: around)
				if (third != other)
					neighbours[other].insert(third);
			waiting.emplace(neighbours[other].size(), other);
		}
	}
	// The entry of a pair is in the column of the node eliminated first, its rows sorted.
	const auto entryOf = [&](const uint32_t iFirst, const uint32_t iSecond) -> size_t {
		const bool inOrder = columnOf[iFirst] < columnOf[iSecond];
		const auto& column = m_columns[columnOf[inOrder ? iFirst : iSecond]];
		const auto rows = std::span{m_rows}.subspan(column.firstEntry, column.entryCount);
		const auto found = std::ranges::lower_bound(rows, inOrder ? iSecond : iFirst);
		return column.firstEntry + static_cast<size_t>(found - rows.begin());
	};
	for (auto& column: m_columns) {
		column.firstTarget = m_targets.size();
		for (size_t first = 0; first < column.entryCount; ++first)
			for (size_t second = first + 1; second < column.entryCount; ++second)
				m_targets.push_back(entryOf(m_rows[column.firstEntry + first], m_rows[column.firstEntry + second]));
	}
	for (const auto& ends: m_ends) m_entryOf.push_back(entryOf(ends[0], ends[1]));
}

void HeatSolver::solveLinear() {
	for (const auto& column: m_columns) {
		const double pivot = m_diagonal[column.node];
		const double right = m_right[column.node];
		size_t target = column.firstTarget;
		const size_t end = column.firstEntry + column.entryCount;
		for (size_t entry = column.firstEntry; entry < end; ++entry) {
			const double share = m_values[entry] / pivot;
			m_diagonal[m_rows[entry]] -= share * m_values[entry];
			m_right[m_rows[entry]] -= share * right;
			for (size_t other = entry + 1; other < end; ++other, ++target)
				m_values[m_targets[target]] -= share * m_values[other];
		}
	}
	for (size_t index = m_columns.size(); index-- > 0;) {
		const auto& column = m_columns[index];
		double right = m_right[column.node];
		for (size_t entry = column.firstEntry; entry < column.firstEntry + column.entryCount; ++entry)
			right -= m_values[entry] * m_right[m_rows[entry]];
		m_right[column.node] = right / m_diagonal[column.node];
	}
}

void HeatSolver::solve(const std::span<HeatNode> ioNodes, const std::span<const HeatLink> iLinks,
					   const double iSeconds) {
	if (ioNodes.empty() || !(iSeconds > 0.0))
		return;
	if (!isCurrent(ioNodes.size(), iLinks))
		analyse(ioNodes.size(), iLinks);
	m_start.resize(ioNodes.size());
	m_fixed.resize(ioNodes.size());
	m_right.resize(ioNodes.size());
	for (size_t node = 0; node < ioNodes.size(); ++node) {
		m_start[node] = ioNodes[node].temperature;
		m_fixed[node] = ioNodes[node].capacity / iSeconds + ioNodes[node].airConductance;
	}
	m_linkValues.assign(m_rows.size(), 0.0);
	for (size_t link = 0; link < iLinks.size(); ++link) {
		m_linkValues[m_entryOf[link]] -= iLinks[link].conductance;
		m_fixed[iLinks[link].first] += iLinks[link].conductance;
		m_fixed[iLinks[link].second] += iLinks[link].conductance;
	}
	// The unknown is the change of temperature: what is left of each balance is the right-hand side.
	for (uint32_t iteration = 0; iteration < g_MaxIterations; ++iteration) {
		m_values = m_linkValues;
		m_diagonal = m_fixed;
		for (size_t index = 0; index < ioNodes.size(); ++index) {
			const auto& node = ioNodes[index];
			m_diagonal[index] += 4.0 * node.radiation * cube(node.temperature);
			m_right[index] = node.power - node.capacity / iSeconds * (node.temperature - m_start[index]) +
							 node.airConductance * (node.airTemperature - node.temperature) +
							 node.radiation * (fourth(node.surroundings) - fourth(node.temperature));
		}
		for (const auto& link: iLinks) {
			const double flow = link.conductance * (ioNodes[link.second].temperature - ioNodes[link.first].temperature);
			m_right[link.first] += flow;
			m_right[link.second] -= flow;
		}
		solveLinear();
		bool settled = true;
		for (size_t index = 0; index < ioNodes.size(); ++index) {
			auto& temperature = ioNodes[index].temperature;
			const double next = std::max(temperature + m_right[index], 0.0);
			settled = settled && std::abs(next - temperature) <= g_Tolerance * std::max(next, 1.0);
			temperature = next;
		}
		if (settled)
			return;
	}
}

auto AssemblyHeat::nodeOf(const entt::entity iEntity) const -> uint32_t {
	const auto found = std::ranges::lower_bound(m_sorted, iEntity, {}, &std::pair<entt::entity, uint32_t>::first);
	return found != m_sorted.end() && found->first == iEntity ? found->second : noNode;
}

auto AssemblyHeat::gather(const scene::Scene& iScene, const entt::entity iRoot,
						  const std::span<const entt::entity> iParts) -> bool {
	m_parts.clear();
	m_transfers.clear();
	m_nodes.clear();
	m_links.clear();
	m_sorted.clear();
	const auto& registry = scene::RegistryAccess::get(iScene);
	const auto add = [&](const entt::entity iPart, const size_t iIndex) -> void {
		const auto* part = registry.try_get<scene::component::ThermalPart>(iPart);
		if (part == nullptr || !part->enabled)
			return;
		m_sorted.emplace_back(iPart, static_cast<uint32_t>(m_nodes.size()));
		m_parts.emplace_back(iPart, iIndex);
		m_transfers.push_back(static_cast<double>(part->airTransfer));
		using scene::component::ThermalPart;
		m_nodes.push_back({.temperature = std::clamp(part->temperature, 0.0, ThermalPart::maxTemperature),
						   .capacity = static_cast<double>(std::max(part->capacity, ThermalPart::minCapacity)),
						   .power = static_cast<double>(part->power),
						   .radiation = static_cast<double>(part->emissivity) * g_StefanBoltzmann *
										static_cast<double>(part->radiatingArea)});
	};
	add(iRoot, 0);
	for (size_t index = 0; index < iParts.size(); ++index) add(iParts[index], index + 1);
	if (m_nodes.empty())
		return false;
	std::ranges::sort(m_sorted);
	const auto join = [&](const uint32_t iNode, const uint32_t iOther, const float iConductance) -> void {
		if (iOther != noNode && iOther != iNode && iConductance > 0.f)
			m_links.push_back({.first = iNode, .second = iOther, .conductance = static_cast<double>(iConductance)});
	};
	for (uint32_t node = 0; node < static_cast<uint32_t>(m_parts.size()); ++node) {
		const auto& part = registry.get<scene::component::ThermalPart>(m_parts[node].first);
		uint32_t carrier = noNode;
		entt::entity entity = m_parts[node].first;
		while (carrier == noNode && entity != iRoot) {
			const auto parent = iScene.findEntityByUUID(registry.get<scene::component::Hierarchy>(entity).parentId);
			if (!parent)
				break;
			entity = static_cast<entt::entity>(parent);
			carrier = nodeOf(entity);
		}
		join(node, carrier, part.conductance);
		if (part.link == core::UUID{0})
			continue;
		if (const auto other = iScene.findEntityByUUID(part.link); other)
			join(node, nodeOf(static_cast<entt::entity>(other)), part.linkConductance);
	}
	return true;
}

void AssemblyHeat::expose(const HeatAir& iAir, const std::span<const PartArea> iAreas) {
	for (size_t node = 0; node < m_nodes.size(); ++node) {
		const size_t part = m_parts[node].second;
		const double area = part < iAreas.size() ? iAreas[part].area : 0.0;
		m_nodes[node].airConductance = m_transfers[node] * iAir.flux * area;
		m_nodes[node].airTemperature = iAir.recoveryTemperature;
		m_nodes[node].surroundings = iAir.surroundings;
	}
}

void AssemblyHeat::step(scene::Scene& ioScene, const double iSeconds) {
	m_solver.solve(m_nodes, m_links, iSeconds);
	auto& registry = scene::RegistryAccess::get(ioScene);
	for (size_t node = 0; node < m_nodes.size(); ++node)
		if (const double temperature = m_nodes[node].temperature; std::isfinite(temperature))
			registry.get<scene::component::ThermalPart>(m_parts[node].first).temperature =
					std::min(temperature, scene::component::ThermalPart::maxTemperature);
}

}// namespace owl::physics
