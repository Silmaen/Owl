/**
 * @file AppTexture.h
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "app/Application.h"
#include "renderer/Renderer.h"
#include "renderer/gpu/Texture.h"

#include <string>

namespace owl::scene {

/**
 * @brief
 *  A texture read by a YAML reader that holds no engine context (widget boxes, particle looks, HUD themes, animation
 *  clips), resolved through the renderer of the running application.
 * @param[in] iReference The serialized texture reference.
 * @return The texture, null without an application or for an empty reference.
 */
inline auto loadApplicationTexture(const std::string& iReference) -> shared<renderer::gpu::Texture2D> {
	if (iReference.empty() || !app::Application::instanced())
		return nullptr;
	return renderer::gpu::Texture2D::createFromSerializedForDeserialize(app::Application::get().getRenderer(),
																		iReference);
}

}// namespace owl::scene
