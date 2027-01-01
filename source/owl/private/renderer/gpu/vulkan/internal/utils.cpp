/**
 * @file utils.cpp
 * @author Silmaen
 * @date 19/03/2024
 * Copyright (c) 2024 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "utils.h"

#include "VulkanCore.h"
#include "VulkanHandler.h"

#include <algorithm>
#include <cstdint>
#include <cstring>

namespace owl::renderer::gpu::vulkan::internal {

auto attachmentFormatToVulkan(const AttachmentSpecification::Format& iFormat) -> VkFormat {
	switch (iFormat) {
		case AttachmentSpecification::Format::None:
			return VK_FORMAT_UNDEFINED;
		case AttachmentSpecification::Format::Depth32F:
			return VK_FORMAT_D32_SFLOAT;
		case AttachmentSpecification::Format::Rgba8:
			return VK_FORMAT_R8G8B8A8_UNORM;
		case AttachmentSpecification::Format::RedInteger:
			return VK_FORMAT_R32_SINT;
		case AttachmentSpecification::Format::Surface:
			return VulkanCore::get().getSurfaceFormat().format;
		case AttachmentSpecification::Format::Rgba16F:
			return VK_FORMAT_R16G16B16A16_SFLOAT;
		case AttachmentSpecification::Format::RedFloat:
			return VK_FORMAT_R32_SFLOAT;
	}
	return VK_FORMAT_UNDEFINED;
}

auto attachmentFormatToAspect(const AttachmentSpecification::Format& iFormat) -> VkImageAspectFlags {
	switch (iFormat) {
		case AttachmentSpecification::Format::None:
		case AttachmentSpecification::Format::Rgba8:
		case AttachmentSpecification::Format::RedInteger:
		case AttachmentSpecification::Format::Surface:
		case AttachmentSpecification::Format::Rgba16F:
		case AttachmentSpecification::Format::RedFloat:
			return VK_IMAGE_ASPECT_COLOR_BIT;
		case AttachmentSpecification::Format::Depth32F:
			return VK_IMAGE_ASPECT_DEPTH_BIT;
	}
	return VK_IMAGE_ASPECT_COLOR_BIT;
}

auto attachmentFormatToSize(const AttachmentSpecification::Format& iFormat) -> uint32_t {
	switch (iFormat) {
		case AttachmentSpecification::Format::Depth32F:
		case AttachmentSpecification::Format::Rgba8:
		case AttachmentSpecification::Format::RedInteger:
		case AttachmentSpecification::Format::Surface:
		case AttachmentSpecification::Format::RedFloat:
			return 4;
		case AttachmentSpecification::Format::Rgba16F:
			return 8;
		case AttachmentSpecification::Format::None:
			return 1;
	}
	return 1;
}

auto attachmentTilingToVulkan(const AttachmentSpecification::Tiling& iTiling) -> VkImageTiling {
	switch (iTiling) {
		case AttachmentSpecification::Tiling::Linear:
			return VK_IMAGE_TILING_LINEAR;
		case AttachmentSpecification::Tiling::Optimal:
			return VK_IMAGE_TILING_OPTIMAL;
	}
	return VK_IMAGE_TILING_OPTIMAL;
}

auto createBuffer(const VkDeviceSize iSize, const VkBufferUsageFlags iUsage, const MemoryUsage iMemory,
				  const std::string_view iName) -> AllocatedBuffer {
	return MemoryAllocator::get().createBuffer(iSize, iUsage, iMemory, iName);
}

void freeBuffer(AllocatedBuffer& ioBuffer) { MemoryAllocator::get().destroyBuffer(ioBuffer); }

void releaseBuffer(AllocatedBuffer& ioBuffer) {
	if (ioBuffer.buffer == nullptr)
		return;
	VulkanHandler::get().deferRelease(
			[buffer = ioBuffer]() mutable -> void { MemoryAllocator::get().destroyBuffer(buffer); });
	ioBuffer = {};
}

void writeMapped(const AllocatedBuffer& iBuffer, const void* iData, const size_t iSize, const size_t iOffset) {
	if (iBuffer.mapped == nullptr || iData == nullptr || iSize == 0 || iOffset + iSize > iBuffer.size)
		return;

	OWL_DIAG_PUSH
	OWL_DIAG_DISABLE_CLANG16("-Wunsafe-buffer-usage")
	OWL_DIAG_DISABLE_CLANG20("-Wunsafe-buffer-usage-in-libc-call")
	memcpy(static_cast<uint8_t*>(iBuffer.mapped) + iOffset, iData, iSize);
	OWL_DIAG_POP
}

void uploadToDeviceBuffer(VkBuffer iDestination, const void* iData, const VkDeviceSize iSize,
						  const VkDeviceSize iOffset) {
	if (iDestination == nullptr || iData == nullptr || iSize == 0)
		return;
	auto& vkh = VulkanHandler::get();
	if (vkh.isRecording()) {
		const auto slice = vkh.allocateTransient(iSize);
		if (slice.data == nullptr)
			return;

		OWL_DIAG_PUSH
		OWL_DIAG_DISABLE_CLANG20("-Wunsafe-buffer-usage-in-libc-call")
		memcpy(slice.data, iData, iSize);
		OWL_DIAG_POP

		vkh.recordBufferTransfer(
				{.buffer = iDestination, .offset = iOffset, .size = iSize},
				[&slice, iDestination, iSize, iOffset](VkCommandBuffer iCmd) -> void {
					const VkBufferCopy region{.srcOffset = slice.offset, .dstOffset = iOffset, .size = iSize};
					vkCmdCopyBuffer(iCmd, slice.buffer, iDestination, 1, &region);
				});
		return;
	}
	auto staging = createBuffer(iSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryUsage::Upload, "staging");
	if (staging.buffer == nullptr)
		return;
	writeMapped(staging, iData, iSize);
	vkh.recordBufferTransfer({.buffer = iDestination, .offset = iOffset, .size = iSize},
							 [&staging, iDestination, iSize, iOffset](VkCommandBuffer iCmd) -> void {
								 const VkBufferCopy region{.srcOffset = 0, .dstOffset = iOffset, .size = iSize};
								 vkCmdCopyBuffer(iCmd, staging.buffer, iDestination, 1, &region);
							 });
	freeBuffer(staging);
}

namespace {
constexpr VkPipelineStageFlags2 g_shaderStages = VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT |
												 VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT |
												 VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
constexpr VkPipelineStageFlags2 g_depthStages =
		VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;

// VkImageLayout has some thirty values: the layouts Owl never transitions to fall to the default, no access or stage.
OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wswitch-enum")
constexpr auto layoutToAccFlag(const VkImageLayout& iLayout) -> VkAccessFlags2 {
	switch (iLayout) {
		case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
			return VK_ACCESS_2_TRANSFER_WRITE_BIT;
		case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:
			return VK_ACCESS_2_TRANSFER_READ_BIT;
		case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
			return VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
		case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
			return VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
		case VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL:
			return VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
		case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
			return VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
		case VK_IMAGE_LAYOUT_GENERAL:
			return VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT |
				   VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT;
		default:
			return VK_ACCESS_2_NONE;
	}
}

// The stages that use an image in a layout: a transition waits for them and makes its result visible to them.
constexpr auto layoutToStgFlag(const VkImageLayout& iLayout) -> VkPipelineStageFlags2 {
	switch (iLayout) {
		case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
		case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:
			return VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
		case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
			return VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
		case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
			return g_depthStages;
		case VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL:
			return g_depthStages | g_shaderStages;
		case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
			return g_shaderStages;
		case VK_IMAGE_LAYOUT_GENERAL:
			return g_shaderStages | VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
		default:
			return VK_PIPELINE_STAGE_2_NONE;
	}
}
OWL_DIAG_POP

void recordImageBarrier(VkCommandBuffer iCmd, const VkImageMemoryBarrier2& iBarrier) {
	const VkDependencyInfo dependency{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
									  .pNext = nullptr,
									  .dependencyFlags = 0,
									  .memoryBarrierCount = 0,
									  .pMemoryBarriers = nullptr,
									  .bufferMemoryBarrierCount = 0,
									  .pBufferMemoryBarriers = nullptr,
									  .imageMemoryBarrierCount = 1,
									  .pImageMemoryBarriers = &iBarrier};
	vkCmdPipelineBarrier2(iCmd, &dependency);
}
}// namespace

void imageBarrier(VkCommandBuffer iCmd, VkImage iImage, const VkImageAspectFlags iAspect,
				  const VkImageLayout iOldLayout, const VkImageLayout iNewLayout, const VkPipelineStageFlags2 iSrcStage,
				  const VkAccessFlags2 iSrcAccess, const VkPipelineStageFlags2 iDstStage,
				  const VkAccessFlags2 iDstAccess, const uint32_t iLevelCount, const uint32_t iLayerCount) {
	recordImageBarrier(iCmd, {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
							  .pNext = nullptr,
							  .srcStageMask = iSrcStage,
							  .srcAccessMask = iSrcAccess,
							  .dstStageMask = iDstStage,
							  .dstAccessMask = iDstAccess,
							  .oldLayout = iOldLayout,
							  .newLayout = iNewLayout,
							  .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
							  .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
							  .image = iImage,
							  .subresourceRange = {.aspectMask = iAspect,
												   .baseMipLevel = 0,
												   .levelCount = iLevelCount,
												   .baseArrayLayer = 0,
												   .layerCount = iLayerCount}});
}

void transitionImageLayout(VkCommandBuffer iCmd, VkImage iImage, const VkImageLayout iOldLayout,
						   const VkImageLayout iNewLayout, const uint32_t iLevelCount, const uint32_t iLayerCount) {
	imageBarrier(iCmd, iImage, VK_IMAGE_ASPECT_COLOR_BIT, iOldLayout, iNewLayout, layoutToStgFlag(iOldLayout),
				 layoutToAccFlag(iOldLayout), layoutToStgFlag(iNewLayout), layoutToAccFlag(iNewLayout), iLevelCount,
				 iLayerCount);
}

void generateMipmaps(VkCommandBuffer iCmd, VkImage iImage, const math::vec2ui& iSize, const uint32_t iLevelCount) {
	const auto levelBarrier = [&](const uint32_t iLevel, const VkImageLayout iOld, const VkImageLayout iNew) -> void {
		recordImageBarrier(iCmd, {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
								  .pNext = nullptr,
								  .srcStageMask = layoutToStgFlag(iOld),
								  .srcAccessMask = layoutToAccFlag(iOld),
								  .dstStageMask = layoutToStgFlag(iNew),
								  .dstAccessMask = layoutToAccFlag(iNew),
								  .oldLayout = iOld,
								  .newLayout = iNew,
								  .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
								  .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
								  .image = iImage,
								  .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
													   .baseMipLevel = iLevel,
													   .levelCount = 1,
													   .baseArrayLayer = 0,
													   .layerCount = 1}});
	};
	auto width = static_cast<int32_t>(iSize.x());
	auto height = static_cast<int32_t>(iSize.y());
	for (uint32_t level = 1; level < iLevelCount; ++level) {
		levelBarrier(level - 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
		const int32_t nextWidth = std::max(width / 2, 1);
		const int32_t nextHeight = std::max(height / 2, 1);
		const VkImageBlit blit{.srcSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
												  .mipLevel = level - 1,
												  .baseArrayLayer = 0,
												  .layerCount = 1},
							   .srcOffsets = {{0, 0, 0}, {width, height, 1}},
							   .dstSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
												  .mipLevel = level,
												  .baseArrayLayer = 0,
												  .layerCount = 1},
							   .dstOffsets = {{0, 0, 0}, {nextWidth, nextHeight, 1}}};
		vkCmdBlitImage(iCmd, iImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, iImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
					   1, &blit, VK_FILTER_LINEAR);
		levelBarrier(level - 1, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
		width = nextWidth;
		height = nextHeight;
	}
	levelBarrier(iLevelCount - 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

void copyBufferToImage(VkCommandBuffer iCmd, VkBuffer iBuffer, VkImage iImage, const math::vec2ui& iSize,
					   const math::vec2i& iOffset) {
	const VkBufferImageCopy region{.bufferOffset = 0,
								   .bufferRowLength = 0,
								   .bufferImageHeight = 0,
								   .imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
														.mipLevel = 0,
														.baseArrayLayer = 0,
														.layerCount = 1},
								   .imageOffset = {iOffset.x(), iOffset.y(), 0},
								   .imageExtent = {iSize.x(), iSize.y(), 1}};
	vkCmdCopyBufferToImage(iCmd, iBuffer, iImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
}

void copyBufferToImageLevel(VkCommandBuffer iCmd, VkBuffer iBuffer, VkImage iImage, const math::vec2ui& iSize,
							const uint32_t iLevel, const VkDeviceSize iBufferOffset) {
	const VkBufferImageCopy region{.bufferOffset = iBufferOffset,
								   .bufferRowLength = 0,
								   .bufferImageHeight = 0,
								   .imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
														.mipLevel = iLevel,
														.baseArrayLayer = 0,
														.layerCount = 1},
								   .imageOffset = {0, 0, 0},
								   .imageExtent = {iSize.x(), iSize.y(), 1}};
	vkCmdCopyBufferToImage(iCmd, iBuffer, iImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
}

void copyImageToBuffer(VkCommandBuffer iCmd, VkImage iImage, VkBuffer iBuffer, const math::vec2ui& iSize,
					   const math::vec2i& iOffset, const VkDeviceSize iBufferOffset) {
	const VkBufferImageCopy region{.bufferOffset = iBufferOffset,
								   .bufferRowLength = 0,
								   .bufferImageHeight = 0,
								   .imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
														.mipLevel = 0,
														.baseArrayLayer = 0,
														.layerCount = 1},
								   .imageOffset = {iOffset.x(), iOffset.y(), 0},
								   .imageExtent = {iSize.x(), iSize.y(), 1}};
	vkCmdCopyImageToBuffer(iCmd, iImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, iBuffer, 1, &region);
}

}// namespace owl::renderer::gpu::vulkan::internal
