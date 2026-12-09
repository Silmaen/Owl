/**
 * @file RenderPass.h
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

namespace owl::renderer::gpu {

class RenderDevice;

/**
 * @brief
 *  Make sure the render pass of the bound framebuffer is open before recording draws (Vulkan; the other graphics
 *  APIs draw without one). It stays open, so the next draws on the same framebuffer do not store and reload every
 *  attachment; a framebuffer change, a transfer, a compute dispatch, a read-back, a draw after the overlay subpass or
 *  the end of the frame closes it.
 * @param[in] iDevice The device recording the draws.
 */
void beginRenderPass(const RenderDevice& iDevice);

/**
 * @brief
 *  Record the next draws in the next subpass of the open render pass (Vulkan: the ImGui subpass of the swapchain).
 * @param[in] iDevice The device recording the draws.
 */
void nextSubpass(const RenderDevice& iDevice);

}// namespace owl::renderer::gpu
