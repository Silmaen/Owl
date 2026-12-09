/**
 * @file BackgroundRenderer.h
 * @author Silmaen
 * @date 02/15/26
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "gpu/Texture.h"
#include "math/matrices.h"
#include "math/matrixCreation.h"

namespace owl::renderer {
class Renderer;

/**
 * @brief
 *  Static renderer for drawing fullscreen background / skybox.
 *
 * Background rendering is deferred: drawBackground() stores pending data,
 * and the actual GPU drawing happens during Renderer2D::flush() to share
 * the same render pass (critical for Vulkan's DONT_CARE loadOp).
 */
class OWL_API BackgroundRenderer {
public:
	/**
	 * @brief
	 *  Create the renderer of an engine renderer, not initialised yet (`init`).
	 * @param[in,out] ioRenderer The engine renderer holding this one.
	 */
	explicit BackgroundRenderer(Renderer& ioRenderer);

	BackgroundRenderer(const BackgroundRenderer&) = delete;

	BackgroundRenderer(BackgroundRenderer&&) = delete;

	auto operator=(const BackgroundRenderer&) -> BackgroundRenderer& = delete;

	auto operator=(BackgroundRenderer&&) -> BackgroundRenderer& = delete;

	~BackgroundRenderer();

	/**
	 * @brief
	 *  Initialize the background renderer.
	 */
	void init();

	/**
	 * @brief
	 *  Terminate the background renderer.
	 */
	void shutdown();

	/**
	 * @brief
	 *  Data needed to draw the background.
	 */
	struct BackgroundData {
		/// 0=SolidColor, 1=Gradient, 2=Texture, 3=Skybox.
		int mode = 0;
		/// Main colour / bottom colour for gradient.
		math::vec4 color{0.2f, 0.3f, 0.8f, 1.0f};
		/// Top colour for gradient.
		math::vec4 topColor{0.8f, 0.9f, 1.0f, 1.0f};
		/// Inverse of the camera view rotation matrix (for skybox).
		math::mat4 inverseViewRotation = math::identity<float, 4>();
		/// Texture (background or equirectangular for skybox).
		shared<gpu::Texture2D> texture = nullptr;
	};

	/**
	 * @brief
	 *  Store background data for deferred rendering.
	 * @param[in] iData The background data.
	 */
	void drawBackground(const BackgroundData& iData);

	/**
	 * @brief
	 *  Check if there is pending background data to draw.
	 * @return True if drawBackground() was called this frame.
	 */
	auto hasPending() -> bool;

	/**
	 * @brief
	 *  Get the pending background texture (for registering in Renderer2D's texture slots).
	 * @return The texture, or nullptr if not applicable.
	 */
	auto getPendingTexture() -> shared<gpu::Texture2D>;

	/**
	 * @brief
	 *  Flush pending background draw commands within an active batch.
	 * @param[in] iTexIndex The texture slot index assigned by Renderer2D.
	 *
	 * Must be called inside the render pass of `Renderer2D::flush`.
	 * Clears pending state after drawing.
	 */
	void flushPending(float iTexIndex);

private:
	/// State of the renderer.
	struct Data;
	/// The engine renderer holding this one.
	Renderer& m_renderer;
	/// The state (GPU resources, batches).
	uniq<Data> mp_data;
};

}// namespace owl::renderer
