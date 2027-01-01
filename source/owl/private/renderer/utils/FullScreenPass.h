/**
 * @file FullScreenPass.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include "core/Core.h"
#include "renderer/gpu/PipelineState.h"

#include <string>

namespace owl::renderer::gpu {
class DrawData;
class RenderDevice;
}// namespace owl::renderer::gpu

namespace owl::renderer::utils {

/**
 * @brief
 *  Create the draw of a full-screen pass: two triangles over the NDC square, read from the `i_Position` attribute.
 * @param[in] iDevice Device the draw is created for.
 * @param[in] iRenderer Name of the shader's related renderer, as given to `DrawData::init`.
 * @param[in] iShader Name of the shader drawn over the screen.
 * @param[in] iState Fixed-function state of the draw.
 * @return The initialised draw with its corners uploaded, to be drawn with six indices.
 */
auto createFullScreenDraw(const gpu::RenderDevice& iDevice, const std::string& iRenderer, const std::string& iShader,
						  const gpu::PipelineState& iState) -> shared<gpu::DrawData>;

}// namespace owl::renderer::utils
