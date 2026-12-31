/**
 * @file RenderAPI.h
 * @author Silmaen
 * @date 07/01/2024
 * Copyright (c) 2024 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "renderer/gpu/RenderAPI.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

/**
 * @brief
 *  Vulkan 1.4-backed implementations of the renderer abstractions.
 *
 * Each class derives from the matching `owl::renderer::gpu::*` base.
 * Internal helpers (instance / device / swapchain handlers, descriptor
 * sets, physical-device capability queries) live in
 * `owl::renderer::gpu::vulkan::internal`. Selected via
 * `RenderCommand::create(RenderAPI::Type::Vulkan)`.
 */
namespace owl::renderer::gpu::vulkan {
/**
 * @brief
 *  Specialized class to manage Vulkan rendering API.
 */
class OWL_API RenderAPI final : public renderer::gpu::RenderAPI {
public:
	/**
	 * @brief
	 *  Default constructor.
	 */
	RenderAPI() : renderer::gpu::RenderAPI(Type::Vulkan) {}

	RenderAPI(const RenderAPI&) = delete;

	RenderAPI(RenderAPI&&) = delete;

	auto operator=(const RenderAPI&) -> RenderAPI& = delete;

	auto operator=(RenderAPI&&) -> RenderAPI& = delete;

	~RenderAPI() override;

	/**
	 * @brief
	 *  Initialize the renderer.
	 */
	void init() override;

	/**
	 * @brief
	 *  Define the view port for this API.
	 * @param[in] iX Starting X coordinate.
	 * @param[in] iY Starting Y coordinate.
	 * @param[in] iWidth Viewport's width.
	 * @param[in] iHeight Viewport Height.
	 */
	void setViewport(uint32_t iX, uint32_t iY, uint32_t iWidth, uint32_t iHeight) override;

	/**
	 * @brief
	 *  Restrict the drawing to a rectangle of the target (dynamic scissor of the open render pass).
	 * @param[in] iPosition Top-left corner of the rectangle, in pixels (Y-down).
	 * @param[in] iSize Size of the rectangle in pixels.
	 * @param[in] iTargetHeight Height of the target in pixels (unused, the origin is the top-left).
	 */
	void setScissor(const math::vec2ui& iPosition, const math::vec2ui& iSize, uint32_t iTargetHeight) override;

	/**
	 * @brief
	 *  Draw on the whole target again.
	 */
	void clearScissor() override;

	/**
	 * @brief
	 *  Define the background colour.
	 * @param[in] iColor The background colour.
	 */
	void setClearColor(const math::vec4& iColor) override;

	/**
	 * @brief
	 *  Clear the screen.
	 */
	void clear() override;

	/**
	 * @brief
	 *  Binding the draw of vertex array.
	 * @param[in] iData Draw data to render.
	 * @param[in] iIndexCount Number of vertex to draw (=0 all).
	 */
	void drawData(const shared<DrawData>& iData, uint32_t iIndexCount) override;

	/**
	 * @brief
	 *  Issue an instanced draw via `vkCmdDrawIndexed` with instanceCount > 1.
	 * @param[in] iData Draw data initialised via `initInstanced`.
	 * @param[in] iIndexCount Indices per instance.
	 * @param[in] iInstanceCount Number of instances.
	 */
	void drawDataInstanced(const shared<DrawData>& iData, uint32_t iIndexCount, uint32_t iInstanceCount) override;

	/**
	 * @brief
	 *  Get the maximum number of texture slots.
	 * @return Number of texture slots.
	 */
	[[nodiscard]] auto getMaxTextureSlots() const -> uint32_t override { return 16; }

	/**
	 * @brief
	 *  Tell whether textures of a pixel format can be sampled: BC7 and ASTC follow the device features.
	 * @param[in] iFormat The pixel format.
	 * @return True when the device samples it.
	 */
	[[nodiscard]] auto supportsFormat(ImageFormat iFormat) const -> bool override;

	/**
	 * @brief
	 *  Set the sampled textures of the active renderer block (slot `i` = `iTextures[i]`); the descriptor set of the
	 *  next draw is rewritten only when the list changed.
	 * @param[in] iTextures Textures in slot order.
	 */
	void bindTextures(std::span<const shared<Texture2D>> iTextures) override;

	/**
	 * @brief
	 *  Set the sampled 2D textures and cubes of the active renderer block (its `CombinedImageSamplerCube` array).
	 * @param[in] iTextures 2D textures in slot order.
	 * @param[in] iCubes Cubes in slot order.
	 */
	void bindTextures(std::span<const shared<Texture2D>> iTextures,
					  std::span<const shared<TextureCube>> iCubes) override;

