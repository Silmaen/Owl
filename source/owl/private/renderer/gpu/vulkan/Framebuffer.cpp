/**
 * @file Framebuffer.cpp
 * @author Silmaen
 * @date 07/01/2024
 * Copyright (c) 2024 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "Framebuffer.h"

#include "GraphContext.h"
#include "Texture.h"
#include "app/Application.h"
#include "internal/Descriptors.h"
#include "internal/FrameProfiler.h"
#include "internal/VulkanCore.h"
#include "internal/VulkanHandler.h"
#include "internal/utils.h"
#include "renderer/ClipSpace.h"

#include <bit>
#include <cstring>
#include <utility>

namespace owl::renderer::gpu::vulkan {

namespace {
constexpr VkPipelineStageFlags g_attachmentStages = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
													VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
													VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
constexpr VkAccessFlags g_attachmentAccess =
		VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
		VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
constexpr VkAccessFlags g_attachmentWrites =
		VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

// Handles of a framebuffer size-dependent objects, destroyed together.
struct SizedObjects {
	std::vector<VkFramebuffer> framebuffers;
	std::vector<VkImageView> views;
	std::vector<VkSampler> samplers;
	std::vector<VkDescriptorSet> sets;
	std::vector<VkDescriptorSetLayout> setLayouts;
	std::vector<internal::AllocatedImage> images;
	VkSwapchainKHR swapChain = nullptr;
};

void destroySized(SizedObjects& ioObjects) {
	auto* const device = internal::VulkanCore::get().getLogicalDevice();
	if (device == nullptr)
		return;
	for (auto* const framebuffer: ioObjects.framebuffers) vkDestroyFramebuffer(device, framebuffer, nullptr);
	if (!ioObjects.sets.empty()) {
		const auto& pool = internal::Descriptors::get().getSingleImageDescriptorPool();
		vkFreeDescriptorSets(device, pool, static_cast<uint32_t>(ioObjects.sets.size()), ioObjects.sets.data());
	}
	for (auto* const layout: ioObjects.setLayouts) vkDestroyDescriptorSetLayout(device, layout, nullptr);
	for (auto* const sampler: ioObjects.samplers) vkDestroySampler(device, sampler, nullptr);
	for (auto* const view: ioObjects.views) vkDestroyImageView(device, view, nullptr);
	for (auto& image: ioObjects.images) internal::MemoryAllocator::get().destroyImage(image);
	if (ioObjects.swapChain != nullptr)
		vkDestroySwapchainKHR(device, ioObjects.swapChain, nullptr);
	ioObjects = {};
}
}// namespace

Framebuffer::Framebuffer(FramebufferSpecification iSpec) : m_specs{std::move(iSpec)} {
	if (m_specs.samples < 1) {
		OWL_CORE_ERROR("Vulkan: Framebuffer '{}' needs at least one sample.", m_specs.debugName)
		return;
	}
	if (isMainTarget() && m_specs.attachments[0].format != AttachmentSpecification::Format::Surface) {
		OWL_CORE_ERROR("Vulkan: The first attachment of swapchain framebuffer '{}' is not in 'Surface' format.",
					   m_specs.debugName)
		return;
	}
	if (isMainTarget()) {
		OWL_CORE_TRACE("Vulkan: Creating framebuffer '{}' for swapchain use.", m_specs.debugName)
	} else {
		OWL_CORE_TRACE("Vulkan: Creating framebuffer '{}' for offscreen use.", m_specs.debugName)
	}
	m_sampleCount = chooseSampleCount();
	createRenderPass();
	invalidate();
}

auto Framebuffer::chooseSampleCount() const -> VkSampleCountFlagBits {
	if (m_specs.samples <= 1 || isMainTarget())
		return VK_SAMPLE_COUNT_1_BIT;
	const auto& vkc = internal::VulkanCore::get();
	VkSampleCountFlags supported = ~VkSampleCountFlags{0};
	for (const auto& attachment: m_specs.attachments) {
		const bool isDepth = attachment.format == AttachmentSpecification::Format::Depth32F;
		VkImageFormatProperties properties{};
		if (vkGetPhysicalDeviceImageFormatProperties(
					vkc.getPhysicalDevice(), internal::attachmentFormatToVulkan(attachment.format), VK_IMAGE_TYPE_2D,
					VK_IMAGE_TILING_OPTIMAL,
					isDepth ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, 0,
					&properties) != VK_SUCCESS)
			return VK_SAMPLE_COUNT_1_BIT;
		supported &= properties.sampleCounts;
	}
	uint32_t count = std::bit_floor(std::min(m_specs.samples, 64u));
	while (count > 1 && (supported & count) == 0) count >>= 1;
	if (count != m_specs.samples)
		OWL_CORE_DEBUG("Vulkan: Framebuffer '{}' draws {} samples per pixel ({} asked).", m_specs.debugName, count,
					   m_specs.samples)
	return static_cast<VkSampleCountFlagBits>(count);
}

Framebuffer::~Framebuffer() {
	deepCleanup();
	OWL_CORE_TRACE("Vulkan: Framebuffer '{}' destroyed.", m_specs.debugName)
}

void Framebuffer::invalidate() {
	if (isMainTarget()) {
		const auto& vkc = internal::VulkanCore::get();
		internal::FrameProfiler::get().deviceWaitIdle(vkc.getLogicalDevice());
		m_oldSwapChain = std::exchange(m_swapChain, nullptr);
	}
	cleanup();
	createImages();
	createImageViews();
	createFrameBuffer();
	if (isMainTarget()) {
		releaseSyncObjects();
		createSyncObjects();
	} else {
		createDescriptorSets();
		for (size_t i = 0; i < m_attachmentTextures.size(); ++i) {
			const auto& image = isMultisampled() ? m_resolve : m_images[attToImgIdx(static_cast<uint32_t>(i))];
			if (m_attachmentTextures[i])
				m_attachmentTextures[i]->setBorrowed(image.imageView, image.imageSampler, m_specs.size);
		}
		if (const size_t depth = depthImageIndex(); m_depthTexture && depth < m_images.size())
			m_depthTexture->setBorrowed(m_images[depth].imageView, m_images[depth].imageSampler, m_specs.size);
	}
	m_passSerial = 0;
	m_pickSerial.fill(0);
}

void Framebuffer::bind() {
	if (m_framebuffers.empty())
		return;
	setBound(isMainTarget() ? nullptr : this);
	internal::VulkanHandler::get().bindFramebuffer(this);
}

void Framebuffer::nextSubpass() {
	auto& vkh = internal::VulkanHandler::get();
	++m_currentSubPass;
	if (m_currentSubPass >= getSubpassCount()) {
		OWL_CORE_ERROR("Vulkan: Framebuffer '{}' subpass index out of range.", m_specs.debugName)
		--m_currentSubPass;
		return;
	}
	vkh.nextSubpass(true);
}

void Framebuffer::unbind() {
	auto& vkh = internal::VulkanHandler::get();
	setBound(nullptr);
	vkh.unbindFramebuffer();
	if (isMainTarget())
		return;
	if (isMultisampled()) {
		vkh.recordTransfer([this](VkCommandBuffer iCmd) -> void { recordResolve(iCmd); });
		return;
	}
	const size_t depth = depthImageIndex();
	const bool needed = std::ranges::any_of(m_images,
											[](const Image& iImage) -> bool {
												return iImage.layout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
											}) ||
						(m_depthSampled && depth < m_images.size() &&
						 m_images[depth].layout == VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
	if (needed)
		vkh.recordTransfer([this](VkCommandBuffer iCmd) -> void { prepareForSampling(iCmd); });
}

void Framebuffer::recordResolve(VkCommandBuffer iCmd) {
	if (m_images.empty() || m_resolve.image == nullptr)
		return;
	const auto& source = m_images[attToImgIdx(0)];
	internal::imageBarrier(iCmd, source.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
						   VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
						   VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_RESOLVE_BIT,
						   VK_ACCESS_2_TRANSFER_READ_BIT);
	internal::imageBarrier(iCmd, m_resolve.image, VK_IMAGE_ASPECT_COLOR_BIT, m_resolve.layout,
						   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
						   VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
						   VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_RESOLVE_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
	constexpr VkImageSubresourceLayers layers{.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
											  .mipLevel = 0,
											  .baseArrayLayer = 0,
											  .layerCount = 1};
	const VkImageResolve region{.srcSubresource = layers,
								.srcOffset = {0, 0, 0},
								.dstSubresource = layers,
								.dstOffset = {0, 0, 0},
								.extent = {.width = m_specs.size.x(), .height = m_specs.size.y(), .depth = 1}};
	vkCmdResolveImage(iCmd, source.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, m_resolve.image,
					  VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
	internal::imageBarrier(iCmd, source.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
						   VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_RESOLVE_BIT, VK_ACCESS_2_NONE,
						   VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
						   VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
	internal::imageBarrier(iCmd, m_resolve.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
						   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_RESOLVE_BIT,
						   VK_ACCESS_2_TRANSFER_WRITE_BIT,
						   VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
						   VK_ACCESS_2_SHADER_READ_BIT);
	m_resolve.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
}

void Framebuffer::prepareForRendering(VkCommandBuffer iCmd) {
	if (isMainTarget())
		return;
	const size_t depth = depthImageIndex();
	for (size_t index = 0; index < m_images.size(); ++index) {
		auto& img = m_images[index];
		if (index == depth) {
			// The render pass leaves the depth in the attachment layout; a sampled depth goes back to it first.
			if (img.layout == VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL)
				internal::imageBarrier(
						iCmd, img.image, VK_IMAGE_ASPECT_DEPTH_BIT, img.layout,
						VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
						VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
						VK_ACCESS_2_NONE,
						VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
						VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
			img.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
			continue;
		}
		if (img.layout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL || img.layout == VK_IMAGE_LAYOUT_UNDEFINED)
			continue;
		internal::imageBarrier(iCmd, img.image, VK_IMAGE_ASPECT_COLOR_BIT, img.layout,
							   VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
							   VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
									   VK_PIPELINE_STAGE_TRANSFER_BIT,
							   0, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
							   VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
		img.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	}
}

void Framebuffer::prepareForSampling(VkCommandBuffer iCmd) {
	if (isMainTarget())
		return;
	if (m_depthSampled)
		recordDepthForSampling(iCmd);
	for (auto& img: m_images) {
		if (img.layout != VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL)
			continue;
		internal::imageBarrier(iCmd, img.image, VK_IMAGE_ASPECT_COLOR_BIT, img.layout,
							   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
							   VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
							   VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
							   VK_ACCESS_SHADER_READ_BIT);
		img.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
	}
}

void Framebuffer::recordDepthForSampling(VkCommandBuffer iCmd) {
	const size_t depth = depthImageIndex();
	if (depth >= m_images.size() || m_images[depth].layout != VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL)
		return;
	auto& img = m_images[depth];
	internal::imageBarrier(iCmd, img.image, VK_IMAGE_ASPECT_DEPTH_BIT, img.layout,
						   VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
						   VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
						   VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
						   VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
						   VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
	img.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
}

auto Framebuffer::depthImageIndex() const -> size_t {
	for (uint32_t index = 0; index < m_specs.attachments.size(); ++index) {
		if (m_specs.attachments[index].format == AttachmentSpecification::Format::Depth32F)
			return attToImgIdx(index);
	}
	return m_images.size();
}

auto Framebuffer::acquirePassRenderPass(const uint64_t iFrameSerial) -> VkRenderPass {
	const bool first = m_passSerial != iFrameSerial;
	m_passSerial = iFrameSerial;
	return first ? m_firstRenderPass : m_renderPass;
}

void Framebuffer::resize(const math::vec2ui iSize) {
	if (m_specs.size == iSize)// nothing to do.
		return;
	m_specs.size = iSize;
	invalidate();
}

namespace {
// Destroys a render pass once the frames using it are done and no worker creates a pipeline with it.
// NOLINTNEXTLINE(misc-no-recursion): put off to a later frame, never nested.
void releaseRenderPass(VkRenderPass iRenderPass) {
	if (iRenderPass == nullptr)
		return;
	internal::VulkanHandler::get().deferRelease([iRenderPass]() -> void {
		if (internal::VulkanHandler::get().isRenderPassPending(iRenderPass))
			releaseRenderPass(iRenderPass);
		else
			vkDestroyRenderPass(internal::VulkanCore::get().getLogicalDevice(), iRenderPass, nullptr);
	});
}
}// namespace

void Framebuffer::deepCleanup() {
	cleanup();
	releaseSyncObjects();
	const auto& vkc = internal::VulkanCore::get();
	if (vkc.getLogicalDevice() == nullptr)
		return;
	if (m_pickBuffer.buffer != nullptr)
		internal::releaseBuffer(m_pickBuffer);
	releaseRenderPass(m_firstRenderPass);
	releaseRenderPass(m_renderPass);
	m_firstRenderPass = nullptr;
	m_renderPass = nullptr;
}

void Framebuffer::cleanup() {
	SizedObjects objects;
	objects.framebuffers = std::move(m_framebuffers);
	m_framebuffers.clear();
	for (const Image& img: m_images) {
		if (img.descriptorSet != nullptr)
			objects.sets.push_back(img.descriptorSet);
		if (img.descriptorSetLayout != nullptr)
			objects.setLayouts.push_back(img.descriptorSetLayout);
		if (img.imageSampler != nullptr)
			objects.samplers.push_back(img.imageSampler);
		if (img.imageView != nullptr)
			objects.views.push_back(img.imageView);
		if (img.imageMemory != nullptr)
			objects.images.push_back({.image = img.image, .allocation = img.imageMemory});
	}
	m_images.clear();
	if (m_resolve.descriptorSet != nullptr)
		objects.sets.push_back(m_resolve.descriptorSet);
	if (m_resolve.descriptorSetLayout != nullptr)
		objects.setLayouts.push_back(m_resolve.descriptorSetLayout);
	if (m_resolve.imageSampler != nullptr)
		objects.samplers.push_back(m_resolve.imageSampler);
	if (m_resolve.imageView != nullptr)
		objects.views.push_back(m_resolve.imageView);
	if (m_resolve.imageMemory != nullptr)
		objects.images.push_back({.image = m_resolve.image, .allocation = m_resolve.imageMemory});
	m_resolve = {};
	objects.swapChain = m_swapChain;
	m_swapChain = nullptr;
	// The swapchain is destroyed right away: the device is idle and a new one is created on the same surface.
	if (isMainTarget()) {
		destroySized(objects);
		return;
	}
	internal::VulkanHandler::get().deferRelease([objects]() mutable -> void { destroySized(objects); });
}

auto Framebuffer::readPixel(const uint32_t iAttachmentIndex, const int iX, const int iY) -> int {
	if (iAttachmentIndex >= m_specs.attachments.size() || isMultisampled() ||
		m_specs.attachments[iAttachmentIndex].format == AttachmentSpecification::Format::Depth32F ||
		(isMainTarget() && iAttachmentIndex == 0)) {
		OWL_CORE_WARN_ONCE("Vulkan: Framebuffer '{}' cannot read a pixel of attachment {}.", m_specs.debugName,
						   iAttachmentIndex)
		return 0;
	}
	if (iX < 0 || iY < 0 || std::cmp_greater_equal(iX, m_specs.size.x()) ||
		std::cmp_greater_equal(iY, m_specs.size.y()))
		return m_lastPick;
	constexpr VkDeviceSize pixelSize = 4;
	if (m_pickBuffer.buffer == nullptr) {
		m_pickBuffer =
				internal::createBuffer(pixelSize * internal::g_maxFrameInFlight, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
									   internal::MemoryUsage::Readback, "fb.pick:" + m_specs.debugName);
		if (m_pickBuffer.mapped == nullptr)
			return 0;
	}
	auto& vkh = internal::VulkanHandler::get();
	const uint32_t slot = vkh.isRecording() ? vkh.getCurrentFrameIndex() : 0;
	const auto* const slots = static_cast<const uint8_t*>(m_pickBuffer.mapped);
	auto& image = m_images[attToImgIdx(iAttachmentIndex)];
	const auto record = [&image, iX, iY, slot, this](VkCommandBuffer iCmd) -> void {
		const VkImageLayout layout = image.layout;
		internal::transitionImageLayout(iCmd, image.image, layout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
		internal::copyImageToBuffer(iCmd, image.image, m_pickBuffer.buffer, {1, 1}, {iX, iY}, pixelSize * slot);
		internal::transitionImageLayout(iCmd, image.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, layout);
	};
	if (!vkh.isRecording()) {
		vkh.submitNow(record);
		std::memcpy(&m_lastPick, slots, sizeof(m_lastPick));
		return m_lastPick;
	}
	// The pick of the previous frame of this slot is complete: its fence was waited when the frame started.
	if (m_pickSerial[slot] != 0) {
		std::memcpy(&m_lastPick, slots + pixelSize * slot, sizeof(m_lastPick));
		m_pickSerial[slot] = 0;
	}
	vkh.recordTransfer(record);
	m_pickSerial[slot] = vkh.getFrameSerial();
	return m_lastPick;
}

auto Framebuffer::readColorAttachment(const uint32_t iAttachmentIndex) -> std::vector<uint8_t> {
	if (iAttachmentIndex >= m_specs.attachments.size() || isMainTarget() || isMultisampled()) {
		OWL_CORE_WARN("Vulkan: Framebuffer '{}' has no offscreen attachment {} to read back.", m_specs.debugName,
					  iAttachmentIndex)
		return {};
	}
	const auto format = m_specs.attachments[iAttachmentIndex].format;
	if (format != AttachmentSpecification::Format::Surface && format != AttachmentSpecification::Format::Rgba8) {
		OWL_CORE_WARN("Vulkan: Framebuffer '{}' attachment {} is not an 8-bit colour attachment.", m_specs.debugName,
					  iAttachmentIndex)
		return {};
	}
	const VkDeviceSize size = static_cast<VkDeviceSize>(m_specs.size.surface()) * 4;
	auto staging = internal::createBuffer(size, VK_BUFFER_USAGE_TRANSFER_DST_BIT, internal::MemoryUsage::Readback,
										  "fb.readback");
	if (staging.mapped == nullptr) {
		OWL_CORE_ERROR("Vulkan: Framebuffer '{}' cannot create the read-back buffer.", m_specs.debugName)
		return {};
	}
	auto& image = m_images[attToImgIdx(iAttachmentIndex)];
	internal::VulkanHandler::get().submitNow([&image, &staging, this](VkCommandBuffer iCmd) -> void {
		const VkImageLayout layout = image.layout;
		internal::transitionImageLayout(iCmd, image.image, layout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
		internal::copyImageToBuffer(iCmd, image.image, staging.buffer, m_specs.size);
		internal::transitionImageLayout(iCmd, image.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, layout);
	});
	std::vector<uint8_t> pixels(static_cast<size_t>(size));

	OWL_DIAG_PUSH
	OWL_DIAG_DISABLE_CLANG20("-Wunsafe-buffer-usage-in-libc-call")
	memcpy(pixels.data(), staging.mapped, pixels.size());
	OWL_DIAG_POP

	internal::freeBuffer(staging);
	if (const VkFormat vkFormat = internal::attachmentFormatToVulkan(format);
		vkFormat == VK_FORMAT_B8G8R8A8_UNORM || vkFormat == VK_FORMAT_B8G8R8A8_SRGB) {
		for (size_t i = 0; i + 3 < pixels.size(); i += 4) std::swap(pixels[i], pixels[i + 2]);
	}
	return pixels;
}

void Framebuffer::recordClear(const uint32_t iAttachmentIndex, const VkClearColorValue& iValue) {
	auto& vkh = internal::VulkanHandler::get();
	if (vkh.getCurrentFramebuffer() == this) {
		vkh.beginBatch();
		if (vkh.inBatch && m_currentSubPass != 0) {
			vkh.endBatch();
			vkh.beginBatch();
		}
	}
	if (vkh.inBatch && vkh.getCurrentFramebuffer() == this) {
		const VkClearAttachment attachment{.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
										   .colorAttachment = colorAttachmentIndex(iAttachmentIndex),
										   .clearValue = {.color = iValue}};
		const VkClearRect rect{.rect = {.offset = {0, 0}, .extent = internal::toExtent(m_specs.size)},
							   .baseArrayLayer = 0,
							   .layerCount = 1};
		vkCmdClearAttachments(vkh.getRenderPassCommandBuffer(), 1, &attachment, 1, &rect);
		return;
	}
	if (isMainTarget()) {
		OWL_CORE_WARN_ONCE("Vulkan: Framebuffer '{}' is the swapchain, cleared in its render pass only.",
						   m_specs.debugName)
		return;
	}
	auto& image = m_images[attToImgIdx(iAttachmentIndex)];
	vkh.recordTransfer([&image, &iValue](VkCommandBuffer iCmd) -> void {
		constexpr VkImageSubresourceRange range{.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
												.baseMipLevel = 0,
												.levelCount = 1,
												.baseArrayLayer = 0,
												.layerCount = 1};
		const VkImageLayout layout =
				image.layout == VK_IMAGE_LAYOUT_UNDEFINED ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : image.layout;
		internal::transitionImageLayout(iCmd, image.image, image.layout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
		vkCmdClearColorImage(iCmd, image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &iValue, 1, &range);
		internal::transitionImageLayout(iCmd, image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, layout);
		image.layout = layout;
	});
}

void Framebuffer::clearAttachment(const uint32_t iAttachmentIndex, const int iValue) {
	if (iAttachmentIndex >= m_specs.attachments.size() ||
		m_specs.attachments[iAttachmentIndex].format != AttachmentSpecification::Format::RedInteger) {
		OWL_CORE_WARN_ONCE("Vulkan: Framebuffer '{}' cannot int-clear a non-integer attachment.", m_specs.debugName)
		return;
	}
	VkClearColorValue val{};
	val.int32[0] = iValue;
	recordClear(iAttachmentIndex, val);
}

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG16("-Wunsafe-buffer-usage")
void Framebuffer::clearAttachment(const uint32_t iAttachmentIndex, const math::vec4 iColorValue) {
	if (iAttachmentIndex >= m_specs.attachments.size() ||
		m_specs.attachments[iAttachmentIndex].format == AttachmentSpecification::Format::RedInteger ||
		m_specs.attachments[iAttachmentIndex].format == AttachmentSpecification::Format::Depth32F) {
		OWL_CORE_WARN_ONCE("Vulkan: Framebuffer '{}' cannot colour-clear a non-colour attachment.", m_specs.debugName)
		return;
	}
	VkClearColorValue val{};
	val.float32[0] = iColorValue.r();
	val.float32[1] = iColorValue.g();
	val.float32[2] = iColorValue.b();
	val.float32[3] = iColorValue.a();
	recordClear(iAttachmentIndex, val);
}
OWL_DIAG_POP

void Framebuffer::createImages() {
	m_swapChainImageCount = 0;
	if (isMainTarget()) {
		const auto& vkc = internal::VulkanCore::get();
		auto* const gc = dynamic_cast<GraphContext*>(app::Application::get().getWindow().getGraphContext());
		m_swapChainImageCount = vkc.getImagecount();
		const auto queueFamilyIndices = vkc.getQueueIndices();
		const bool shares = queueFamilyIndices.size() > 1;
		const VkSurfaceFormatKHR surface = vkc.getSurfaceFormat();
		const VkSwapchainCreateInfoKHR createInfo{
				.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
				.pNext = nullptr,
				.flags = {},
				.surface = gc->getSurface(),
				.minImageCount = m_swapChainImageCount,
				.imageFormat = surface.format,
				.imageColorSpace = surface.colorSpace,
				.imageExtent = internal::toExtent(m_specs.size),
				.imageArrayLayers = 1,
				.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
				.imageSharingMode = shares ? VK_SHARING_MODE_CONCURRENT : VK_SHARING_MODE_EXCLUSIVE,
				.queueFamilyIndexCount = shares ? static_cast<uint32_t>(queueFamilyIndices.size()) : 0,
				.pQueueFamilyIndices = shares ? queueFamilyIndices.data() : nullptr,
				.preTransform = vkc.getCurrentTransform(),
				.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
				.presentMode = vkc.getPresentMode(),
				.clipped = VK_TRUE,
				.oldSwapchain = m_oldSwapChain};
		const VkResult result = vkCreateSwapchainKHR(vkc.getLogicalDevice(), &createInfo, nullptr, &m_swapChain);
		// The device is idle: the retired swapchain goes as soon as its successor exists, or failed to.
		if (m_oldSwapChain != nullptr)
			vkDestroySwapchainKHR(vkc.getLogicalDevice(), std::exchange(m_oldSwapChain, nullptr), nullptr);
		if (result != VK_SUCCESS) {
			m_swapChain = nullptr;
			OWL_CORE_ERROR("Vulkan: Framebuffer '{}' cannot create the swapchain ({}).", m_specs.debugName,
						   internal::resultString(result))
			return;
		}

		vkGetSwapchainImagesKHR(vkc.getLogicalDevice(), m_swapChain, &m_swapChainImageCount, nullptr);
		m_images.resize(m_specs.attachments.size() - 1 + m_swapChainImageCount);
		std::vector<VkImage> temp(m_swapChainImageCount);
		vkGetSwapchainImagesKHR(vkc.getLogicalDevice(), m_swapChain, &m_swapChainImageCount, temp.data());
		for (uint32_t ii = 0; ii < m_swapChainImageCount; ++ii) {
			m_images[ii] = {};
			m_images[ii].image = temp[ii];
			m_images[ii].layout = VK_IMAGE_LAYOUT_UNDEFINED;
		}
		OWL_CORE_TRACE("Vulkan: Framebuffer '{}' created {} swapchain images.", m_specs.debugName,
					   m_swapChainImageCount)
	} else
		m_images.resize(m_specs.attachments.size());
	// Create remaining Memory images
	std::vector<VkImage> colorImages;
	for (uint32_t i = m_swapChainImageCount; i < m_images.size(); ++i) {
		m_images[i] = {};
		m_images[i].layout = VK_IMAGE_LAYOUT_UNDEFINED;
		const uint32_t attIndex = imgIdxToAtt(i);
		const bool isDepth = m_specs.attachments[attIndex].format == AttachmentSpecification::Format::Depth32F;
		// A multisampled image is never sampled: the resolve of its colour is.
		const VkImageUsageFlags sampled = isMultisampled() ? 0 : VK_IMAGE_USAGE_SAMPLED_BIT;
		const VkImageUsageFlags usage =
				isDepth ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
								  VK_IMAGE_USAGE_TRANSFER_DST_BIT | sampled
						: VK_IMAGE_USAGE_TRANSFER_DST_BIT | sampled | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
								  VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
		const VkImageCreateInfo imageInfo{
				.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
				.pNext = nullptr,
				.flags = {},
				.imageType = VK_IMAGE_TYPE_2D,
				.format = internal::attachmentFormatToVulkan(m_specs.attachments[attIndex].format),
				.extent = {.width = m_specs.size.x(), .height = m_specs.size.y(), .depth = 1},
				.mipLevels = 1,
				.arrayLayers = 1,
				.samples = m_sampleCount,
				.tiling = internal::attachmentTilingToVulkan(m_specs.attachments[attIndex].tiling),
				.usage = usage,
				.sharingMode = VK_SHARING_MODE_EXCLUSIVE,
				.queueFamilyIndexCount = 1,
				.pQueueFamilyIndices = nullptr,
				.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED};
		const auto allocated = internal::MemoryAllocator::get().createImage(imageInfo, "fb.image:" + m_specs.debugName);
		if (allocated.image == nullptr)
			return;
		m_images[i].image = allocated.image;
		m_images[i].imageMemory = allocated.allocation;
		if (!isDepth) {
			colorImages.push_back(allocated.image);
			m_images[i].layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
		}
	}
	if (isMultisampled())
		createResolveImage();
	// Colour images live in the attachment layout between passes: the render passes load them from it.
	internal::VulkanHandler::get().recordTransfer([&colorImages, this](VkCommandBuffer iCmd) -> void {
		for (auto* const image: colorImages)
			internal::transitionImageLayout(iCmd, image, VK_IMAGE_LAYOUT_UNDEFINED,
											VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
		if (m_resolve.image != nullptr) {
			internal::transitionImageLayout(iCmd, m_resolve.image, VK_IMAGE_LAYOUT_UNDEFINED,
											VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
			m_resolve.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
		}
	});
}

void Framebuffer::createResolveImage() {
	const auto format = internal::attachmentFormatToVulkan(m_specs.attachments.front().format);
	const VkImageCreateInfo imageInfo{.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
									  .pNext = nullptr,
									  .flags = {},
									  .imageType = VK_IMAGE_TYPE_2D,
									  .format = format,
									  .extent = {.width = m_specs.size.x(), .height = m_specs.size.y(), .depth = 1},
									  .mipLevels = 1,
									  .arrayLayers = 1,
									  .samples = VK_SAMPLE_COUNT_1_BIT,
									  .tiling = VK_IMAGE_TILING_OPTIMAL,
									  .usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
											   VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
									  .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
									  .queueFamilyIndexCount = 1,
									  .pQueueFamilyIndices = nullptr,
									  .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED};
	const auto allocated = internal::MemoryAllocator::get().createImage(imageInfo, "fb.resolve:" + m_specs.debugName);
	if (allocated.image == nullptr)
		return;
	m_resolve = {};
	m_resolve.image = allocated.image;
	m_resolve.imageMemory = allocated.allocation;
	m_resolve.layout = VK_IMAGE_LAYOUT_UNDEFINED;
	const VkImageViewCreateInfo viewInfo{.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
										 .pNext = nullptr,
										 .flags = {},
										 .image = m_resolve.image,
										 .viewType = VK_IMAGE_VIEW_TYPE_2D,
										 .format = format,
										 .components = {VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY,
														VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY},
										 .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
															  .baseMipLevel = 0,
															  .levelCount = 1,
															  .baseArrayLayer = 0,
															  .layerCount = 1}};
	if (const VkResult result = vkCreateImageView(internal::VulkanCore::get().getLogicalDevice(), &viewInfo, nullptr,
												  &m_resolve.imageView);
		result != VK_SUCCESS) {
		OWL_CORE_ERROR("Vulkan: Framebuffer '{}' cannot create its resolve view ({}).", m_specs.debugName,
					   internal::resultString(result))
	}
}

void Framebuffer::createImageViews() {
	const auto& vkc = internal::VulkanCore::get();
	for (uint32_t i = 0; i < m_images.size(); ++i) {
		const uint32_t attIndex = imgIdxToAtt(i);
		const VkImageViewCreateInfo createInfo{
				.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
				.pNext = nullptr,
				.flags = {},
				.image = m_images[i].image,
				.viewType = VK_IMAGE_VIEW_TYPE_2D,
				.format = internal::attachmentFormatToVulkan(m_specs.attachments[attIndex].format),
				.components = {VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY,
							   VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY},
				.subresourceRange = {.aspectMask =
											 internal::attachmentFormatToAspect(m_specs.attachments[attIndex].format),
									 .baseMipLevel = 0,
									 .levelCount = 1,
									 .baseArrayLayer = 0,
									 .layerCount = 1}};
		if (const VkResult result =
					vkCreateImageView(vkc.getLogicalDevice(), &createInfo, nullptr, &m_images[i].imageView);
			result != VK_SUCCESS) {
			OWL_CORE_ERROR("Vulkan: Framebuffer '{}' cannot create its image views ({}).", m_specs.debugName,
						   internal::resultString(result))
		}
	}
}

void Framebuffer::createFrameBuffer() {
	const auto& vkc = internal::VulkanCore::get();
	m_framebuffers.resize(std::max(1u, m_swapChainImageCount));
	uint32_t idx = 0;
	for (auto& framebuffer: m_framebuffers) {
		std::vector<VkImageView> views = {m_images[idx].imageView};
		for (uint32_t iv = 1; iv < m_specs.attachments.size(); ++iv) {
			views.push_back(m_images[m_swapChainImageCount == 0 ? iv : m_swapChainImageCount - 1 + iv].imageView);
		}
		const VkFramebufferCreateInfo framebufferInfo{.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
													  .pNext = nullptr,
													  .flags = {},
													  .renderPass = m_renderPass,
													  .attachmentCount = static_cast<uint32_t>(views.size()),
													  .pAttachments = views.data(),
													  .width = m_specs.size.x(),
													  .height = m_specs.size.y(),
													  .layers = 1};
		if (const VkResult result =
					vkCreateFramebuffer(vkc.getLogicalDevice(), &framebufferInfo, nullptr, &framebuffer);
			result != VK_SUCCESS) {
			OWL_CORE_ERROR("Vulkan: Framebuffer '{}' cannot create framebuffer {} ({}).", m_specs.debugName, idx,
						   internal::resultString(result))
		}
		++idx;
	}
}

void Framebuffer::createRenderPass() {
	m_clearValues.assign(m_specs.attachments.size(), VkClearValue{});
	for (size_t i = 0; i < m_specs.attachments.size(); ++i) {
		if (m_specs.attachments[i].format == AttachmentSpecification::Format::Depth32F)
			m_clearValues[i].depthStencil = {.depth = g_farDepth, .stencil = 0};
	}
	m_renderPass = buildRenderPass(false);
	m_firstRenderPass = buildRenderPass(true);
}

auto Framebuffer::buildRenderPass(const bool iFirst) const -> VkRenderPass {
	const auto& vkc = internal::VulkanCore::get();
	std::vector<VkAttachmentReference> attRefs;
	uniq<VkAttachmentReference> depthRefs = nullptr;
	std::vector<VkAttachmentDescription> attDesc;
	uint32_t i = 0;
	for (const auto& [format, tiling]: m_specs.attachments) {
		if (format == AttachmentSpecification::Format::Depth32F) {
			depthRefs = mkUniq<VkAttachmentReference>(
					VkAttachmentReference{.attachment = i, .layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL});
			attDesc.push_back({.flags = {},
							   .format = internal::attachmentFormatToVulkan(format),
							   .samples = m_sampleCount,
							   .loadOp = iFirst ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD,
							   .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
							   .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
							   .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
							   .initialLayout = iFirst ? VK_IMAGE_LAYOUT_UNDEFINED
													   : VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
							   .finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL});
		} else {
			attRefs.push_back({.attachment = i, .layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL});
			const bool presented = isMainTarget() && i == 0;
			// The swapchain is cleared by its first pass of a frame; off-screen colours keep their content.
			const bool cleared = iFirst && isMainTarget();
			VkImageLayout initial = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
			if (presented)
				initial = iFirst ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
			attDesc.push_back({.flags = {},
							   .format = internal::attachmentFormatToVulkan(format),
							   .samples = m_sampleCount,
							   .loadOp = cleared ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD,
							   .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
							   .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
							   .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
							   .initialLayout = initial,
							   .finalLayout = presented ? VK_IMAGE_LAYOUT_PRESENT_SRC_KHR
														: VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL});
		}
		++i;
	}
	constexpr VkAttachmentReference simpleAttachmentReference{.attachment = 0,
															  .layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
	const std::array subpasses = {VkSubpassDescription{.flags = {},
													   .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
													   .inputAttachmentCount = 0,
													   .pInputAttachments = nullptr,
													   .colorAttachmentCount = static_cast<uint32_t>(attRefs.size()),
													   .pColorAttachments = attRefs.data(),
													   .pResolveAttachments = nullptr,
													   .pDepthStencilAttachment = depthRefs.get(),
													   .preserveAttachmentCount = 0,
													   .pPreserveAttachments = nullptr},
								  VkSubpassDescription{.flags = {},
													   .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
													   .inputAttachmentCount = 0,
													   .pInputAttachments = nullptr,
													   .colorAttachmentCount = 1,
													   .pColorAttachments = &simpleAttachmentReference,
													   .pResolveAttachments = nullptr,
													   .pDepthStencilAttachment = nullptr,
													   .preserveAttachmentCount = 0,
													   .pPreserveAttachments = nullptr}};
	// Earlier passes on the same attachments (same frame command buffer) complete before this one loads them.
	const std::array dependencies = {VkSubpassDependency{.srcSubpass = VK_SUBPASS_EXTERNAL,
														 .dstSubpass = 0,
														 .srcStageMask = g_attachmentStages,
														 .dstStageMask = g_attachmentStages,
														 .srcAccessMask = g_attachmentWrites,
														 .dstAccessMask = g_attachmentAccess,
														 .dependencyFlags = {}},
									 VkSubpassDependency{.srcSubpass = 0,
														 .dstSubpass = 1,
														 .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
														 .dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
														 .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
														 .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
																		  VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
														 .dependencyFlags = {}}};
	const VkRenderPassCreateInfo renderPassInfo{.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
												.pNext = nullptr,
												.flags = {},
												.attachmentCount = static_cast<uint32_t>(attDesc.size()),
												.pAttachments = attDesc.data(),
												.subpassCount = static_cast<uint32_t>(subpasses.size()),
												.pSubpasses = subpasses.data(),
												.dependencyCount = static_cast<uint32_t>(dependencies.size()),
												.pDependencies = dependencies.data()};
	VkRenderPass renderPass = nullptr;
	if (const VkResult result = vkCreateRenderPass(vkc.getLogicalDevice(), &renderPassInfo, nullptr, &renderPass);
		result != VK_SUCCESS) {
		OWL_CORE_ERROR("Vulkan: Framebuffer '{}' cannot create its render pass ({}).", m_specs.debugName,
					   internal::resultString(result))
		return nullptr;
	}
	return renderPass;
}

auto Framebuffer::isMainTarget() const -> bool { return m_specs.swapChainTarget; }

auto Framebuffer::hasDepth() const -> bool {
	return std::ranges::any_of(m_specs.attachments, [](const AttachmentSpecification& iAttachment) -> bool {
		return iAttachment.format == AttachmentSpecification::Format::Depth32F;
	});
}

auto Framebuffer::colorAttachmentIndex(const uint32_t iAttachmentIndex) const -> uint32_t {
	uint32_t index = 0;
	for (uint32_t i = 0; i < iAttachmentIndex && i < m_specs.attachments.size(); ++i) {
		if (m_specs.attachments[i].format != AttachmentSpecification::Format::Depth32F)
			++index;
	}
	return index;
}

auto Framebuffer::getSubpassCount() const -> uint32_t { return 2; }

void Framebuffer::createSyncObjects() {
	constexpr VkSemaphoreCreateInfo semaphoreInfo{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
												  .pNext = nullptr,
												  .flags = {}};
	const auto& core = internal::VulkanCore::get();
	m_renderFinished.assign(m_swapChainImageCount, nullptr);
	for (auto& semaphore: m_renderFinished) {
		if (const VkResult result = vkCreateSemaphore(core.getLogicalDevice(), &semaphoreInfo, nullptr, &semaphore);
			result != VK_SUCCESS) {
			OWL_CORE_ERROR("Vulkan: Framebuffer '{}' cannot create its render finish semaphore ({}).",
						   m_specs.debugName, internal::resultString(result))
		}
	}
}

void Framebuffer::releaseSyncObjects() {
	const auto& core = internal::VulkanCore::get();
	if (core.getLogicalDevice() != nullptr) {
		for (auto* const semaphore: m_renderFinished) {
			if (semaphore != nullptr)
				vkDestroySemaphore(core.getLogicalDevice(), semaphore, nullptr);
		}
	}
	m_renderFinished.clear();
}

auto Framebuffer::attToImgIdx(const uint32_t iAttachmentIndex) const -> uint32_t {
	uint32_t imgIndex = iAttachmentIndex;
	if (m_swapChainImageCount > 0) {
		if (iAttachmentIndex == 0)
			imgIndex = m_currentImage;
		else
			imgIndex = m_swapChainImageCount - 1 + iAttachmentIndex;
	}
	return imgIndex;
}

auto Framebuffer::imgIdxToAtt(const uint32_t iImageIndex) const -> uint32_t {
	uint32_t attachmentIndex = iImageIndex;
	if (m_swapChainImageCount > 0) {
		if (iImageIndex < m_swapChainImageCount)
			return 0;
		attachmentIndex = iImageIndex - m_swapChainImageCount + 1;
	}
	return attachmentIndex;
}

auto Framebuffer::getColorAttachmentFormats() const -> std::vector<VkFormat> {
	std::vector<VkFormat> formats;
	for (const auto att: m_specs.attachments) {
		if (att.format != AttachmentSpecification::Format::Depth32F)
			formats.push_back(internal::attachmentFormatToVulkan(att.format));
	}
	return formats;
}

auto Framebuffer::getAttachmentTexture(const uint32_t iIndex) -> shared<renderer::gpu::Texture2D> {
	if (isMainTarget() || iIndex >= m_specs.attachments.size() || (isMultisampled() && iIndex != 0)) {
		OWL_CORE_WARN_ONCE("Vulkan: Framebuffer '{}' has no attachment {} to sample.", m_specs.debugName, iIndex)
		return nullptr;
	}
	if (m_specs.attachments[iIndex].format == AttachmentSpecification::Format::Depth32F) {
		const auto& image = m_images[attToImgIdx(iIndex)];
		if (!m_depthTexture) {
			m_depthTexture = mkShared<Texture2D>(image.imageView, image.imageSampler, m_specs.size);
			m_depthTexture->setSampledLayout(VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
		}
		m_depthSampled = true;
		// Asked after the unbind of the framebuffer: its depth leaves the attachment layout now.
		if (auto& vkh = internal::VulkanHandler::get();
			vkh.getCurrentFramebuffer() != this && image.layout == VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL)
			vkh.recordTransfer([this](VkCommandBuffer iCmd) -> void { recordDepthForSampling(iCmd); });
		return m_depthTexture;
	}
	if (m_attachmentTextures.size() <= iIndex)
		m_attachmentTextures.resize(iIndex + 1);
	auto& texture = m_attachmentTextures[iIndex];
	if (!texture) {
		const auto& image = isMultisampled() ? m_resolve : m_images[attToImgIdx(iIndex)];
		texture = mkShared<Texture2D>(image.imageView, image.imageSampler, m_specs.size);
	}
	return texture;
}

auto Framebuffer::copyAttachmentToCube(const uint32_t iIndex, renderer::gpu::TextureCube& ioTarget,
									   const uint32_t iFace, const uint32_t iLevel) -> bool {
	if (isMainTarget() || isMultisampled() ||
		!renderer::gpu::Framebuffer::copyAttachmentToCube(iIndex, ioTarget, iFace, iLevel))
		return false;
	auto& vkd = internal::Descriptors::get();
	const auto cubeId = static_cast<uint32_t>(ioTarget.getRendererId());
	if (!vkd.isTextureRegistered(cubeId)) {
		OWL_CORE_WARN("Vulkan: Framebuffer '{}' copies into a cube that has no image.", m_specs.debugName)
		return false;
	}
	auto& source = m_images[attToImgIdx(iIndex)];
	auto& cube = vkd.getTextureData(cubeId);
	internal::VulkanHandler::get().recordTransfer([&source, &cube, iFace, iLevel,
												   size = m_specs.size](VkCommandBuffer iCmd) -> void {
		constexpr VkPipelineStageFlags stages =
				VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
		constexpr VkAccessFlags access = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
		internal::imageBarrier(iCmd, source.image, VK_IMAGE_ASPECT_COLOR_BIT, source.layout,
							   VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, stages, access, VK_PIPELINE_STAGE_TRANSFER_BIT,
							   VK_ACCESS_TRANSFER_READ_BIT);
		internal::imageBarrier(iCmd, cube.textureImage, VK_IMAGE_ASPECT_COLOR_BIT,
							   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
							   VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT,
							   VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, cube.mipLevels,
							   renderer::gpu::TextureCube::g_faceCount);
		const VkImageCopy region{.srcSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
													.mipLevel = 0,
													.baseArrayLayer = 0,
													.layerCount = 1},
								 .srcOffset = {0, 0, 0},
								 .dstSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
													.mipLevel = iLevel,
													.baseArrayLayer = iFace,
													.layerCount = 1},
								 .dstOffset = {0, 0, 0},
								 .extent = {.width = size.x(), .height = size.y(), .depth = 1}};
		vkCmdCopyImage(iCmd, source.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, cube.textureImage,
					   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
		internal::imageBarrier(iCmd, source.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
							   source.layout, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT, stages,
							   access);
		internal::imageBarrier(iCmd, cube.textureImage, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
							   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_TRANSFER_BIT,
							   VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
							   VK_ACCESS_SHADER_READ_BIT, cube.mipLevels, renderer::gpu::TextureCube::g_faceCount);
	});
	return true;
}

void Framebuffer::copyAttachment(const uint32_t iIndex, renderer::gpu::Framebuffer& ioTarget) {
	auto* const target = dynamic_cast<Framebuffer*>(&ioTarget);
	if (target == nullptr || target->isMainTarget() || isMainTarget() || isMultisampled() || target->isMultisampled() ||
		target->m_specs.size != m_specs.size || iIndex >= m_specs.attachments.size() ||
		iIndex >= target->m_specs.attachments.size() ||
		target->m_specs.attachments[iIndex].format != m_specs.attachments[iIndex].format) {
		OWL_CORE_WARN_ONCE("Vulkan: Framebuffer '{}' cannot copy attachment {} to an unmatched framebuffer.",
						   m_specs.debugName, iIndex)
		return;
	}
	const bool depth = m_specs.attachments[iIndex].format == AttachmentSpecification::Format::Depth32F;
	auto& source = m_images[attToImgIdx(iIndex)];
	auto& destination = target->m_images[target->attToImgIdx(iIndex)];
	internal::VulkanHandler::get().recordTransfer([&source, &destination, depth,
												   size = m_specs.size](VkCommandBuffer iCmd) -> void {
		const VkImageAspectFlags aspect = depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
		// A depth never drawn yet is taken as in the attachment layout, where a render pass leaves it.
		const auto tracked = [depth](const VkImageLayout iLayout) -> VkImageLayout {
			return depth && iLayout == VK_IMAGE_LAYOUT_UNDEFINED ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL
																 : iLayout;
		};
		const VkImageLayout sourceLayout = tracked(source.layout);
		const VkImageLayout destinationLayout = tracked(destination.layout);
		constexpr VkPipelineStageFlags stages =
				VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
				VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
				VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
		constexpr VkAccessFlags access = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
										 VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
										 VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
		internal::imageBarrier(iCmd, source.image, aspect, sourceLayout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, stages,
							   access, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
		internal::imageBarrier(iCmd, destination.image, aspect, destinationLayout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
							   stages, access, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
		const VkImageSubresourceLayers layers{.aspectMask = aspect,
											  .mipLevel = 0,
											  .baseArrayLayer = 0,
											  .layerCount = 1};
		const VkImageCopy region{.srcSubresource = layers,
								 .srcOffset = {0, 0, 0},
								 .dstSubresource = layers,
								 .dstOffset = {0, 0, 0},
								 .extent = {.width = size.x(), .height = size.y(), .depth = 1}};
		vkCmdCopyImage(iCmd, source.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, destination.image,
					   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
		internal::imageBarrier(iCmd, source.image, aspect, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, sourceLayout,
							   VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT, stages, access);
		internal::imageBarrier(iCmd, destination.image, aspect, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, destinationLayout,
							   VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, stages, access);
	});
}

auto Framebuffer::getPipelineFamily() const -> uint64_t {
	uint64_t family = 0;
	for (const auto& attachment: m_specs.attachments)
		family = family * 31 + static_cast<uint64_t>(internal::attachmentFormatToVulkan(attachment.format));
	if (isMultisampled())
		family = family * 31 + static_cast<uint64_t>(m_sampleCount);
	return family;
}

auto Framebuffer::getColorAttachmentRendererId(const uint32_t iIndex) const -> uint64_t {
	if (isMultisampled())
		return reinterpret_cast<uint64_t>(m_resolve.descriptorSet);
	return reinterpret_cast<uint64_t>(m_images[imgIdxToAtt(iIndex)].descriptorSet);
}

void Framebuffer::createDescriptorSets() {
	const auto& pool = internal::Descriptors::get().getSingleImageDescriptorPool();
	const auto& core = internal::VulkanCore::get();
	const VkSamplerCreateInfo samplerInfo{.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
										  .pNext = nullptr,
										  .flags = {},
										  .magFilter = VK_FILTER_LINEAR,
										  .minFilter = VK_FILTER_LINEAR,
										  .mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR,
										  .addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT,
										  .addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT,
										  .addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT,
										  .mipLodBias = {},
										  .anisotropyEnable = VK_TRUE,
										  .maxAnisotropy = core.getMaxSamplerAnisotropy(),
										  .compareEnable = VK_FALSE,
										  .compareOp = VK_COMPARE_OP_ALWAYS,
										  .minLod = -1000,
										  .maxLod = 1000,
										  .borderColor = VK_BORDER_COLOR_INT_TRANSPARENT_BLACK,
										  .unnormalizedCoordinates = VK_FALSE};
	// ImGui >= 1.92.9 binds its own sampler: the texture id is a sampled-image set.
	static constexpr VkDescriptorSetLayoutBinding imageLayoutBinding{.binding = 0,
																	 .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
																	 .descriptorCount = 1,
																	 .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
																	 .pImmutableSamplers = nullptr};
	constexpr VkDescriptorSetLayoutCreateInfo layoutCi{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
													   .pNext = nullptr,
													   .flags = {},
													   .bindingCount = 1,
													   .pBindings = &imageLayoutBinding};
	// A multisampled framebuffer samples its resolve only.
	std::vector<std::pair<Image*, AttachmentSpecification::Format>> sampled;
	if (isMultisampled() && m_resolve.image != nullptr)
		sampled.emplace_back(&m_resolve, m_specs.attachments.front().format);
	for (uint32_t imgIdx = 0; imgIdx < m_images.size() && !isMultisampled(); ++imgIdx) {
		if (const auto format = m_specs.attachments[imgIdxToAtt(imgIdx)].format;
			format != AttachmentSpecification::Format::Depth32F)
			sampled.emplace_back(&m_images[imgIdx], format);
	}
	// A sampled depth is read texel for texel, never compared: a nearest sampler, no set (ImGui never shows it).
	if (const size_t depth = depthImageIndex(); !isMultisampled() && depth < m_images.size()) {
		VkSamplerCreateInfo depthSampler = samplerInfo;
		depthSampler.magFilter = VK_FILTER_NEAREST;
		depthSampler.minFilter = VK_FILTER_NEAREST;
		depthSampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
		depthSampler.anisotropyEnable = VK_FALSE;
		depthSampler.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
		depthSampler.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
		depthSampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
		if (const VkResult result =
					vkCreateSampler(core.getLogicalDevice(), &depthSampler, nullptr, &m_images[depth].imageSampler);
			result != VK_SUCCESS) {
			OWL_CORE_ERROR("Vulkan: Cannot create the depth sampler ({}).", internal::resultString(result))
		}
	}
	for (const auto& [image, format]: sampled) {
		auto& img = *image;
		// Data attachments (ids, shadow depths) are read texel for texel: nearest, which every format supports.
		const bool data = format == AttachmentSpecification::Format::RedInteger ||
						  format == AttachmentSpecification::Format::RedFloat;
		VkSamplerCreateInfo imageSamplerInfo = samplerInfo;
		if (data) {
			imageSamplerInfo.magFilter = VK_FILTER_NEAREST;
			imageSamplerInfo.minFilter = VK_FILTER_NEAREST;
			imageSamplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
			imageSamplerInfo.anisotropyEnable = VK_FALSE;
			imageSamplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
			imageSamplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
			imageSamplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
		}
		if (const VkResult result =
					vkCreateSampler(core.getLogicalDevice(), &imageSamplerInfo, nullptr, &img.imageSampler);
			result != VK_SUCCESS) {
			OWL_CORE_ERROR("Vulkan: Cannot create the texture sampler ({}).", internal::resultString(result))
		}
		if (const auto result =
					vkCreateDescriptorSetLayout(core.getLogicalDevice(), &layoutCi, nullptr, &img.descriptorSetLayout);
			result != VK_SUCCESS) {
			OWL_CORE_ERROR("Vulkan: Cannot create the texture descriptor set layout ({}).",
						   internal::resultString(result))
		}
		const VkDescriptorSetAllocateInfo allocInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
													.pNext = nullptr,
													.descriptorPool = pool,
													.descriptorSetCount = 1,
													.pSetLayouts = &img.descriptorSetLayout};
		if (const auto result = vkAllocateDescriptorSets(core.getLogicalDevice(), &allocInfo, &img.descriptorSet);
			result != VK_SUCCESS) {
			OWL_CORE_ERROR("Vulkan: Cannot allocate the texture descriptor sets ({}).", internal::resultString(result))
		}
		const VkDescriptorImageInfo info{.sampler = img.imageSampler,
										 .imageView = img.imageView,
										 .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
		const VkWriteDescriptorSet wrt{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
									   .pNext = nullptr,
									   .dstSet = img.descriptorSet,
									   .dstBinding = 0,
									   .dstArrayElement = 0,
									   .descriptorCount = 1,
									   .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
									   .pImageInfo = &info,
									   .pBufferInfo = nullptr,
									   .pTexelBufferView = nullptr};
		vkUpdateDescriptorSets(core.getLogicalDevice(), 1, &wrt, 0, nullptr);
	}
}


}// namespace owl::renderer::gpu::vulkan
