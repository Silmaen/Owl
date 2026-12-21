/**
 * @file DecalPass.h
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "gpu/Texture.h"
#include "math/matrices.h"
#include "math/matrixCreation.h"
#include "math/vectors.h"

#include <cstdint>

namespace owl::renderer {
class Renderer;

/**
 * @brief
 *  Projects an image onto the 3D scene through a box: the pixels of the scene depth inside the box take the image,
 *  along the -Z axis of the box.
 */
class OWL_API DecalPass final {
public:
	/**
	 * @brief
	 *  Create the renderer of an engine renderer, not initialised yet (`init`).
	 * @param[in,out] ioRenderer The engine renderer holding this one.
	 */
	explicit DecalPass(Renderer& ioRenderer);

	~DecalPass();

	DecalPass(const DecalPass&) = delete;

	DecalPass(DecalPass&&) = delete;

	auto operator=(const DecalPass&) -> DecalPass& = delete;

	auto operator=(DecalPass&&) -> DecalPass& = delete;

	/**
	 * @brief
	 *  Inputs of one decal.
	 */
	struct Inputs {
		/// Depth of the 3D scene (reversed-Z, `RenderGraph::TargetFormat::Depth`), the size of the frame.
		shared<gpu::Texture2D> sceneDepth;
		/// Image projected, null for the tint alone.
		shared<gpu::Texture2D> image;
		/// Inverse of the device view-projection of the camera that drew the depth.
		math::mat4 inverseViewProjection = math::identity<float, 4>();
		/// World matrix of the decal box (a unit cube, centred): the box is the entity transform.
		math::mat4 model = math::identity<float, 4>();
		/// Tint of the image, sRGB as authored, alpha scaling the whole decal.
		math::vec4 tint{1.f, 1.f, 1.f, 1.f};
		/// Fraction of the box depth the decal fades over towards its front and back faces, from 0 to 1.
		float depthFade = 0.2f;
		/// How much the decal fades on surfaces turned away from its axis, from 0 (never) to 1.
		float angleFade = 0.f;
		/// Size of the frame, in pixels.
		math::vec2ui frameSize{1, 1};
		/// Entity id written for picking.
		int32_t entityId = -1;
	};

	/**
	 * @brief
	 *  Create the draw (after the render API).
	 */
	void init();

	/**
	 * @brief
	 *  Release the draw.
	 */
	void shutdown();

	/**
	 * @brief
	 *  Draw one decal over the bound target (colour alpha blended, entity id), without touching the depth.
	 * @param[in] iInputs The decal.
	 * @return False when the pass is not ready or a texture is missing.
	 */
	auto draw(const Inputs& iInputs) -> bool;

	/**
	 * @brief
	 *  Number of decals drawn since the last reset.
	 * @return The count.
	 */
	[[nodiscard]] auto getDrawCount() const -> uint32_t { return m_drawCount; }

	/**
	 * @brief
	 *  Reset the count of decals drawn.
	 */
	void resetStats() { m_drawCount = 0; }

private:
	/// State of the pass.
	struct Data;
	/// The engine renderer holding this one.
	Renderer& m_renderer;
	/// The state (GPU resources).
	uniq<Data> mp_data;
	/// Decals drawn since the last reset.
	uint32_t m_drawCount = 0;
};

}// namespace owl::renderer
