/**
 * @file ImGuiBackend.h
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
 *  Bring up the ImGui renderer backend of the active graphics API (after the ImGui context and the platform backend).
 * @param[in,out] ioDevice The device drawing the editor.
 */
void initImGuiBackend(RenderDevice& ioDevice);

/**
 * @brief
 *  Shut the ImGui renderer backend of the active graphics API down, once the GPU is idle.
 * @param[in,out] ioDevice The device drawing the editor.
 */
void shutdownImGuiBackend(RenderDevice& ioDevice);

/**
 * @brief
 *  Start an ImGui frame on the renderer backend.
 * @param[in] iDevice The device drawing the editor.
 * @return False when the active graphics API draws no ImGui (Null): the caller then fakes the font atlas.
 */
auto newImGuiFrame(const RenderDevice& iDevice) -> bool;

/**
 * @brief
 *  Draw the ImGui draw data of the frame (`ImGui::Render` done) on the active graphics API.
 * @param[in,out] ioDevice The device drawing the editor.
 */
void renderImGui(RenderDevice& ioDevice);

}// namespace owl::renderer::gpu
