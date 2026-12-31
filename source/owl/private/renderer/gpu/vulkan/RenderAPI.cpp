/**
 * @file RenderAPI.cpp
 * @author Silmaen
 * @date 07/01/2024
 * Copyright (c) 2024 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "RenderAPI.h"

#include "StorageBuffer.h"
#include "Texture.h"
#include "app/Application.h"
#include "internal/Descriptors.h"
#include "internal/FrameProfiler.h"
#include "internal/RendererDescriptors.h"
#include "internal/VulkanCore.h"
#include "internal/VulkanHandler.h"
#include <vulkan/vulkan.h>

#include <cmath>

namespace owl::renderer::gpu::vulkan {

RenderAPI::~RenderAPI() {
	auto& vkh = internal::VulkanHandler::get();
	vkh.release();
}

void RenderAPI::init() {
	OWL_PROFILE_FUNCTION()

	const auto& app = app::Application::get();
	const bool extraDebugging = app.getInitParams().useDebugging;

	if (getState() != State::Created)
		return;

	auto& vkh = internal::VulkanHandler::get();
	if (extraDebugging) {
		vkh.activateValidation();
		vkh.activateDebugMessage();
	}
	vkh.initVulkan();
	if (vkh.getState() != internal::VulkanHandler::State::Running) {
		setFailureReason(internal::VulkanCore::get().getFailureReason());
		setState(State::Error);
		return;
	}

	// renderer is now ready
	setState(State::Ready);
}

void RenderAPI::setViewport(uint32_t, uint32_t, uint32_t, uint32_t) {
	auto& vkh = internal::VulkanHandler::get();
	vkh.setResize();
}

void RenderAPI::setScissor(const math::vec2ui& iPosition, const math::vec2ui& iSize,
						   [[maybe_unused]] const uint32_t iTargetHeight) {
	internal::VulkanHandler::get().setScissor(iPosition, iSize);
}

void RenderAPI::clearScissor() { internal::VulkanHandler::get().clearScissor(); }

void RenderAPI::setClearColor(const math::vec4& iColor) {
	auto& vkh = internal::VulkanHandler::get();
	vkh.setClearColor(iColor);
}

void RenderAPI::clear() {
	auto& vkh = internal::VulkanHandler::get();
	vkh.clear();
}

void RenderAPI::drawData(const shared<DrawData>& iData, const uint32_t iIndexCount) {
	auto& vkh = internal::VulkanHandler::get();
	iData->bind();
	const bool isIndexed = iData->getIndexCount() > 0;
	const uint32_t count = (iIndexCount != 0u) ? iIndexCount : iData->getIndexCount();
	vkh.drawData(count, isIndexed);
}

void RenderAPI::drawDataInstanced(const shared<DrawData>& iData, const uint32_t iIndexCount,
								  const uint32_t iInstanceCount) {
	if (iInstanceCount == 0)
		return;
	auto& vkh = internal::VulkanHandler::get();
	iData->bind();
	const bool isIndexed = iData->getIndexCount() > 0;
	const uint32_t count = (iIndexCount != 0u) ? iIndexCount : iData->getIndexCount();
	vkh.drawData(count, isIndexed, iInstanceCount);
}

void RenderAPI::bindTextures(const std::span<const shared<renderer::gpu::Texture2D>> iTextures) {
	thread_local std::vector<uint32_t> slots;
	slots.clear();
	for (const auto& texture: iTextures)
		slots.push_back(texture ? static_cast<const Texture2D*>(texture.get())->getTextureId() : 0u);
	if (auto* const rd = internal::RendererDescriptors::getActive(); rd != nullptr) {
		rd->setTextures(slots);
		return;
	}
	auto& vkd = internal::Descriptors::get();
	vkd.setTextures(slots, internal::VulkanHandler::get().getCurrentFrameIndex());
}

void RenderAPI::bindTextures(const std::span<const shared<renderer::gpu::Texture2D>> iTextures,
							 const std::span<const shared<renderer::gpu::TextureCube>> iCubes) {
	bindTextures(iTextures);
	thread_local std::vector<uint32_t> cubes;
	cubes.clear();
	for (const auto& cube: iCubes)
		cubes.push_back(cube ? static_cast<const TextureCube*>(cube.get())->getTextureId() : 0u);
	if (auto* const rd = internal::RendererDescriptors::getActive(); rd != nullptr) {
		rd->setCubeTextures(cubes);
		return;
	}
	if (!cubes.empty())
		OWL_CORE_WARN_ONCE("Vulkan: Cubes bound outside a renderer block are ignored.")
}

void RenderAPI::beginFrame() {
	auto& vkh = internal::VulkanHandler::get();
	if (vkh.getState() != internal::VulkanHandler::State::Running) {
		OWL_CORE_ERROR_ONCE("Vulkan: The handler is in error state ({}).", magic_enum::enum_name(vkh.getState()))
		setState(State::Error);
		return;
	}
	vkh.beginFrame();
}

void RenderAPI::endFrame() {
	auto& vkh = internal::VulkanHandler::get();
	if (vkh.getState() != internal::VulkanHandler::State::Running) {
		OWL_CORE_ERROR_ONCE("Vulkan: The handler is in error state ({}).", magic_enum::enum_name(vkh.getState()))
		setState(State::Error);
		return;
	}
	vkh.endFrame();
}


void RenderAPI::drawIndexedIndirect(const shared<DrawData>& iData, const shared<gpu::StorageBuffer>& iCommandBuffer,
									const shared<gpu::StorageBuffer>& iCountBuffer, const uint32_t iMaxDrawCount) {
	if (!iData || !iCommandBuffer || !iCountBuffer || iMaxDrawCount == 0)
		return;
	if (!internal::VulkanCore::get().hasDrawIndirectCount()) {
		OWL_CORE_WARN_ONCE("Vulkan: drawIndexedIndirect needs the drawIndirectCount feature, skipped.")
		return;
	}
	auto& vkh = internal::VulkanHandler::get();
	auto* const cmdSsbo = dynamic_cast<StorageBuffer*>(iCommandBuffer.get());
	auto* const countSsbo = dynamic_cast<StorageBuffer*>(iCountBuffer.get());
	if (cmdSsbo == nullptr || countSsbo == nullptr) {
		OWL_CORE_WARN_ONCE("Vulkan: drawIndexedIndirect called with non-Vulkan SSBOs.")
		return;
	}
	const auto commands = cmdSsbo->resolve();
	const auto count = countSsbo->resolve();
	if (commands.buffer == nullptr || count.buffer == nullptr)
		return;
	iData->bind();
	if (!vkh.isPipelineBound())
		return;
	if (!vkh.inBatch)
		vkh.beginBatch();
	auto* const cmd = vkh.getRenderPassCommandBuffer();
	if (cmd == nullptr)
		return;
	vkCmdDrawIndexedIndirectCount(cmd, commands.buffer, commands.offset, count.buffer, count.offset, iMaxDrawCount,
								  static_cast<uint32_t>(sizeof(uint32_t) * 5));
}

void RenderAPI::drawIndexedIndirectAt(const shared<DrawData>& iData, const shared<gpu::StorageBuffer>& iCommandBuffer,
									  const uint32_t iCommandIndex) {
	if (!iData || !iCommandBuffer)
		return;
	auto* const cmdSsbo = dynamic_cast<StorageBuffer*>(iCommandBuffer.get());
	if (cmdSsbo == nullptr) {
		OWL_CORE_WARN_ONCE("Vulkan: drawIndexedIndirectAt called with a non-Vulkan SSBO.")
		return;
	}
	const auto commands = cmdSsbo->resolve();
	if (commands.buffer == nullptr)
		return;
	auto& vkh = internal::VulkanHandler::get();
	iData->bind();
	if (!vkh.isPipelineBound())
		return;
	if (!vkh.inBatch)
		vkh.beginBatch();
	auto* const cmd = vkh.getRenderPassCommandBuffer();
	if (cmd == nullptr)
		return;
	constexpr VkDeviceSize stride = sizeof(uint32_t) * 5;
	vkCmdDrawIndexedIndirect(cmd, commands.buffer, commands.offset + iCommandIndex * stride, 1,
							 static_cast<uint32_t>(stride));
}

void RenderAPI::storageBufferMemoryBarrier() {
	auto& handler = internal::VulkanHandler::get();
	if (!handler.isRecording())
		return;
	handler.recordStorageBarrier();
}

auto RenderAPI::hasGpuTimestamps() const -> bool { return internal::FrameProfiler::get().isSupported(); }

void RenderAPI::setGpuTimestampsEnabled(const bool iEnabled) { internal::FrameProfiler::get().setEnabled(iEnabled); }

auto RenderAPI::getGpuFrameId() const -> uint64_t { return internal::FrameProfiler::get().getFrameId(); }

auto RenderAPI::getLastGpuFrameTiming() const -> std::optional<GpuFrameTiming> {
	return internal::FrameProfiler::get().getLastTiming();
}

auto RenderAPI::popGpuFrameTimings() -> std::vector<GpuFrameTiming> {
	return internal::FrameProfiler::get().popTimings();
}

void RenderAPI::setPipelineScheduler(core::task::Scheduler* iScheduler) {
	internal::VulkanHandler::get().setPipelineScheduler(iScheduler);
}

auto RenderAPI::getPendingPipelineCount() const -> size_t {
	return internal::VulkanHandler::get().getPendingPipelineCount();
}

auto RenderAPI::getRenderCounters() const -> RenderCounters { return internal::FrameProfiler::get().getCounters(); }

namespace {
// Apply a present request; a running swap chain is rebuilt at the next frame when its present mode changes.
template<typename Apply>
void changePresent(const RenderAPI& iApi, Apply&& iApply) {
	auto& core = internal::VulkanCore::get();
	if (iApi.getState() != RenderAPI::State::Ready) {
		std::forward<Apply>(iApply)(core);
		return;
	}
	const VkPresentModeKHR before = core.getPresentMode();
	std::forward<Apply>(iApply)(core);
	if (core.getPresentMode() != before)
		internal::VulkanHandler::get().setResize();
}
}// namespace

void RenderAPI::setVSync(const bool iEnabled) {
	changePresent(*this, [iEnabled](internal::VulkanCore& ioCore) -> void { ioCore.setVSync(iEnabled); });
}

void RenderAPI::setPresentModePreference(const PresentMode iMode) {
	changePresent(*this, [iMode](internal::VulkanCore& ioCore) -> void { ioCore.setPresentModePreference(iMode); });
}

void RenderAPI::setSamplerAnisotropy(const uint32_t iSamples) {
	auto& core = internal::VulkanCore::get();
	const float before = core.getSamplerAnisotropy();
	core.setSamplerAnisotropy(iSamples);
	if (getState() == State::Ready && core.getLogicalDevice() != nullptr &&
		std::abs(core.getSamplerAnisotropy() - before) > 0.5f)
		internal::Descriptors::get().recreateSamplers();
}

void RenderAPI::setLowLatencyPresent(const bool iEnabled) {
	changePresent(*this, [iEnabled](internal::VulkanCore& ioCore) -> void { ioCore.setLowLatencyPresent(iEnabled); });
}

auto RenderAPI::getPresentMode() const -> std::string {
	const auto& core = internal::VulkanCore::get();
	if (core.getLogicalDevice() == nullptr)
		return "none";
	const VkPresentModeKHR mode = core.getPresentMode();
	if (mode == VK_PRESENT_MODE_IMMEDIATE_KHR)
		return "immediate";
	if (mode == VK_PRESENT_MODE_MAILBOX_KHR)
		return "mailbox";
	if (mode == VK_PRESENT_MODE_FIFO_KHR)
		return "fifo";
	return "other";
}

auto RenderAPI::getDeviceName() const -> std::string { return internal::VulkanCore::get().getDeviceName(); }

auto RenderAPI::supportsFormat(const ImageFormat iFormat) const -> bool {
	const auto& core = internal::VulkanCore::get();
	switch (iFormat) {
		case ImageFormat::Bc7:
			return core.hasTextureCompressionBc();
		case ImageFormat::Astc4x4:
			return core.hasTextureCompressionAstc();
		case ImageFormat::None:
		case ImageFormat::R8:
		case ImageFormat::Rgb8:
		case ImageFormat::Rgba8:
		case ImageFormat::Rgba32F:
		case ImageFormat::R32F:
		case ImageFormat::Rgba16F:
			return true;
	}
	return false;
}

}// namespace owl::renderer::gpu::vulkan
