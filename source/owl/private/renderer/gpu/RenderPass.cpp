/**
 * @file RenderPass.cpp
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "RenderPass.h"

#include "renderer/gpu/RenderDevice.h"
#if OWL_WITH_NATIVE_GPU
#include "vulkan/internal/VulkanHandler.h"
#endif

namespace owl::renderer::gpu {

void beginRenderPass([[maybe_unused]] const RenderDevice& iDevice) {
#if OWL_WITH_NATIVE_GPU
	if (iDevice.getApi() == RenderAPI::Type::Vulkan)
		vulkan::internal::VulkanHandler::get().beginBatch();
#endif
}

void nextSubpass([[maybe_unused]] const RenderDevice& iDevice) {
#if OWL_WITH_NATIVE_GPU
	if (iDevice.getApi() == RenderAPI::Type::Vulkan)
		vulkan::internal::VulkanHandler::get().nextSubpass();
#endif
}

}// namespace owl::renderer::gpu
