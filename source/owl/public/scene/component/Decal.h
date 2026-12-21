/**
 * @file Decal.h
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "core/Serializer.h"
#include "math/vectors.h"
#include "renderer/gpu/Texture.h"

namespace owl::scene::component {

/**
 * @brief
 *  An image projected onto the 3D scene: a bullet hole, a scorch mark, a puddle, a road marking, a blob shadow.
 *
 * The entity transform is the projection box, a unit cube scaled by the entity: the image goes along the -Z axis of
 * the entity (upright when seen from +Z) onto whatever the depth of the scene holds inside the box, whatever mesh or
 * voxel it is. The decal is drawn by the 3D layer of the renderer stack its `RendererTag` names (the first one without
 * tag), after the meshes of that layer, so it lies under the particles and the layers after it.
 */
struct OWL_API Decal {
	/// Whether the decal is drawn.
	bool enabled = true;
	/// The image projected; none draws the tint alone.
	shared<renderer::gpu::Texture2D> texture;
	/// Tint multiplying the image, sRGB as authored; its alpha scales the whole decal.
	math::vec4 tint{1.f, 1.f, 1.f, 1.f};
	/// Fraction of the box depth the decal fades over towards its front and back faces, from 0 (hard) to 1.
	float depthFade = 0.2f;
	/// Fade on the surfaces turned away from the projection axis: 0 paints them, 1 fades them out at a right angle.
	float angleFade = 0.f;

	/**
	 * @brief
	 *  Get the display name for this component.
	 * @return The display name.
	 */
	static auto name() -> const char* { return "Decal"; }

	/**
	 * @brief
	 *  Get the YAML key for this component.
	 * @return The YAML key.
	 */
	static auto key() -> const char* { return "Decal"; }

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
