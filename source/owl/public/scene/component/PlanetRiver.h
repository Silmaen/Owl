/**
 * @file PlanetRiver.h
 * @author Silmaen
 * @date 22/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "core/Macros.h"
#include "core/Serializer.h"
#include "renderer/PlanetTerrain.h"

#include <string>
#include <vector>

namespace owl::scene {
class Entity;
class Scene;
}// namespace owl::scene

namespace owl::scene::component {

/**
 * @brief
 *  A river, a lava flow or a canyon of a planet: the `Spline` of the same entity, a child of the `Planet`, carves a bed
 *  into its relief, for the drawing and for the physics.
 *
 * The spline points are in the frame of the planet through the transform of the entity (only their direction from
 * the centre counts: the bed follows the ground under them). Within `width / 2` of the curve the ground is lowered by
 * `depth`, then rises back over `falloff` metres; a `liquid` named after a liquid of the planet fills the bed up to
 * `fill` of its depth, an empty one leaves a dry canyon. A `lake` has a level surface instead: a spline of one point
 * gives a round one, more points a long or a branching one.
 */
struct OWL_API PlanetRiver {
	/// Width of the bed, in metres.
	float width = 8.f;
	/// Depth of the bed below the ground, in metres.
	float depth = 3.f;
	/// Distance, in metres, over which the banks rise back to the ground.
	float falloff = 6.f;
	/// Share of the depth the liquid fills, from 0 to 1.
	float fill = 0.8f;
	/// Name of the liquid of the planet filling the bed; empty for a dry bed.
	std::string liquid = "water";
	/// A lake or a pool: a level surface, at the lowest ground of the path less the unfilled depth, held by its banks.
	bool lake = false;
	/// How far the shore wanders from the path, in metres; 0 keeps the width even.
	float shoreNoise = 0.f;

	OWL_DIAG_PUSH
	OWL_DIAG_DISABLE_CLANG("-Wfloat-equal")
	/**
	 * @brief
	 *  Field-wise comparison.
	 * @param[in] iOther The river to compare with.
	 * @return True when all fields are equal.
	 */
	auto operator==(const PlanetRiver& iOther) const -> bool = default;
	OWL_DIAG_POP

	/**
	 * @brief
	 *  Get the display name for this component.
	 * @return The display name.
	 */
	static auto name() -> const char* { return "Planet River"; }

	/**
	 * @brief
	 *  Get the YAML key for this component.
	 * @return The YAML key.
	 */
	static auto key() -> const char* { return "PlanetRiver"; }

	/**
	 * @brief
	 *  Write this component to a YAML context.
	 * @param[in] iOut The YAML context.
	 */
	void serialize(const core::Serializer& iOut) const;

	/**
	 * @brief
	 *  Read this component from a YAML node.
	 * @param[in] iNode The YAML node to read.
	 */
	void deserialize(const core::Serializer& iNode);
};

/**
 * @brief
 *  The rivers of a planet: its direct children holding a `PlanetRiver` and a `Spline`, the curves sampled every few
 *  metres (at most `renderer::g_planetMaxRiverPoints` points) and put in the frame of the planet.
 * @param[in] iScene The scene.
 * @param[in] iPlanet The planet entity.
 * @return The river paths, in hierarchy order.
 */
[[nodiscard]] OWL_API auto collectPlanetRivers(const Scene& iScene, const Entity& iPlanet)
		-> std::vector<renderer::PlanetRiverPath>;

/**
 * @brief
 *  Give a planet the rivers of its children (`collectPlanetRivers`): its surface is made again on the next
 *  `Planet::getSurface` when they changed. Only the rivers whose component, curve or transform changed are sampled
 *  again: called every frame, it costs a comparison of their control points.
 * @param[in] iScene The scene.
 * @param[in] iPlanet The planet entity; ignored without a `Planet`.
 */
OWL_API void syncPlanetRivers(const Scene& iScene, const Entity& iPlanet);

}// namespace owl::scene::component
