/**
 * @file AntiAliasing.h
 * @author Silmaen
 * @date 14/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "Camera.h"
#include "core/Core.h"
#include "gpu/Texture.h"
#include "math/vectors.h"

namespace owl::renderer {
class Renderer;

/**
 * @brief
 *  Post-process anti-aliasing (FXAA): smooths the edges of the encoded world image, pixel for pixel, before the
 *  overlays and the HUD.
 */
class OWL_API AntiAliasing final {
public:
	/**
	 * @brief
	 *  Create the pass of an engine renderer, not initialised yet (`init`).
	 * @param[in,out] ioRenderer The engine renderer holding this one.
	 */
	explicit AntiAliasing(Renderer& ioRenderer);

	~AntiAliasing();

	/**
	 * @brief
	 *  Copy constructor (deleted).
	 */
	AntiAliasing(const AntiAliasing&) = delete;

	/**
	 * @brief
	 *  Move constructor (deleted).
	 */
	AntiAliasing(AntiAliasing&&) = delete;

	/**
	 * @brief
	 *  Copy assignment (deleted).
	 * @return This pass.
	 */
	auto operator=(const AntiAliasing&) -> AntiAliasing& = delete;

	/**
	 * @brief
	 *  Move assignment (deleted).
	 * @return This pass.
	 */
	auto operator=(AntiAliasing&&) -> AntiAliasing& = delete;

	/**
	 * @brief
	 *  Create the draw and the uniform block.
	 */
	void init();

	/**
	 * @brief
	 *  Release the draw and the uniform block.
	 */
	void shutdown();

	/**
	 * @brief
	 *  Draw the smoothed image into the bound target, pixel for pixel.
	 * @param[in] iDisplay The display-encoded image, of the size of the target.
	 * @param[in] iSettings The post-process settings of the camera (edge threshold, subpixel smoothing).
	 * @param[in] iFrameSize Size of the frame in pixels.
	 */
	void draw(const shared<gpu::Texture2D>& iDisplay, const PostProcessSettings& iSettings,
			  const math::vec2ui& iFrameSize);

private:
	/// State of the pass.
	struct Data;
	/// The engine renderer holding this one.
	Renderer& m_renderer;
	/// The state (GPU resources).
	uniq<Data> mp_data;
};

}// namespace owl::renderer
