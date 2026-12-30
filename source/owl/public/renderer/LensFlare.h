/**
 * @file LensFlare.h
 * @author Silmaen
 * @date 29/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once
#include "Camera.h"
#include "RenderGraph.h"
#include "core/Core.h"
#include "math/matrices.h"
#include "math/vectors.h"

#include <cstdint>
#include <span>

namespace owl::renderer {
class Renderer;


/**
 * @brief
 *  A light that flares: a point in the world, or a direction for the sun.
 */
struct OWL_API LensFlareSource {
	/// World position of the light, or the direction towards it when `directional`.
	math::vec3 position{0.f, 0.f, 0.f};
	/// Whether the light is at infinity (a directional light, the sun).
	bool directional = false;
	/// Colour of its flare, linear and pre-exposed.
	math::vec3 color{0.f, 0.f, 0.f};
	/// Apparent radius of the light seen from the camera, in radians: its flare fades as something crosses that disc.
	float angularRadius = 0.f;
	/// What tells the light from the others from frame to frame (its entity), 0 for a flare that never eases.
	uint64_t id = 0;
};

/**
 * @brief
 *  Lens flares of the bright lights and the sun, as a post-process of the linear scene colour.
 *
 * The flare pass copies the scene colour into a target of its own (the entity ids of the scene colour stay untouched),
 * then adds for each source a glow with streaks, a halo around the centre of the frame and ghosts along the line from
 * the source through the centre. A pass of one texel per source first measures on the GPU the share of its disc the
 * depth of the frame lets through, eased over about a tenth of a second: a light hidden behind a wall does not flare,
 * one half hidden flares half, and a craft crossing the sun dims its glare without a blink.
 */
class OWL_API LensFlare final {
public:
	/**
	 * @brief
	 *  Create the renderer of an engine renderer, not initialised yet (`init`).
	 * @param[in,out] ioRenderer The engine renderer holding this one.
	 */
	explicit LensFlare(Renderer& ioRenderer);

	~LensFlare();

	/**
	 * @brief
	 *  Copy constructor (deleted).
	 */
	LensFlare(const LensFlare&) = delete;

	/**
	 * @brief
	 *  Move constructor (deleted).
	 */
	LensFlare(LensFlare&&) = delete;

	/**
	 * @brief
	 *  Copy assignment (deleted).
	 * @return This object.
	 */
	auto operator=(const LensFlare&) -> LensFlare& = delete;

	/**
	 * @brief
	 *  Move assignment (deleted).
	 * @return This object.
	 */
	auto operator=(LensFlare&&) -> LensFlare& = delete;

	/// Most sources flaring in a frame (the brightest are kept).
	static constexpr uint32_t g_maxSources = 8;
	/// Most ghosts per source.
	static constexpr uint32_t g_maxGhosts = 8;
	/// Largest brightness of a flare, so a sun at full exposure stays a flare and not a white frame.
	static constexpr float g_maxBrightness = 16.f;
	/// Time constant of the easing of a flare, in seconds (86 % of the way in twice that).
	static constexpr float g_easeSeconds = 0.05f;

	/**
	 * @brief
	 *  Create the draws and the uniform block.
	 */
	void init();

	/**
	 * @brief
	 *  Release the draws and the uniform block.
	 */
	void shutdown();

	/**
	 * @brief
	 *  Add the lens flares of a camera to a frame graph.
	 * @param[in,out] ioGraph The graph.
	 * @param[in] iColor The linear scene colour.
	 * @param[in] iDepth The depth of the frame (reversed-Z, 0 where empty).
	 * @param[in] iSettings The post-process settings of the camera (`lensFlare*`).
	 * @param[in] iViewProjection The view-projection of the camera.
	 * @param[in] iSources The flaring lights, at most `g_maxSources` are kept.
	 * @param[in] iFrameSize Size of the frame in pixels.
	 * @param[in] iSeconds Seconds since the flares of this view were last drawn; 0 shows them without easing.
	 * @return The colour with the flares, invalid when nothing flares (keep `iColor`).
	 */
	[[nodiscard]] auto recordLensFlares(RenderGraph& ioGraph, RenderGraph::Resource iColor,
										RenderGraph::Resource iDepth, const PostProcessSettings& iSettings,
										const math::mat4& iViewProjection, std::span<const LensFlareSource> iSources,
										const math::vec2ui& iFrameSize, float iSeconds = 0.f) -> RenderGraph::Resource;

	/**
	 * @brief
	 *  Share of the way a flare goes in a frame toward what the depth lets through.
	 * @param[in] iSeconds Seconds since the frame before.
	 * @return From 0 to 1, 1 without a duration.
	 */
	[[nodiscard]] static auto getEaseShare(float iSeconds) -> float;

	/**
	 * @brief
	 *  Position of a ghost along the line from the centre of the frame (0) to the source (1).
	 * @param[in] iGhost Index of the ghost.
	 * @param[in] iSpacing Distance between two ghosts, as a fraction of that line.
	 * @return The position, negative beyond the centre.
	 */
	[[nodiscard]] static auto ghostOffset(uint32_t iGhost, float iSpacing) -> float;

	/**
	 * @brief
	 *  Brightness of the flare of a light seen from a point: the pre-exposed illuminance it gives there (inverse square
	 *  for a point light), times its flare strength, clamped to `g_maxBrightness`.
	 * @param[in] iIntensity Luminous intensity in candela (or illuminance in lux when `iDistance` is 0, a sun).
	 * @param[in] iDistance Distance to the light, 0 for a directional light.
	 * @param[in] iExposure The exposure of the camera.
	 * @param[in] iStrength The flare strength of the light.
	 * @return The brightness.
	 */
	[[nodiscard]] auto brightnessOf(float iIntensity, float iDistance, float iExposure, float iStrength) -> float;

private:
	/// State of the renderer.
	struct Data;
	/// The engine renderer holding this one.
	Renderer& m_renderer;
	/// The state (GPU resources, batches).
	uniq<Data> mp_data;
};

}// namespace owl::renderer
