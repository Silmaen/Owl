/**
 * @file Star.h
 * @author Silmaen
 * @date 26/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "core/Serializer.h"
#include "math/vectors.h"

namespace owl::scene {
class Entity;
class Scene;
}// namespace owl::scene

namespace owl::scene::component {

/// Mean distance of the Earth to the Sun, in metres: the default reference distance of a star.
constexpr double g_astronomicalUnit = 1.495978707e11;

/// Radius of the Sun, in metres: the default radius of a star.
constexpr double g_solarRadius = 6.957e8;

/// Surface temperature of the Sun, in kelvins.
constexpr float g_solarTemperature = 5772.f;

/// A star lighting a receiver below this share of the brightest one is left out (a far star is a point of the sky).
constexpr float g_starLightThreshold = 1.e-3f;

/**
 * @brief
 *  Makes the directional `Light` of its entity a star: a light at the world position of the entity, not along one
 *  direction.
 *
 * Every receiver takes the direction of the star from where it stands: a mesh from its own position, a planet (its
 * terrain, its atmosphere, clouds and rings) from its centre, so two planets far apart are both lit from where the star
 * is for them. The `intensity` of the light is its illuminance at `referenceDistance`, and falls with the square of
 * the distance beyond. The light keeps its colour (unless `temperature` sets it), its shadows, its flare and its
 * eclipses. Several stars light a scene together: a planet takes the two brightest ones for its sky.
 */
struct OWL_API Star {
	/// Distance where the receiver gets the `intensity` of the light, in metres; 0 keeps the same illuminance anywhere.
	double referenceDistance = g_astronomicalUnit;
	/// Radius of the star, in metres: its apparent size (soft shadows, highlight, eclipses) shrinks with the distance.
	double radius = g_solarRadius;
	/// Surface temperature in kelvins, giving the colour of the light (a black body); 0 keeps the colour of the light.
	float temperature = 0.f;

	/**
	 * @brief
	 *  Share of the illuminance of the light a receiver at a distance gets.
	 * @param[in] iDistance Distance of the receiver to the star, in metres.
	 * @return 1 at `referenceDistance`, the inverse square beyond and below; 1 without a reference distance.
	 */
	[[nodiscard]] auto getFalloff(double iDistance) const -> double;

	/**
	 * @brief
	 *  Apparent radius of the star seen from a distance.
	 * @param[in] iDistance Distance to the star, in metres.
	 * @return The angle, in radians; half a turn inside the star.
	 */
	[[nodiscard]] auto getAngularRadius(double iDistance) const -> double;

	/**
	 * @brief
	 *  Colour of a black body, the colour of a star of that surface temperature.
	 * @param[in] iKelvin The temperature, clamped to [1000, 40000].
	 * @return The colour, sRGB, its largest channel 1.
	 */
	[[nodiscard]] static auto colorOfTemperature(float iKelvin) -> math::vec3;

	/**
	 * @brief
	 *  Name of the component.
	 * @return The name.
	 */
	static auto name() -> const char* { return "Star"; }

	/**
	 * @brief
	 *  Key of the component in a scene file.
	 * @return The key.
	 */
	static auto key() -> const char* { return "Star"; }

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
 *  The light a star or a directional light gives a receiver.
 */
struct OWL_API StarLight {
	/// Unit world direction from the receiver toward the light.
	math::vec3d toLight{0., 1., 0.};
	/// Linear colour times the illuminance at the receiver, in lux, eclipses left out.
	math::vec3 illuminance{0.f, 0.f, 0.f};
	/// Apparent radius of the light seen from the receiver, in radians.
	float angularRadius = 0.f;
	/// Whether the light is a `Star`; false for a plain directional light.
	bool star = false;
};

/**
 * @brief
 *  Direction toward a directional light and the illuminance it gives a receiver, the light a star or not.
 * @param[in] iLight The entity holding the directional `Light`.
 * @param[in] iReceiver World position of the receiver.
 * @return The light at the receiver; nothing lit for an entity without `Light`.
 */
[[nodiscard]] OWL_API auto getStarLight(const Entity& iLight, const math::vec3d& iReceiver) -> StarLight;

/**
 * @brief
 *  Linear colour of a directional light, the black body of its `Star` when that one gives a temperature.
 * @param[in] iLight The entity holding the `Light`.
 * @return The colour, linear, without the intensity; black for an entity without `Light`.
 */
[[nodiscard]] OWL_API auto getLightLinearColor(const Entity& iLight) -> math::vec3;

/**
 * @brief
 *  Brightness of a light at a receiver: its illuminance times the luminance of its colour.
 * @param[in] iLight The light at the receiver.
 * @return The brightness, in lux.
 */
[[nodiscard]] OWL_API auto getBrightness(const StarLight& iLight) -> float;

}// namespace owl::scene::component
