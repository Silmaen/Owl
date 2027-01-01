/**
 * @file AssemblyLoads.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "AssemblyLoads.h"

#include "debug/Profiler.h"

namespace owl::physics {

namespace {

// Share of the trace added to a tensor before it is solved, for supports in a line.
constexpr double g_Regularisation = 1e-5;

// Adds the inertia of a mass at an offset (the parallel axis theorem).
void addOffsetMass(InertiaTensor& ioInertia, const double iMass, const math::vec3d& iOffset) {
	const std::array offset{iOffset.x(), iOffset.y(), iOffset.z()};
	const double square = iOffset.normSq();
	for (size_t row = 0; row < 3; ++row) {
		ioInertia[row] -= iOffset * (iMass * offset[row]);
		ioInertia[row][row] += iMass * square;
	}
}

// Solution of a symmetric system, zero when it has none.
auto solveSymmetric(const InertiaTensor& iMatrix, const math::vec3d& iRight) -> math::vec3d {
	const auto& [first, second, third] = iMatrix;
	const double determinant = first * (second ^ third);
	if (!(determinant > 0.0))
		return {0.0, 0.0, 0.0};
	return math::vec3d{iRight * (second ^ third), first * (iRight ^ third), first * (second ^ iRight)} / determinant;
}

}// namespace

auto applyInertia(const InertiaTensor& iInertia, const math::vec3d& iVector) -> math::vec3d {
	return {iInertia[0] * iVector, iInertia[1] * iVector, iInertia[2] * iVector};
}

auto sumInertia(const std::span<const LoadNode> iNodes) -> InertiaTensor {
	InertiaTensor total{};
	for (const auto& node: iNodes) {
		for (size_t row = 0; row < 3; ++row) total[row] += node.inertia[row];
		addOffsetMass(total, node.mass, node.centre);
	}
	return total;
}

void shareSupports(const std::span<LoadNode> ioNodes, const std::span<const LoadSupport> iSupports,
				   const LinkLoad& iLoad) {
	if (iSupports.empty())
		return;
	const double share = 1.0 / static_cast<double>(iSupports.size());
	math::vec3d middle{0.0, 0.0, 0.0};
	double holders = 0.0;
	for (const auto& support: iSupports) {
		middle += support.arm * share;
		holders += support.holdsTorque ? 1.0 : 0.0;
	}
	// Each support gets an even part of the force, and a part across its distance to the middle that turns.
	const math::vec3d turn = iLoad.torque - (middle ^ iLoad.force);
	InertiaTensor spread{};
	for (const auto& support: iSupports) addOffsetMass(spread, 1.0, support.arm - middle);
	const double trace = spread[0].x() + spread[1].y() + spread[2].z();
	for (size_t row = 0; row < 3; ++row) spread[row][row] += trace * g_Regularisation;
	const math::vec3d twist = solveSymmetric(spread, turn);
	math::vec3d given{0.0, 0.0, 0.0};
	for (const auto& support: iSupports) {
		const math::vec3d offset = support.arm - middle;
		const math::vec3d push = twist ^ offset;
		given += offset ^ push;
		const math::vec3d force = iLoad.force * share + push;
		ioNodes[support.node].applied.force += force;
		ioNodes[support.node].applied.torque += support.arm ^ force;
	}
	if (holders > 0.0)
		for (const auto& support: iSupports)
			if (support.holdsTorque)
				ioNodes[support.node].applied.torque += (turn - given) / holders;
}

void LoadSolver::solve(const std::span<const LoadNode> iNodes, const LoadMotion& iMotion,
					   std::vector<LinkLoad>& oLinks) {
	OWL_PROFILE_FUNCTION()

	oLinks.assign(iNodes.size(), {});
	m_waiting.assign(iNodes.size(), 0);
	m_order.clear();
	double mass = 0.0;
	LinkLoad total;
	for (const auto& node: iNodes) {
		mass += node.mass;
		total.force += node.applied.force;
		total.torque += node.applied.torque;
	}
	const math::vec3d acceleration = mass > 0.0 ? total.force / mass : math::vec3d{0.0, 0.0, 0.0};
	const math::vec3d& spin = iMotion.angularVelocity;
	math::vec3d turning{0.0, 0.0, 0.0};
	if (!iMotion.fixedRotation) {
		const auto inertia = sumInertia(iNodes);
		if (!iMotion.planar)
			turning = solveSymmetric(inertia, total.torque);
		else if (inertia[2].z() > 0.0)
			turning.z() = total.torque.z() / inertia[2].z();
	}
	for (uint32_t index = 0; index < static_cast<uint32_t>(iNodes.size()); ++index) {
		const auto& node = iNodes[index];
		const math::vec3d swept = spin ^ node.centre;
		const math::vec3d needed = (acceleration + (turning ^ node.centre) + (spin ^ swept)) * node.mass;
		oLinks[index].force = needed - node.applied.force;
		oLinks[index].torque = (node.centre ^ needed) + applyInertia(node.inertia, turning) +
							   (spin ^ applyInertia(node.inertia, spin)) - node.applied.torque;
		if (node.parent != index)
			++m_waiting[node.parent];
	}
	for (uint32_t index = 0; index < static_cast<uint32_t>(iNodes.size()); ++index)
		if (m_waiting[index] == 0)
			m_order.push_back(index);
	// A part carries what hangs from it: it is summed once all its children are.
	for (size_t next = 0; next < m_order.size(); ++next) {
		const uint32_t index = m_order[next];
		const uint32_t parent = iNodes[index].parent;
		if (parent == index)
			continue;
		oLinks[parent].force += oLinks[index].force;
		oLinks[parent].torque += oLinks[index].torque;
		if (--m_waiting[parent] == 0)
			m_order.push_back(parent);
	}
	for (size_t index = 0; index < iNodes.size(); ++index) {
		auto& [force, torque] = oLinks[index];
		if (iNodes[index].parent == index) {
			oLinks[index] = {};
			continue;
		}
		torque -= iNodes[index].place ^ force;
		if (iMotion.planar) {
			force.z() = 0.0;
			torque = {0.0, 0.0, torque.z()};
		}
	}
}

}// namespace owl::physics
