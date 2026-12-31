/**
 * @file RenderDevice.h
 * @author Silmaen
 * @date 09/12/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "RenderAPI.h"
#include "Shader.h"
#include "core/Core.h"
#include "data/assets/AssetLibrary.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace owl::renderer::gpu {
/**
 * @brief
 *  The graphics device of an engine context: its graphics API back-end and the commands every renderer records on it.
 *
 * Owned by the `renderer::Renderer` of `app::EngineContext`; every GPU resource is created for it.
 */
class OWL_API RenderDevice final {
public:
	RenderDevice(const RenderDevice&) = delete;

	RenderDevice(RenderDevice&&) = delete;

	auto operator=(const RenderDevice&) -> RenderDevice& = delete;

	auto operator=(RenderDevice&&) -> RenderDevice& = delete;

	/**
	 * @brief
	 *  Create the device on a graphics API, not initialised yet (`init`).
	 * @param[in] iType The graphics API.
	 */
	explicit RenderDevice(RenderAPI::Type iType = RenderAPI::Type::Null);

	/// Library of the shaders compiled for the device.
	using ShaderLibrary = data::assets::AssetLibrary<Shader>;

	/**
	 * @brief
	 *  The shaders compiled for the device, by name.
	 * @return The shader library.
	 */
	[[nodiscard]] auto getShaderLibrary() const -> ShaderLibrary& { return *mp_shaderLibrary; }

	~RenderDevice();

	/**
	 * @brief
	 *  Initialize the renderer.
	 */
	void init();

	/**
	 * @brief
	 *  Get the state of the API.
	 * @return API state.
	 */
	[[nodiscard]] auto getState() const -> RenderAPI::State;

	/**
	 * @brief
	 *  Define the view port for this API.
	 * @param[in] iX Starting X coordinate.
	 * @param[in] iY Starting Y coordinate.
	 * @param[in] iWidth Viewport's width.
	 * @param[in] iHeight Viewport Height.
	 */
	void setViewport(const uint32_t iX, const uint32_t iY, const uint32_t iWidth, const uint32_t iHeight) {
		m_renderAPI->setViewport(iX, iY, iWidth, iHeight);
	}

	/**
	 * @brief
	 *  Binding to the definition of background colour.
	 * @param[in] iColor The new background colour.
	 */
	void setClearColor(const math::vec4& iColor) {
		m_clearColor = iColor;
		m_renderAPI->setClearColor(iColor);
	}

	/**
	 * @brief
	 *  The background colour given to the last `setClearColor`.
	 * @return The colour, sRGB.
	 */
	[[nodiscard]] auto getClearColor() const -> const math::vec4& { return m_clearColor; }

	/**
	 * @brief
	 *  Binding to clear screen.
	 */
	void clear() { m_renderAPI->clear(); }

	/**
	 * @brief
	 *  Binding the draw of vertex array.
	 * @param[in] iData Draw data to render.
	 * @param[in] iIndexCount Number of vertex to draw (=0 all).
	 */
	void drawData(const shared<DrawData>& iData, const uint32_t iIndexCount = 0) {
		++m_drawCallCount;
		m_renderAPI->drawData(iData, iIndexCount);
	}

	/**
	 * @brief
	 *  Instanced draw — used by `RendererTilemap` and any future renderer
	 *  that wants `instanceCount > 1`.
	 * @param[in] iData Draw data initialised via `initInstanced`.
	 * @param[in] iIndexCount Indices per instance.
	 * @param[in] iInstanceCount Number of instances to draw.
	 */
	void drawDataInstanced(const shared<DrawData>& iData, const uint32_t iIndexCount, const uint32_t iInstanceCount) {
		++m_drawCallCount;
		m_renderAPI->drawDataInstanced(iData, iIndexCount, iInstanceCount);
	}

	/**
	 * @brief
	 *  Set the sampled textures of the active renderer block (slot `i` = `iTextures[i]`) for its next draws.
	 * @param[in] iTextures Textures in slot order.
	 */
	void bindTextures(const std::span<const shared<Texture2D>> iTextures) {
		if (m_renderAPI)
			m_renderAPI->bindTextures(iTextures);
	}

	/**
	 * @brief
	 *  Set the sampled 2D and cube textures of the active renderer block for its next draws.
	 * @param[in] iTextures 2D textures in slot order.
	 * @param[in] iCubes Cube textures in slot order of the cube array.
	 */
	void bindTextures(const std::span<const shared<Texture2D>> iTextures,
					  const std::span<const shared<TextureCube>> iCubes) {
		if (m_renderAPI)
			m_renderAPI->bindTextures(iTextures, iCubes);
	}

	/**
	 * @brief
	 *  Get why the backend could not start, worded for a player.
	 * @return The reason, empty when the backend started, gave none or does not exist.
	 */
	[[nodiscard]] auto getFailureReason() const -> std::string {
		if (m_renderAPI)
			return m_renderAPI->getFailureReason();
		return {};
	}

