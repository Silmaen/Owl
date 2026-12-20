/**
 * @file QualitySettings.h
 * @author Silmaen
 * @date 20/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"

#include <cstdint>
#include <optional>
#include <string_view>

namespace owl::renderer {

/**
 * @brief
 *  Named graphics quality levels.
 */
enum struct QualityPreset : uint8_t {
	Low,///< Cheapest: small shadow maps, two cascades, coarser levels of detail, fewer particles.
	Medium,///< Reduced shadows and particles.
	High,///< The engine defaults: nothing is scaled.
	Ultra,///< Larger shadow maps and finer levels of detail.
	Custom///< Values that match none of the other presets.
};

/**
 * @brief
 *  The graphics options a player chooses, applied by the renderer to every scene it draws.
 *
 * Honoured now: `shadowScale`, `maxCascades`, `lodBias` and `particleScale`. Kept and persisted but inert, because no
 * backend applies them yet: `renderScale` (the scene is always drawn at the size of the frame), `msaaSamples` (the
 * off-screen targets are single-sampled; anti-aliasing is the post-process of the camera) and `textureScale` (textures
 * load at their full size).
 */
struct OWL_API QualitySettings {
	/// Fraction of the frame size the 3D scene is drawn at, from 0.25 to 2 (inert).
	float renderScale = 1.f;
	/// Factor of the shadow map size of every light, from 0.25 to 2; the result stays within 256 and 4096 texels.
	float shadowScale = 1.f;
	/// Most shadow cascades of a directional light, from 1 to 4.
	uint32_t maxCascades = 4;
	/// Levels of detail bias: each unit halves the screen size a mesh is judged at (coarser), a negative one refines.
	float lodBias = 0.f;
	/// Samples per pixel of the scene, 1, 2, 4 or 8 (inert).
	uint32_t msaaSamples = 1;
	/// Factor of the emission rate and the bursts of every particle emitter, from 0 to 2.
	float particleScale = 1.f;
	/// Fraction of the size textures load at, from 0.25 to 1 (inert).
	float textureScale = 1.f;

	/**
	 * @brief
	 *  Compare two settings.
	 * @param[in] iOther The other settings.
	 * @return True when every field is equal.
	 */
	[[nodiscard]] auto operator==(const QualitySettings& iOther) const -> bool = default;

	/**
	 * @brief
	 *  Bring every field back into its range.
	 * @return The settings within their ranges (`msaaSamples` rounded down to a power of two).
	 */
	[[nodiscard]] auto clamped() const -> QualitySettings;

	/**
	 * @brief
	 *  Get the values of a preset.
	 * @param[in] iPreset The preset (`Custom` gives `High`).
	 * @return The settings.
	 */
	[[nodiscard]] static auto fromPreset(QualityPreset iPreset) -> QualitySettings;

	/**
	 * @brief
	 *  Find the preset these values are.
	 * @return The preset whose values are equal after clamping, `Custom` when none.
	 */
	[[nodiscard]] auto getPreset() const -> QualityPreset;

	/**
	 * @brief
	 *  Get the lower-case name of a preset.
	 * @param[in] iPreset The preset.
	 * @return `low`, `medium`, `high`, `ultra` or `custom`.
	 */
	[[nodiscard]] static auto presetName(QualityPreset iPreset) -> std::string_view;

	/**
	 * @brief
	 *  Read a preset from its name.
	 * @param[in] iName The name, in any case.
	 * @return The preset, nothing for an unknown name.
	 */
	[[nodiscard]] static auto parsePreset(std::string_view iName) -> std::optional<QualityPreset>;

	/**
	 * @brief
	 *  Size of a shadow map after the shadow scale.
	 * @param[in] iResolution The size the light asks for, in texels.
	 * @return The size, from 256 to 4096.
	 */
	[[nodiscard]] auto scaledShadowResolution(uint32_t iResolution) const -> uint32_t;

	/**
	 * @brief
	 *  Screen size a mesh is judged at to pick its level of detail, after the bias.
	 * @param[in] iScreenSize Fraction of the screen height the mesh covers.
	 * @return The size to give `MeshResource::selectLod`.
	 */
	[[nodiscard]] auto biasedScreenSize(float iScreenSize) const -> float;
};

}// namespace owl::renderer