	/**
	 * @brief
	 *  Reset value for the frame to render.
	 */
	void beginFrame() override;

	/**
	 * @brief
	 *  Ends draw call for the current frame.
	 */
	void endFrame() override;


	/**
	 * @brief
	 *  `vkCmdPipelineBarrier` fencing compute-stage SSBO writes for the next
	 *  draw call (vertex-attribute pulls, vertex/fragment SSBO/UBO reads,
	 *  indirect commands).
	 */
	void storageBufferMemoryBarrier() override;

	/**
	 * @brief
	 *  `vkCmdDrawIndexedIndirectCount` consuming the compute-culling
	 *  draw-command SSBO + counter SSBO.
	 */
	void drawIndexedIndirect(const shared<DrawData>& iData, const shared<renderer::gpu::StorageBuffer>& iCommandBuffer,
							 const shared<renderer::gpu::StorageBuffer>& iCountBuffer, uint32_t iMaxDrawCount) override;

	/**
	 * @brief
	 *  Indexed indirect draw of one command of an SSBO.
	 * @param[in] iData Draw data with bound vertex / index buffers.
	 * @param[in] iCommandBuffer SSBO of the commands.
	 * @param[in] iCommandIndex Index of the command in the buffer.
	 */
	void drawIndexedIndirectAt(const shared<DrawData>& iData,
							   const shared<renderer::gpu::StorageBuffer>& iCommandBuffer,
							   uint32_t iCommandIndex) override;

	/**
	 * @brief
	 *  Check whether the graphics queue can write timestamps.
	 * @return True when GPU frame timings are available.
	 */
	[[nodiscard]] auto hasGpuTimestamps() const -> bool override;

	/**
	 * @brief
	 *  Start or stop the `vkCmdWriteTimestamp` queries around every submitted command buffer.
	 * @param[in] iEnabled True to time the next frames.
	 */
	void setGpuTimestampsEnabled(bool iEnabled) override;

	/**
	 * @brief
	 *  Get the number of the frame being recorded.
	 * @return The frame number, 0 when timing is off.
	 */
	[[nodiscard]] auto getGpuFrameId() const -> uint64_t override;

	/**
	 * @brief
	 *  Hand over the GPU timings read back since the last call.
	 * @return The completed timings, oldest first.
	 */
	auto popGpuFrameTimings() -> std::vector<GpuFrameTiming> override;

	/**
	 * @brief
	 *  Get the GPU timing of the last frame read back.
	 * @return The timing, none before the first one.
	 */
	[[nodiscard]] auto getLastGpuFrameTiming() const -> std::optional<GpuFrameTiming> override;

	/**
	 * @brief
	 *  Create the next pipelines on the workers of a scheduler, their draws skipped until they are ready.
	 * @param[in] iScheduler The scheduler, null to create them at once.
	 */
	void setPipelineScheduler(core::task::Scheduler* iScheduler) override;

	/**
	 * @brief
	 *  Count the pipelines the workers have not created yet.
	 * @return The number of pipelines.
	 */
	[[nodiscard]] auto getPendingPipelineCount() const -> size_t override;

	/**
	 * @brief
	 *  Get the submission and drain counters.
	 * @return The counters since start-up.
	 */
	[[nodiscard]] auto getRenderCounters() const -> RenderCounters override;

	/**
	 * @brief
	 *  Select the present mode of the next swap chain creation.
	 * @param[in] iEnabled True for FIFO (MAILBOX with the low-latency present), false for IMMEDIATE when available.
	 */
	void setVSync(bool iEnabled) override;

	/**
	 * @brief
	 *  Ask for a present mode of the swap chain.
	 * @param[in] iMode The mode.
	 */
	void setPresentModePreference(PresentMode iMode) override;

	/**
	 * @brief
	 *  Set the anisotropic filtering of the filtered textures, their samplers made again when it changes.
	 * @param[in] iSamples 1 (off), 2, 4, 8 or 16.
	 */
	void setSamplerAnisotropy(uint32_t iSamples) override;

	/**
	 * @brief
	 *  Prefer MAILBOX over FIFO at the next swap chain creation when vertical synchronisation is on.
	 * @param[in] iEnabled True to prefer MAILBOX.
	 */
	void setLowLatencyPresent(bool iEnabled) override;

	/**
	 * @brief
	 *  Name the present mode the swap chain uses.
	 * @return `immediate`, `mailbox`, `fifo` or `fifo-relaxed`.
	 */
	[[nodiscard]] auto getPresentMode() const -> std::string override;

	/**
	 * @brief
	 *  Get the name of the physical device.
	 * @return The device name.
	 */
	[[nodiscard]] auto getDeviceName() const -> std::string override;
};
}// namespace owl::renderer::gpu::vulkan