	/**
	 * @brief
	 *  Get the actual API type.
	 * @return API Type.
	 */
	[[nodiscard]] auto getApi() const -> RenderAPI::Type {
		if (m_renderAPI)
			return m_renderAPI->getApi();
		return static_cast<RenderAPI::Type>(-1);// NOLINT(clang-analyzer-optin.core.EnumCastOutOfRange)
	}

	/**
	 * @brief
	 *  Get the maximum number of texture slots.
	 * @return Number of texture slots.
	 */
	[[nodiscard]] auto getMaxTextureSlots() const -> uint32_t {
		if (m_renderAPI)
			return m_renderAPI->getMaxTextureSlots();
		return 0;
	}

	/**
	 * @brief
	 *  Tell whether textures of a pixel format can be sampled.
	 * @param[in] iFormat The pixel format.
	 * @return True when the active API samples it; false without API.
	 */
	[[nodiscard]] auto supportsFormat(const ImageFormat iFormat) const -> bool {
		return m_renderAPI && m_renderAPI->supportsFormat(iFormat);
	}

	/**
	 * @brief
	 *  Reset value for the frame to render.
	 */
	void beginFrame() {
		if (m_renderAPI)
			m_renderAPI->beginFrame();
	}


	/**
	 * @brief
	 *  Restrict the next draws to a rectangle of the target, until `clearScissor` (see `RenderAPI::setScissor`).
	 * @param[in] iPosition Top-left corner of the rectangle, in pixels from the top-left of the target (Y-down).
	 * @param[in] iSize Size of the rectangle in pixels.
	 * @param[in] iTargetHeight Height of the target in pixels.
	 */
	void setScissor(const math::vec2ui& iPosition, const math::vec2ui& iSize, const uint32_t iTargetHeight) {
		if (m_renderAPI)
			m_renderAPI->setScissor(iPosition, iSize, iTargetHeight);
	}

	/**
	 * @brief
	 *  Draw on the whole target again.
	 */
	void clearScissor() {
		if (m_renderAPI)
			m_renderAPI->clearScissor();
	}


	/**
	 * @brief
	 *  Ends draw call for the current frame.
	 */
	void endFrame() {
		if (m_renderAPI)
			m_renderAPI->endFrame();
	}


	/**
	 * @brief
	 *  Fence compute SSBO writes for downstream graphics reads. Required
	 *  after any `ComputeShader::dispatch()` whose output is consumed by
	 *  the next draw pass.
	 */
	void storageBufferMemoryBarrier() {
		if (m_renderAPI)
			m_renderAPI->storageBufferMemoryBarrier();
	}

	/**
	 * @brief
	 *  GPU-driven indexed indirect draw. See
	 *  `RenderAPI::drawIndexedIndirect`.
	 * @param[in] iData Draw data with bound vertex / index buffers.
	 * @param[in] iCommandBuffer SSBO of indirect commands.
	 * @param[in] iCountBuffer Single-uint SSBO with the command count.
	 * @param[in] iMaxDrawCount Upper bound on draw count.
	 */
	void drawIndexedIndirect(const shared<DrawData>& iData, const shared<StorageBuffer>& iCommandBuffer,
							 const shared<StorageBuffer>& iCountBuffer, const uint32_t iMaxDrawCount) {
		++m_drawCallCount;
		if (m_renderAPI)
			m_renderAPI->drawIndexedIndirect(iData, iCommandBuffer, iCountBuffer, iMaxDrawCount);
	}

	/**
	 * @brief
	 *  Indexed indirect draw of one command. See `RenderAPI::drawIndexedIndirectAt`.
	 * @param[in] iData Draw data with bound vertex / index buffers.
	 * @param[in] iCommandBuffer SSBO of the commands.
	 * @param[in] iCommandIndex Index of the command in the buffer.
	 */
	void drawIndexedIndirectAt(const shared<DrawData>& iData, const shared<StorageBuffer>& iCommandBuffer,
							   const uint32_t iCommandIndex) {
		++m_drawCallCount;
		if (m_renderAPI)
			m_renderAPI->drawIndexedIndirectAt(iData, iCommandBuffer, iCommandIndex);
	}

	/**
	 * @brief
	 *  Check if the API type require initializations.
	 * @return True if initialization required.
	 */
	[[nodiscard]] auto requireInit() const -> bool {
		if (m_renderAPI)
			return m_renderAPI->requireInit();
		return false;
	}

	/**
	 * @brief
	 *  Check whether the backend can measure GPU time with timestamp queries.
	 * @return True when GPU frame timings are available.
	 */
	[[nodiscard]] auto hasGpuTimestamps() const -> bool {
		if (m_renderAPI)
			return m_renderAPI->hasGpuTimestamps();
		return false;
	}

