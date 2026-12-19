/**
 * @file ImGuiBackend.cpp
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "ImGuiBackend.h"

#if OWL_WITH_GUI
#include "RenderPass.h"
#include "core/external/imgui.h"
#include "renderer/gpu/RenderDevice.h"
#if OWL_WITH_NATIVE_GPU
#include "vulkan/internal/FrameProfiler.h"
#include "vulkan/internal/VulkanCore.h"
#include "vulkan/internal/VulkanHandler.h"

#include <vector>
#endif
#if OWL_WITH_WEBGPU
#include "webgpu/Context.h"
#endif
#endif

namespace owl::renderer::gpu {

#if OWL_WITH_GUI
void initImGuiBackend([[maybe_unused]] RenderDevice& ioDevice) {
	switch (ioDevice.getApi()) {
		case RenderAPI::Type::OpenGL:
#if OWL_WITH_DESKTOP && OWL_WITH_NATIVE_GPU
			ImGui_ImplOpenGL3_Init("#version 410");
#endif
			return;
		case RenderAPI::Type::Vulkan:
			{
#if OWL_WITH_NATIVE_GPU
				auto& vkh = vulkan::internal::VulkanHandler::get();
				std::vector<VkFormat> formats;
				ImGui_ImplVulkan_InitInfo info = vkh.toImGuiInfo(formats);
				ImGui_ImplVulkan_Init(&info);
#endif
				return;
			}
		case RenderAPI::Type::WebGpu:
			{
#if OWL_WITH_WEBGPU
				const auto& context = webgpu::Context::get();
				ImGui_ImplWGPU_InitInfo info;
				info.Device = context.device.Get();
				info.RenderTargetFormat = static_cast<WGPUTextureFormat>(context.format);
				ImGui_ImplWGPU_Init(&info);
#endif
				return;
			}
		case RenderAPI::Type::Null:
			return;
	}
}

void shutdownImGuiBackend([[maybe_unused]] RenderDevice& ioDevice) {
	switch (ioDevice.getApi()) {
		case RenderAPI::Type::OpenGL:
#if OWL_WITH_DESKTOP && OWL_WITH_NATIVE_GPU
			ImGui_ImplOpenGL3_Shutdown();
#endif
			return;
		case RenderAPI::Type::Vulkan:
			{
#if OWL_WITH_NATIVE_GPU
				const auto& vkc = vulkan::internal::VulkanCore::get();
				vulkan::internal::FrameProfiler::get().deviceWaitIdle(vkc.getLogicalDevice());
				ImGui_ImplVulkan_Shutdown();
#endif
				return;
			}
		case RenderAPI::Type::Null:
		case RenderAPI::Type::WebGpu:
#if OWL_WITH_WEBGPU
			if (ioDevice.getApi() == RenderAPI::Type::WebGpu)
				ImGui_ImplWGPU_Shutdown();
#endif
			return;
	}
}

auto newImGuiFrame([[maybe_unused]] const RenderDevice& iDevice) -> bool {
	switch (iDevice.getApi()) {
		case RenderAPI::Type::OpenGL:
#if OWL_WITH_DESKTOP && OWL_WITH_NATIVE_GPU
			ImGui_ImplOpenGL3_NewFrame();
#endif
			return true;
		case RenderAPI::Type::Vulkan:
#if OWL_WITH_NATIVE_GPU
			ImGui_ImplVulkan_NewFrame();
#endif
			return true;
		case RenderAPI::Type::WebGpu:
#if OWL_WITH_WEBGPU
			ImGui_ImplWGPU_NewFrame();
#endif
			return true;
		case RenderAPI::Type::Null:
			return false;
	}
	return false;
}

void renderImGui([[maybe_unused]] RenderDevice& ioDevice) {
	switch (ioDevice.getApi()) {
		case RenderAPI::Type::OpenGL:
#if OWL_WITH_DESKTOP && OWL_WITH_NATIVE_GPU
			ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
#endif
			return;
		case RenderAPI::Type::Vulkan:
			{
#if OWL_WITH_NATIVE_GPU
				beginRenderPass(ioDevice);
				nextSubpass(ioDevice);
				if (VkCommandBuffer cmd = vulkan::internal::VulkanHandler::get().getRenderPassCommandBuffer();
					cmd != VK_NULL_HANDLE)
					ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), cmd);
				else
					OWL_CORE_FRAME_TRACE("UiLayer: ImGui submission skipped (no swapchain image this frame).")
#endif
				return;
			}
		case RenderAPI::Type::WebGpu:
			{
#if OWL_WITH_WEBGPU
				// Its own pass over the canvas, after the draws of the frame: the overlay keeps what they drew.
				const auto& context = webgpu::Context::get();
				if (context.frameView == nullptr)
					return;
				const wgpu::RenderPassColorAttachment color{.view = context.frameView,
															.loadOp = wgpu::LoadOp::Load,
															.storeOp = wgpu::StoreOp::Store};
				const wgpu::RenderPassDescriptor descriptor{.colorAttachmentCount = 1, .colorAttachments = &color};
				const wgpu::CommandEncoder encoder = context.device.CreateCommandEncoder();
				const wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&descriptor);
				ImGui_ImplWGPU_RenderDrawData(ImGui::GetDrawData(), pass.Get());
				pass.End();
				const wgpu::CommandBuffer commands = encoder.Finish();
				context.queue.Submit(1, &commands);
#endif
				return;
			}
		case RenderAPI::Type::Null:
			return;
	}
}
#else
void initImGuiBackend([[maybe_unused]] RenderDevice& ioDevice) {}

void shutdownImGuiBackend([[maybe_unused]] RenderDevice& ioDevice) {}

auto newImGuiFrame([[maybe_unused]] const RenderDevice& iDevice) -> bool { return false; }

void renderImGui([[maybe_unused]] RenderDevice& ioDevice) {}
#endif

}// namespace owl::renderer::gpu
