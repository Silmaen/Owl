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
#endif

namespace owl::renderer::gpu {

#if OWL_WITH_GUI
void initImGuiBackend([[maybe_unused]] RenderDevice& ioDevice) {
	switch (ioDevice.getApi()) {
		case RenderAPI::Type::OpenGL:
#if OWL_WITH_DESKTOP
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
		case RenderAPI::Type::Null:
		case RenderAPI::Type::WebGpu:
			return;
	}
}

void shutdownImGuiBackend([[maybe_unused]] RenderDevice& ioDevice) {
	switch (ioDevice.getApi()) {
		case RenderAPI::Type::OpenGL:
#if OWL_WITH_DESKTOP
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
			return;
	}
}

auto newImGuiFrame([[maybe_unused]] const RenderDevice& iDevice) -> bool {
	switch (iDevice.getApi()) {
		case RenderAPI::Type::OpenGL:
#if OWL_WITH_DESKTOP
			ImGui_ImplOpenGL3_NewFrame();
#endif
			return true;
		case RenderAPI::Type::Vulkan:
#if OWL_WITH_NATIVE_GPU
			ImGui_ImplVulkan_NewFrame();
#endif
			return true;
		case RenderAPI::Type::Null:
		case RenderAPI::Type::WebGpu:
			return false;
	}
	return false;
}

void renderImGui([[maybe_unused]] RenderDevice& ioDevice) {
	switch (ioDevice.getApi()) {
		case RenderAPI::Type::OpenGL:
#if OWL_WITH_DESKTOP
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
		case RenderAPI::Type::Null:
		case RenderAPI::Type::WebGpu:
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