	/**
	 * @brief
	 *  Start or stop the per-frame GPU timestamp queries.
	 * @param[in] iEnabled True to time the next frames.
	 */
	void setGpuTimestampsEnabled(const bool iEnabled) {
		if (m_renderAPI)
			m_renderAPI->setGpuTimestampsEnabled(iEnabled);
	}

	/**
	 * @brief
	 *  Get the number of the frame being recorded (see `RenderAPI::getGpuFrameId`).
	 * @return The frame number, 0 when timing is off or unsupported.
	 */
	[[nodiscard]] auto getGpuFrameId() const -> uint64_t {
		if (m_renderAPI)
			return m_renderAPI->getGpuFrameId();
		return 0;
	}

	/**
	 * @brief
	 *  Hand over the GPU timings of the frames completed since the last call.
	 * @return The completed timings, oldest first.
	 */
	auto popGpuFrameTimings() -> std::vector<GpuFrameTiming> {
		if (m_renderAPI)
			return m_renderAPI->popGpuFrameTimings();
		return {};
	}

	/**
	 * @brief
	 *  Get the GPU timing of the last completed frame (see `RenderAPI::getLastGpuFrameTiming`).
	 * @return The timing, none before the first one or with timing off.
	 */
	[[nodiscard]] auto getLastGpuFrameTiming() const -> std::optional<GpuFrameTiming> {
		if (m_renderAPI)
			return m_renderAPI->getLastGpuFrameTiming();
		return std::nullopt;
	}

	/**
	 * @brief
	 *  Get the cumulative render counters (draw calls, submissions, queue and device drains).
	 * @return The counters since start-up.
	 */
	auto getRenderCounters() -> RenderCounters {
		RenderCounters counters;
		if (m_renderAPI)
			counters = m_renderAPI->getRenderCounters();
		counters.drawCalls = m_drawCallCount;
		return counters;
	}

	/**
	 * @brief
	 *  Create the next pipelines on workers (see `RenderAPI::setPipelineScheduler`).
	 * @param[in] iScheduler The scheduler, null to create them at once.
	 */
	void setPipelineScheduler(core::task::Scheduler* iScheduler) {
		if (m_renderAPI)
			m_renderAPI->setPipelineScheduler(iScheduler);
	}

	/**
	 * @brief
	 *  Count the pipelines the workers have not created yet.
	 * @return The number of pipelines.
	 */
	[[nodiscard]] auto getPendingPipelineCount() const -> size_t {
		return m_renderAPI ? m_renderAPI->getPendingPipelineCount() : 0;
	}

	/**
	 * @brief
	 *  Record the vertical synchronisation request (see `RenderAPI::setVSync`).
	 * @param[in] iEnabled True to synchronise presentation with the display.
	 */
	void setVSync(const bool iEnabled) {
		if (m_renderAPI)
			m_renderAPI->setVSync(iEnabled);
	}

	/**
	 * @brief
	 *  Record the low-latency present request (see `RenderAPI::setLowLatencyPresent`).
	 * @param[in] iEnabled True to prefer MAILBOX over FIFO.
	 */
	void setLowLatencyPresent(const bool iEnabled) {
		if (m_renderAPI)
			m_renderAPI->setLowLatencyPresent(iEnabled);
	}

	/**
	 * @brief
	 *  Ask for a present mode of the swap chain (see `RenderAPI::setPresentModePreference`).
	 * @param[in] iMode The mode.
	 */
	void setPresentModePreference(const PresentMode iMode) {
		if (m_renderAPI)
			m_renderAPI->setPresentModePreference(iMode);
	}

	/**
	 * @brief
	 *  Set the anisotropic filtering of the filtered textures (see `RenderAPI::setSamplerAnisotropy`).
	 * @param[in] iSamples 1 (off), 2, 4, 8 or 16.
	 */
	void setSamplerAnisotropy(const uint32_t iSamples) {
		if (m_renderAPI)
			m_renderAPI->setSamplerAnisotropy(iSamples);
	}

	/**
	 * @brief
	 *  Describe how frames are presented.
	 * @return The present mode name.
	 */
	[[nodiscard]] auto getPresentMode() const -> std::string {
		if (m_renderAPI)
			return m_renderAPI->getPresentMode();
		return "none";
	}

	/**
	 * @brief
	 *  Get the name of the GPU the backend runs on.
	 * @return The device name.
	 */
	[[nodiscard]] auto getDeviceName() const -> std::string {
		if (m_renderAPI)
			return m_renderAPI->getDeviceName();
		return "none";
	}

private:
	/// Pointer to the render API
	uniq<RenderAPI> m_renderAPI;
	/// The shaders compiled for the device.
	uniq<ShaderLibrary> mp_shaderLibrary;
	/// Draw calls issued since start-up.
	uint64_t m_drawCallCount;
	/// Background colour of the last `setClearColor`.
	math::vec4 m_clearColor;
};

}// namespace owl::renderer::gpu
