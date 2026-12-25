/**
 * @file Volume.h
 * @author Silmaen
 * @date 23/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "core/Serializer.h"
#include "math/matrices.h"
#include "math/vectors.h"
#include "renderer/VolumePass.h"
#include "renderer/gpu/Texture.h"

#include <cstdint>

namespace owl::scene::component {

/**
 * @brief
 *  Runtime state of a volume: the drift of its noise and its smoke grid; a copy of the component starts without them.
 */
struct OWL_API VolumeRuntime {
	/// Offset the noise drifted by with the wind, in world units.
	math::vec3 drift{0.f, 0.f, 0.f};
	/// The density grid of a `Grid` volume, created on its first use.
	shared<renderer::VolumeGrid> grid;
	VolumeRuntime() = default;
	~VolumeRuntime() = default;
	/**
	 * @brief
	 *  Copy constructor: the copy starts still and empty.
	 */
	VolumeRuntime(const VolumeRuntime& /*iOther*/) {}
	VolumeRuntime(VolumeRuntime&&) = default;
	/**
	 * @brief
	 *  Copy assignment: the drift and the grid are dropped.
	 * @param[in] iOther The runtime copied (nothing is taken).
	 * @return This runtime.
	 */
	auto operator=(const VolumeRuntime& iOther) -> VolumeRuntime& {
		if (this != &iOther) {
			drift = {0.f, 0.f, 0.f};
			grid.reset();
		}
		return *this;
	}
	auto operator=(VolumeRuntime&&) -> VolumeRuntime& = default;
};

/**
 * @brief
 *  A box or a sphere of participating medium: fog, a cloud, smoke, dust.
 *
 * The shape is the unit cube or the sphere of diameter one of the entity, scaled by its transform. Its density comes
 * from a noise drifting with the wind (`Atmosphere`), a 3D texture or a grid of smoke written at run time
 * (`inject`, Lua `entity.volume_inject`, emitters whose `ParticleEmitter::smokeVolume` names it), carried by the wind
 * and dissipated over `dissipation` seconds. The volume pass ray marches it after the opaque world of the 3D layer
 * its `RendererTag` names, lit by the sun with its own shadow and by the sky, before the blended meshes and the
 * particles.
 */
struct OWL_API Volume {
	/// Whether the volume is drawn.
	bool enabled = true;
	/// The medium and the density.
	renderer::VolumeLook look;
	/// The 3D texture of a `Texture` volume, slices side by side (`VolumeLook::textureSlices`).
	shared<renderer::gpu::Texture2D> texture;
	/// Share of the wind the noise and the smoke drift with: 0 holds them still.
	float windDrift = 1.f;
	/// Cells of the smoke grid along each axis.
	uint32_t gridResolution = 32;
	/// Seconds for the smoke of the grid to fade by half; 0 keeps it.
	float dissipation = 60.f;
	/// Whether the volume darkens the sun on the meshes and the terrain under it.
	bool castShadows = false;
	/// Runtime: drift and grid.
	VolumeRuntime m_runtime;

	/**
	 * @brief
	 *  Add a puff of smoke to the grid of a `Grid` volume (created on the first puff).
	 * @param[in] iLocal Centre of the puff in the unit space of the shape (from -0.5 to 0.5 inside).
	 * @param[in] iRadius Radius of the puff in the unit space of the shape.
	 * @param[in] iAmount Density added at the centre.
	 */
	void inject(const math::vec3& iLocal, float iRadius, float iAmount);

	/**
	 * @brief
	 *  Add a puff of smoke at a world point (`inject` in the unit space of the shape).
	 * @param[in] iWorld World matrix of the entity.
	 * @param[in] iPoint Centre of the puff, in world units.
	 * @param[in] iRadius Radius of the puff, in world units.
	 * @param[in] iAmount Density added at the centre.
	 */
	void injectAt(const math::mat4& iWorld, const math::vec3& iPoint, float iRadius, float iAmount);

	/**
	 * @brief
	 *  Density of the smoke grid at a world point.
	 * @param[in] iWorld World matrix of the entity.
	 * @param[in] iPoint The point, in world units.
	 * @return The density; 0 outside the shape or without a grid.
	 */
	[[nodiscard]] auto getSmokeAt(const math::mat4& iWorld, const math::vec3& iPoint) const -> float;

	/**
	 * @brief
	 *  Advance the volume: the noise drifts with the wind, the smoke is carried by it and fades.
	 * @param[in] iLocalWind The wind in the unit space of the shape (world wind through the inverse transform), per
	 *  second.
	 * @param[in] iWorldWind The wind in world units per second.
	 * @param[in] iSeconds Duration of the step, in seconds.
	 */
	void advance(const math::vec3& iLocalWind, const math::vec3& iWorldWind, float iSeconds);

	/**
	 * @brief
	 *  Get the display name for this component.
	 * @return The display name.
	 */
	static auto name() -> const char* { return "Volume"; }

	/**
	 * @brief
	 *  Get the YAML key for this component.
	 * @return The YAML key.
	 */
	static auto key() -> const char* { return "Volume"; }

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
