/**
 * @file AssemblyLoads.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "math/vectors.h"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace owl::physics {

/// Rows of a symmetric inertia tensor, in kg m2.
using InertiaTensor = std::array<math::vec3d, 3>;

/**
 * @brief
 *  A force and a torque.
 */
struct LinkLoad {
	/// The force, in newtons.
	math::vec3d force{0.0, 0.0, 0.0};
	/// The torque, in newton metres.
	math::vec3d torque{0.0, 0.0, 0.0};
};

/**
 * @brief
 *  One part of an assembly: its mass, what it hangs from and what pushes it, in world axes around the centre of mass
 *  of the whole assembly.
 */
struct LoadNode {
	/// Index of the part it is linked to; its own index for the root.
	uint32_t parent = 0;
	/// Mass of the part, in kilograms.
	double mass = 0.0;
	/// Centre of mass of the part, from the one of the assembly.
	math::vec3d centre{0.0, 0.0, 0.0};
	/// Place of the part, where its link is, from the centre of mass of the assembly.
	math::vec3d place{0.0, 0.0, 0.0};
	/// Inertia of the part around its own centre of mass.
	InertiaTensor inertia{};
	/// What pushes the part, its torque taken at the centre of mass of the assembly.
	LinkLoad applied;
};

/**
 * @brief
 *  A point where something outside the assembly holds it: a contact, a wheel, a joint.
 */
struct LoadSupport {
	/// Index of the part held.
	uint32_t node = 0;
	/// The point, from the centre of mass of the assembly.
	math::vec3d arm{0.0, 0.0, 0.0};
	/// The support also holds a torque (a joint).
	bool holdsTorque = false;
};

/**
 * @brief
 *  How an assembly turns.
 */
struct LoadMotion {
	/// Angular velocity, in radians per second.
	math::vec3d angularVelocity{0.0, 0.0, 0.0};
	/// The assembly never turns.
	bool fixedRotation = false;
	/// The assembly stays in the XY plane.
	bool planar = false;
};

/**
 * @brief
 *  Product of an inertia tensor and a vector.
 * @param[in] iInertia The tensor.
 * @param[in] iVector The vector.
 * @return The product.
 */
[[nodiscard]] OWL_API auto applyInertia(const InertiaTensor& iInertia, const math::vec3d& iVector) -> math::vec3d;

/**
 * @brief
 *  Inertia of a whole assembly around its centre of mass.
 * @param[in] iNodes The parts.
 * @return The tensor.
 */
[[nodiscard]] OWL_API auto sumInertia(std::span<const LoadNode> iNodes) -> InertiaTensor;

/**
 * @brief
 *  Share a force and a torque between the supports of an assembly: the smallest forces that add up to both. What no
 *  force at these points can give goes to the supports that hold a torque.
 * @param[in,out] ioNodes The parts; the share of a support adds to what pushes its part.
 * @param[in] iSupports The supports; nothing happens without one.
 * @param[in] iLoad The force and the torque at the centre of mass of the assembly.
 */
OWL_API void shareSupports(std::span<LoadNode> ioNodes, std::span<const LoadSupport> iSupports, const LinkLoad& iLoad);

/**
 * @brief
 *  Forces inside a rigid assembly: one walk of the tree of its parts, from the leaves to the root.
 */
class OWL_API LoadSolver final {
public:
	/**
	 * @brief
	 *  Compute the load through each link: what the parent of a part applies on it for the part to follow the motion of
	 *  the assembly under what pushes it.
	 * @param[in] iNodes The parts; the accelerations of the assembly come from what pushes them all.
	 * @param[in] iMotion How the assembly turns.
	 * @param[out] oLinks The load of each part, its torque taken at the place of the part; zero for the root.
	 */
	void solve(std::span<const LoadNode> iNodes, const LoadMotion& iMotion, std::vector<LinkLoad>& oLinks);

private:
	/// Children of each part not summed yet.
	std::vector<uint32_t> m_waiting;
	/// The parts, children before their parent.
	std::vector<uint32_t> m_order;
};

}// namespace owl::physics
