/**
 * @file AssemblyFlex.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "math/vectors.h"
#include "renderer/MeshMerge.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace owl::scene::render {

/**
 * @brief
 *  One part of a bending assembly, in metres along the axes of its root.
 */
struct FlexLink {
	/// Identifier of the part: its deflection follows it when the list changes.
	uint64_t id = 0;
	/// Index of the part it hangs from, before its own; 0 for the root, the first of the list.
	uint32_t parent = 0;
	/// Place of the part from the root.
	math::vec3 place{0.f, 0.f, 0.f};
	/// Thickness of the part, 0 when it has no shape: the thinner of a part and its parent sets the stiffness.
	float size = 0.f;
	/// Distance from its place to the farthest point drawn with it.
	float radius = 0.f;
};

/**
 * @brief
 *  How much an assembly bends (`component::AssemblyDrawing`).
 */
struct FlexSettings {
	/// Degrees a link one metre thick turns under a torque of 1 kN m.
	float flexibility = 0.f;
	/// Most a part turns from the root, in degrees.
	float maxBend = 0.f;
};

/**
 * @brief
 *  Deflection of the parts of an assembly under the loads of their links, for the drawing alone.
 *
 * Each link is a hinge halfway between a part and the one it hangs from. The torque through it turns the part by a
 * small angle, reached through a damped spring integrated exactly, so the result depends neither on the length of a step nor
 * on their number. The angles add up from the root, which never moves, down to the tips.
 */
class OWL_API AssemblyFlex final {
public:
	/**
	 * @brief
	 *  Give the parts; one already known keeps its deflection and its load, one left out is forgotten.
	 * @param[in] iLinks The parts, the root first and each one after the part it hangs from.
	 */
	void setLinks(std::span<const FlexLink> iLinks);

	/**
	 * @brief
	 *  Give the load through the link of a part, kept until the next one.
	 * @param[in] iIndex Index of the part; the root is ignored.
	 * @param[in] iForce Force its parent applies on it, in newtons, in the axes of the root.
	 * @param[in] iTorque Torque its parent applies on it at its place, in newton metres, in the axes of the root.
	 */
	void setLoad(size_t iIndex, const math::vec3& iForce, const math::vec3& iTorque);

	/**
	 * @brief
	 *  Forget the loads: the assembly goes back to its shape.
	 */
	void clearLoads();

	/**
	 * @brief
	 *  Move the deflections in time and compute the bends.
	 * @param[in] iSettings How much the assembly bends.
	 * @param[in] iSeconds The time elapsed, 0 or less for none.
	 * @return True when a part moved.
	 */
	auto step(const FlexSettings& iSettings, double iSeconds) -> bool;

	/**
	 * @brief
	 *  Get what moves each part from its place to its bent one, in metres along the axes of the root.
	 * @return The bends, in the order of the parts.
	 */
	[[nodiscard]] auto getBends() const -> std::span<const renderer::PartBend> { return m_bends; }

	/**
	 * @brief
	 *  Get the farthest a point of the assembly can stand from its place.
	 * @return The distance in metres, 0 when nothing bends.
	 */
	[[nodiscard]] auto getReach() const -> float { return m_reach; }

private:
	/// What is known of the link of a part.
	struct State {
		/// Load of the link.
		math::vec3 force{0.f, 0.f, 0.f};
		/// Torque of the link at the place of the part.
		math::vec3 torque{0.f, 0.f, 0.f};
		/// Rotation the load holds the link at, as an axis times its angle.
		math::vec3 target{0.f, 0.f, 0.f};
		/// Rotation of the link.
		math::vec3 angle{0.f, 0.f, 0.f};
		/// Speed of the rotation of the link, in radians per second.
		math::vec3 speed{0.f, 0.f, 0.f};
	};
	/// The parts.
	std::vector<FlexLink> m_links;
	/// Their links.
	std::vector<State> m_states;
	/// Rotation of each part from the root, as an axis times its angle.
	std::vector<math::vec3> m_turns;
	/// The bend of each part.
	std::vector<renderer::PartBend> m_bends;
	/// Farthest move of a point.
	float m_reach = 0.f;
};

}// namespace owl::scene::render
