/**
 * @file Atmosphere.h
 * @author Silmaen
 * @date 13/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "ComponentTraits.h"
#include "core/Core.h"
#include "core/Serializer.h"

namespace owl::scene::component {

/**
 * @brief
 *  The air around a gravity source: its density falls exponentially with the altitude, and it slows the bodies with
 *  a drag area (`SceneBody::dragArea`).
 *
 * The altitude is measured from the `radius` of the `GravitySource` of the same entity. At each fixed step a dynamic
 * body with a drag area inside the atmosphere is pushed by `-0.5 density |v| v dragArea`, `v` its velocity relative
 * to the entity (its `Orbit` velocity when it moves). Lua `physics.get_atmosphere` reads the density, the pressure and
 * the altitude at a point. The air is not drawn: the `Planet` atmosphere is its picture.
 * @ingroup experimental
 */
struct OWL_API Atmosphere {
	/// Whether the air slows the bodies.
	bool enabled = true;
	/// Density at the surface, in kilograms per cubic metre (1.225 on Earth).
	float surfaceDensity = 1.225f;
	/// Altitude over which the density falls by a factor e, in metres (about 8 500 on Earth).
	float scaleHeight = 5'000.f;
	/// Altitude of the top of the air, in metres: above it the density is 0.
	float height = 70'000.f;

	/// Lowest accepted `scaleHeight`.
	static constexpr float minScaleHeight = 1.f;

	/**
	 * @brief
	 *  Density of the air at an altitude.
	 * @param[in] iAltitude Altitude over the surface, in metres.
	 * @return The density, in kilograms per cubic metre; the surface density below the surface, 0 above the top.
	 */
	[[nodiscard]] auto getDensity(double iAltitude) const -> double;

	/**
	 * @brief
	 *  Pressure of the air at an altitude, for an air at the same temperature everywhere.
	 * @param[in] iAltitude Altitude over the surface, in metres.
	 * @param[in] iSurfaceGravity Pull at the surface, in metres per second squared.
	 * @return The pressure, in pascals: the density times the surface gravity times the scale height.
	 */
	[[nodiscard]] auto getPressure(double iAltitude, double iSurfaceGravity) const -> double;

	/**
	 * @brief
	 *  Get the display name for this component.
	 * @return The display name.
	 */
	static auto name() -> const char* { return "Atmosphere"; }

	/**
	 * @brief
	 *  Get the YAML key for this component.
	 * @return The YAML key.
	 */
	static auto key() -> const char* { return "Atmosphere"; }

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

}// namespace owl::scene::component
