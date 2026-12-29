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
#include "core/Macros.h"
#include "core/Serializer.h"
#include "math/vectors.h"

#include <cstddef>
#include <vector>

namespace owl::scene::component {

/// Most levels of the profile of an `Atmosphere`.
constexpr size_t g_atmosphereMaxLevels = 64;

/**
 * @brief
 *  The air at one altitude of the profile of an `Atmosphere`.
 */
struct OWL_API AirLevel {
	/// Altitude over the surface, in metres.
	float altitude = 0.f;
	/// Density, in kilograms per cubic metre.
	float density = 1.225f;
	/// Temperature, in kelvins.
	float temperature = 288.15f;
	/// Mean molar mass of the gas, in kilograms per mole (0.029 for air, 0.044 for carbon dioxide).
	float molarMass = 0.02897f;

	OWL_DIAG_PUSH
	OWL_DIAG_DISABLE_CLANG("-Wfloat-equal")
	/**
	 * @brief
	 *  Field-wise comparison.
	 * @param[in] iOther The level to compare with.
	 * @return True when all fields are equal.
	 */
	auto operator==(const AirLevel& iOther) const -> bool = default;
	OWL_DIAG_POP
};

/**
 * @brief
 *  The air around a gravity source: its density falls exponentially with the altitude, and it slows the bodies with
 *  a drag area (`SceneBody::dragArea`).
 *
 * The altitude is measured from the `radius` of the `GravitySource` of the same entity. At each fixed step a dynamic
 * body with a drag area inside the atmosphere is pushed by `-0.5 density |v| v dragArea`, `v` its velocity relative
 * to the entity (its `Orbit` velocity when it moves). Lua `physics.get_atmosphere` reads the density, the pressure and
 * the altitude at a point. The air is not drawn: the `Planet` atmosphere is its picture.
 *
 * The air blows: a wind of `wind` at the surface turning to `windAloft` at `windAloftAltitude` and above, along the
 * surface (its vertical part is taken off over a `GravitySource`), with gusts of `gustStrength` drawn from a noise of
 * size `gustScale` carried by the wind. The drag works on the velocity relative to it, `physics.get_wind` reads it,
 * `World` particles with a `windResponse` drift with it and the cloud shells of a `Planet` of the entity follow it.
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

	/// Velocity of the wind at the surface, in metres per second, along the world axes.
	math::vec3 wind{0.f, 0.f, 0.f};
	/// Velocity of the wind at `windAloftAltitude` and above, in metres per second.
	math::vec3 windAloft{0.f, 0.f, 0.f};
	/// Altitude where the wind reaches `windAloft`, in metres; it changes linearly from the surface up to it.
	float windAloftAltitude = 1'000.f;
	/// Largest speed the gusts add to the wind, in metres per second; 0 blows steadily.
	float gustStrength = 0.f;
	/// Size of a gust, in metres: the scale of the noise the gusts are drawn from.
	float gustScale = 50.f;

	/// Temperature of the air, in kelvins, when it has no profile.
	float temperature = 288.15f;
	/// Mean molar mass of the gas, in kilograms per mole, when it has no profile.
	float molarMass = 0.02897f;
	/// Ratio of the specific heats of the gas (1.4 for air, 1.3 for carbon dioxide), for its speed of sound.
	float heatRatio = 1.4f;
	/**
	 * Measured air by altitude, sorted, empty for the exponential of `surfaceDensity` and `scaleHeight`: the density is
	 * interpolated on a log scale, the temperature and the molar mass linearly; above the last level the density falls
	 * with `scaleHeight`, at its temperature and molar mass.
	 */
	std::vector<AirLevel> profile;

	/// Lowest accepted `scaleHeight`.
	static constexpr float minScaleHeight = 1.f;
	/// Universal gas constant, in joules per mole and kelvin.
	static constexpr double gasConstant = 8.314462618;

	/**
	 * @brief
	 *  Density of the air at an altitude.
	 * @param[in] iAltitude Altitude over the surface, in metres.
	 * @return The density, in kilograms per cubic metre; the surface density below the surface, 0 above the top.
	 */
	[[nodiscard]] auto getDensity(double iAltitude) const -> double;

	/**
	 * @brief
	 *  Pressure of the air at an altitude.
	 * @param[in] iAltitude Altitude over the surface, in metres.
	 * @param[in] iSurfaceGravity Pull at the surface, in metres per second squared.
	 * @return The pressure, in pascals: with a profile the ideal gas law of the density, the temperature and the molar
	 *  mass; without one, an air at the same temperature everywhere (the density times the surface gravity times the
	 *  scale height).
	 */
	[[nodiscard]] auto getPressure(double iAltitude, double iSurfaceGravity) const -> double;

	/**
	 * @brief
	 *  Temperature of the air at an altitude.
	 * @param[in] iAltitude Altitude over the surface, in metres.
	 * @return The temperature, in kelvins.
	 */
	[[nodiscard]] auto getTemperature(double iAltitude) const -> double;

	/**
	 * @brief
	 *  Mean molar mass of the gas at an altitude.
	 * @param[in] iAltitude Altitude over the surface, in metres.
	 * @return The molar mass, in kilograms per mole.
	 */
	[[nodiscard]] auto getMolarMass(double iAltitude) const -> double;

	/**
	 * @brief
	 *  Speed of sound in the air at an altitude: `sqrt(heatRatio R T / M)`.
	 * @param[in] iAltitude Altitude over the surface, in metres.
	 * @return The speed, in metres per second.
	 */
	[[nodiscard]] auto getSpeedOfSound(double iAltitude) const -> double;

	/**
	 * @brief
	 *  Copy with every field in its accepted range and the profile sorted by altitude.
	 * @return The clamped atmosphere.
	 */
	[[nodiscard]] auto clamped() const -> Atmosphere;

	/**
	 * @brief
	 *  Velocity of the authored wind at a point, before the motion of the entity is added.
	 * @param[in] iAltitude Altitude over the surface, in metres.
	 * @param[in] iOffset The point relative to the entity, in metres (where the gusts are drawn).
	 * @param[in] iSeconds Time of the scene, in seconds (the gusts move with the wind and change over time).
	 * @return The wind, in metres per second; zero when the air is disabled or above its top.
	 */
	[[nodiscard]] auto getWind(double iAltitude, const math::vec3d& iOffset, double iSeconds) const -> math::vec3d;

	/**
	 * @brief
	 *  Whether the air blows: a wind or gusts are set.
	 * @return True when `getWind` can be non-zero.
	 */
	[[nodiscard]] auto hasWind() const -> bool;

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
