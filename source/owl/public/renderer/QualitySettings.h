/**
 * @file QualitySettings.h
 * @author Silmaen
 * @date 20/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "core/Macros.h"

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
 * Every field is applied: `shadowScale`, `maxCascades`, `lodBias`, `particleScale`, `renderScale` (the 3D layers of
 * the stack are drawn at that fraction of the frame, then filtered up), `msaaSamples` (above 1, the 3D layers are
 * drawn multisampled, then resolved into the scene colour; ignored when the render scale is below 1) and
 * `textureScale` (the images of the meshes loaded afterwards skip their top mip levels), `volumeSteps` (the march
 * of the volumes), `cloudScale` (the size the volumetric planet clouds are marched at), `anisotropy` (the
 * anisotropic filtering of the filtered textures, Vulkan) `shadowCacheFrames` (the frames a far shadow cascade
 * or a still local light keeps its map, `ShadowCachePolicy`), `farBodyPixels` and `bodyMemoryMb` (the residency of
 * the far bodies, `ResidencyPolicy`), `liquidDetail` (what the liquids of the planets show, reflect and light).
 */
struct OWL_API QualitySettings {
	/// Fraction of the frame size the 3D layers are drawn at, from 0.25 to 1; they are filtered up to the frame.
	float renderScale = 1.f;
	/// Factor of the shadow map size of every light, from 0.25 to 2; the result stays within 256 and 4096 texels.
	float shadowScale = 1.f;
	/// Most shadow cascades of a directional light, from 1 to 4.
	uint32_t maxCascades = 4;
	/// Levels of detail bias: each unit halves the screen size a mesh is judged at (coarser), a negative one refines.
	float lodBias = 0.f;
	/// Samples per pixel of the 3D layers, 1, 2, 4 or 8 (1 draws them without multisampling).
	uint32_t msaaSamples = 1;
	/// Factor of the emission rate and the bursts of every particle emitter, from 0 to 2.
	float particleScale = 1.f;
	/// Fraction of the size the images of meshes load at, from 0.25 to 1 (rounded to whole mip levels skipped).
	float textureScale = 1.f;
	/// Steps of the march of a pixel through a volume of participating medium, from 8 to 256.
	uint32_t volumeSteps = 48;
	/// Fraction of the frame size the volumetric planet clouds are marched at, from 0.25 to 1; filtered up to the frame.
	float cloudScale = 0.5f;
	/// Most anisotropic filtering samples of the filtered textures, 1 (off), 2, 4, 8 or 16, within what the GPU allows.
	uint32_t anisotropy = 16;
	/// Fraction of the screen height below which an assembly is an impostor, 0 (never) to 1, judged after `lodBias`.
	float impostorScreenSize = 0.05f;
	/// Temporal anti-aliasing of the main view in Play, an upscaler with a render scale below 1; off in every preset.
	bool temporalAntiAliasing = false;
	/// Render scale of the main view in Play held to `targetFrameMs`, in place of `renderScale` (GPU timestamps needed).
	bool dynamicResolution = false;
	/// GPU frame time the dynamic resolution holds, in milliseconds, from 4 to 100.
	float targetFrameMs = 16.667f;
	/// Frames a far shadow cascade or the map of a still local light is kept, from 1 (drawn every frame) to 30.
	uint32_t shadowCacheFrames = 1;
	/// Size on screen, in pixels, under which a body far from every view gives back its maps (0 keeps them all).
	float farBodyPixels = 0.f;
	/// Megabytes the maps of the bodies of a scene may hold, the least recently seen released first (0: no budget).
	uint32_t bodyMemoryMb = 0;
	/// Detail of the planet liquids, 0 to 3: opaque, then see-through and lighting the banks, reflecting the scene, finer.
	uint32_t liquidDetail = 2;

	OWL_DIAG_PUSH
	OWL_DIAG_DISABLE_CLANG("-Wfloat-equal")
	/**
	 * @brief
	 *  Compare two settings.
	 * @param[in] iOther The other settings.
	 * @return True when every field is equal.
	 */
	[[nodiscard]] auto operator==(const QualitySettings& iOther) const -> bool = default;
	OWL_DIAG_POP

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
	 *  The values of a preset with those no preset sets (the temporal anti-aliasing, the dynamic resolution and its
	 *  target) taken from other settings.
	 * @param[in] iPreset The settings of the preset.
	 * @param[in] iKept The settings whose values outside the presets are kept.
	 * @return The merged settings.
	 */
	[[nodiscard]] static auto withPresetValues(const QualitySettings& iPreset, const QualitySettings& iKept)
			-> QualitySettings;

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
	 *  Most glowing stretches of liquid lighting the scene around the eye.
	 * @return The count for `liquidDetail`: 0, 4, 8 or 16.
	 */
	[[nodiscard]] auto getLiquidLightCount() const -> uint32_t;

	/**
	 * @brief
	 *  Steps of the ray looking for what a liquid reflects of the scene.
	 * @return The count for `liquidDetail`: 0 (the sky only) under 2, then 24 or 48.
	 */
	[[nodiscard]] auto getLiquidReflectionSteps() const -> uint32_t;

	/**
	 * @brief
	 *  Number of top mip levels the images of meshes skip when they load.
	 * @return `round(-log2(textureScale))`: 0 for 1, 1 for 0.5, 2 for 0.25.
	 */
	[[nodiscard]] auto textureSkipLevels() const -> uint32_t;

	/**
	 * @brief
	 *  Screen size a mesh is judged at to pick its level of detail, after the bias.
	 * @param[in] iScreenSize Fraction of the screen height the mesh covers.
	 * @return The size to give `MeshResource::selectLod`.
	 */
	[[nodiscard]] auto biasedScreenSize(float iScreenSize) const -> float;
};

}// namespace owl::renderer
