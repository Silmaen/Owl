/**
 * @file VulkanCore.cpp
 * @author Silmaen
 * @date 11/02/2024
 * Copyright (c) 2024 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "VulkanCore.h"

#include "DeviceRequirements.h"
#include "FrameProfiler.h"
#include "MemoryAllocator.h"
#include "PipelineCacheFile.h"
#include "VulkanHandler.h"
#include "app/Application.h"
#include "renderer/gpu/vulkan/GraphContext.h"
#include "utils.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <limits>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace owl::renderer::gpu::vulkan::internal {

namespace {
constexpr VkApplicationInfo g_appInfo = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
										 .pNext = nullptr,
										 .pApplicationName = "Owl",
										 .applicationVersion = {},
										 .pEngineName = "OwlEngine",
										 .engineVersion = {},
										 .apiVersion = VK_API_VERSION_1_3};

auto debugUtilsMessageCallback(const VkDebugUtilsMessageSeverityFlagBitsEXT iMessageSeverity,
							   VkDebugUtilsMessageTypeFlagsEXT,
							   const VkDebugUtilsMessengerCallbackDataEXT* iPCallbackData, void*) -> VkBool32 {
	auto bufferName = VulkanHandler::get().getCurrentFrameBufferName();
	auto frameId = app::Application::get().getTimeStep().getFrameNumber();
	if ((iMessageSeverity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_VERBOSE_BIT_EXT) != 0) {
		OWL_CORE_TRACE("Vulkan: {} [{} {}, frame {} '{}'].", iPCallbackData->pMessage, iPCallbackData->pMessageIdName,
					   iPCallbackData->messageIdNumber, frameId, bufferName)
	} else if ((iMessageSeverity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT) != 0) {
		OWL_CORE_DEBUG("Vulkan: {} [{} {}, frame {} '{}'].", iPCallbackData->pMessage, iPCallbackData->pMessageIdName,
					   iPCallbackData->messageIdNumber, frameId, bufferName)
	} else if ((iMessageSeverity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) != 0) {
		OWL_CORE_WARN("Vulkan: {} [{} {}, frame {} '{}'].", iPCallbackData->pMessage, iPCallbackData->pMessageIdName,
					  iPCallbackData->messageIdNumber, frameId, bufferName)
	} else if ((iMessageSeverity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) != 0) {
		OWL_CORE_ERROR("Vulkan: {} [{} {}, frame {} '{}'].", iPCallbackData->pMessage, iPCallbackData->pMessageIdName,
					   iPCallbackData->messageIdNumber, frameId, bufferName)
	}
	return VK_FALSE;
}

VkDebugUtilsMessengerCreateInfoEXT g_DebugUtilsMessagerCi{
		.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
		.pNext = nullptr,
		.flags = {},
		.messageSeverity =
				VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
		.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
					   VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT,
		.pfnUserCallback = debugUtilsMessageCallback,
		.pUserData = nullptr};
PFN_vkCreateDebugUtilsMessengerEXT g_VkCreateDebugUtilsMessengerExt;
PFN_vkDestroyDebugUtilsMessengerEXT g_VkDestroyDebugUtilsMessengerExt;

auto joinList(const std::vector<std::string>& iItems) -> std::string {
	std::string result;
	for (const auto& item: iItems) {
		if (!result.empty())
			result += ", ";
		result += item;
	}
	return result;
}
}// namespace

// ============= VulkanCore =====================
VulkanCore::VulkanCore() = default;

VulkanCore::~VulkanCore() = default;

void VulkanCore::init(const VulkanConfiguration& iConfiguration) {
	m_config = iConfiguration;
	m_failureReason.clear();
	m_instanceInfo = mkUniq<InstanceInformations>();
	if (!m_instanceInfo->hasMinimalVersion(1, 3)) {
		m_failureReason = std::format("The Vulkan loader offers Vulkan {} only, 1.3 is needed: update the graphics "
									  "driver. Owl Engine uses OpenGL meanwhile.",
									  formatApiVersion(m_instanceInfo->version));
		OWL_CORE_ERROR("Vulkan: The instance version is too old, 1.3 required.")
		m_state = State::Error;
		return;
	}
	createInstance();
	if (m_state == State::Error)
		return;
	if (m_debugMessage) {
		setupDebugging();
		if (m_state == State::Error)
			return;
	}
	auto* const gc = dynamic_cast<GraphContext*>(app::Application::get().getWindow().getGraphContext());
	if (const VkResult result = gc->createSurface(m_instance); result != VK_SUCCESS) {
		OWL_CORE_ERROR("Vulkan: Cannot create the window surface ({}).", resultString(result))
		m_state = State::Error;
		return;
	}
	selectPhysicalDevice();
	if (m_state == State::Error)
		return;
	createLogicalDevice();
	createQueues();
	createCommandPool();
	createPipelineCache();
	if (!MemoryAllocator::get().init(m_instance, m_physicalDevice, m_logicalDevice))
		m_state = State::Error;
	if (isHealthy() && m_state != State::Error)
		m_state = State::Initialized;
}

void VulkanCore::release() {
	if (m_logicalDevice != nullptr)
		FrameProfiler::get().deviceWaitIdle(m_logicalDevice);
	FrameProfiler::get().release();
	releasePipelineCache();
	MemoryAllocator::get().release();
	if (m_commandPool != nullptr) {
		vkDestroyCommandPool(m_logicalDevice, m_commandPool, nullptr);
		OWL_CORE_DEBUG("Vulkan: Command pool destroyed.")
	}
	if (m_logicalDevice != nullptr) {
		vkDestroyDevice(m_logicalDevice, nullptr);
		m_logicalDevice = nullptr;
		OWL_CORE_DEBUG("Vulkan: Logical device destroyed.")
	}
	{
		auto* const gc = dynamic_cast<GraphContext*>(app::Application::get().getWindow().getGraphContext());
		gc->destroySurface(m_instance);
		OWL_CORE_DEBUG("Vulkan: Surface destroyed.")
	}
	if (m_debugUtilsMessenger != nullptr) {
		g_VkDestroyDebugUtilsMessengerExt(m_instance, m_debugUtilsMessenger, nullptr);
		m_debugUtilsMessenger = nullptr;
		OWL_CORE_DEBUG("Vulkan: Debug utils messenger destroyed.")
	}
	vkDestroyInstance(m_instance, nullptr);
	m_instance = nullptr;
	OWL_CORE_DEBUG("Vulkan: Instance destroyed.")
	m_phyProps.reset();
	m_instanceInfo.reset();
}

void VulkanCore::setObjectName(const VkObjectType iType, const uint64_t iHandle, const std::string_view iName) const {
	if (!m_debugMessage || m_logicalDevice == nullptr || iHandle == 0)
		return;

	OWL_DIAG_PUSH
	OWL_DIAG_DISABLE_CLANG17("-Wcast-function-type-strict")
	const auto func = reinterpret_cast<PFN_vkSetDebugUtilsObjectNameEXT>(
			vkGetDeviceProcAddr(m_logicalDevice, "vkSetDebugUtilsObjectNameEXT"));
	OWL_DIAG_POP

	if (func == nullptr)
		return;
	const std::string name{iName};
	const VkDebugUtilsObjectNameInfoEXT info{.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT,
											 .pNext = nullptr,
											 .objectType = iType,
											 .objectHandle = iHandle,
											 .pObjectName = name.c_str()};
	func(m_logicalDevice, &info);
}

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG16("-Wunsafe-buffer-usage")
void VulkanCore::createInstance() {
	// first check for requested Layers
	std::vector<std::string> requestedLayers;
	if (m_config.debugMessage)
		m_debugMessage = true;
	if (m_config.activeValidation) {
		if (!m_instanceInfo->hasLayer("VK_LAYER_KHRONOS_validation")) {
			OWL_CORE_WARN("Vulkan: Validation layers missing, running without them.")
		} else {
			requestedLayers.emplace_back("VK_LAYER_KHRONOS_validation");
			m_hasValidation = true;
			m_debugMessage = true;
			OWL_CORE_INFO("Vulkan: Validation layers enabled.")
		}
	}
	if (!m_instanceInfo->hasLayers(requestedLayers)) {
		OWL_CORE_ERROR("Vulkan: Missing mandatory instance layers.")
		m_state = State::Error;
		return;
	}
	// second check for requested Extensions.
	std::vector<std::string> requestedExtensions;
	{
		std::set<const char*> uniqueExtensions;
		for (const char* extension: GraphContext::getRequiredInstanceExtensions()) uniqueExtensions.emplace(extension);
		if (m_debugMessage) {
			uniqueExtensions.emplace(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
		}
		requestedExtensions.assign(uniqueExtensions.begin(), uniqueExtensions.end());
	}
	if (!m_instanceInfo->hasExtensions(requestedExtensions)) {
		OWL_CORE_ERROR("Vulkan: Missing mandatory instance extensions.")
		m_state = State::Error;
		return;
	}
	// Creation.
	std::vector<const char*> layers;
	layers.reserve(requestedLayers.size());
	for (const auto& layer: requestedLayers) layers.emplace_back(layer.c_str());
	std::vector<const char*> extensions;
	extensions.reserve(requestedExtensions.size());
	for (const auto& extension: requestedExtensions) extensions.emplace_back(extension.c_str());

	VkInstanceCreateInfo instanceCi{.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
									.pNext = m_hasValidation ? &g_DebugUtilsMessagerCi : nullptr,
									.flags = {},
									.pApplicationInfo = &g_appInfo,
									.enabledLayerCount = static_cast<uint32_t>(layers.size()),
									.ppEnabledLayerNames = layers.empty() ? nullptr : layers.data(),
									.enabledExtensionCount = static_cast<uint32_t>(extensions.size()),
									.ppEnabledExtensionNames = extensions.empty() ? nullptr : extensions.data()};
	VkResult result = vkCreateInstance(&instanceCi, nullptr, &m_instance);
	bool second = false;
	if (result == VK_ERROR_LAYER_NOT_PRESENT) {
		OWL_CORE_WARN("Vulkan: A layer cannot be loaded, the instance creation is retried without layers.")
		second = true;
		instanceCi.ppEnabledLayerNames = nullptr;
		instanceCi.enabledLayerCount = 0;
		result = vkCreateInstance(&instanceCi, nullptr, &m_instance);
	}
	if (result != VK_SUCCESS) {
		if (second)
			OWL_CORE_ERROR("Vulkan: Cannot create the instance, even without layers ({}).", resultString(result))
		else
			OWL_CORE_ERROR("Vulkan: Cannot create the instance ({}).", resultString(result))
		m_state = State::Error;
	}
}
OWL_DIAG_POP

auto VulkanCore::isHealthy() const -> bool {
	return m_instance != nullptr && m_physicalDevice != nullptr && m_logicalDevice != nullptr &&
		   m_graphicQueue != nullptr && m_presentQueue != nullptr;
}

void VulkanCore::selectPhysicalDevice() {
	const auto devices = enumerateDevices(m_instance);
	for (const auto& device: devices) {
		if (const auto missing = getMissingRequirements(device.getSupport()); !missing.empty()) {
			OWL_CORE_DEBUG("Vulkan: Device '{}' (Vulkan {}) skipped, missing: {}.", device.properties.deviceName,
						   formatApiVersion(device.properties.apiVersion), joinList(missing))
			continue;
		}
		m_phyProps = mkUniq<PhysicalDeviceCapabilities>(device);
		break;
	}
	if (!m_phyProps) {
		if (devices.empty()) {
			m_failureReason = "No Vulkan graphics device found: update the graphics driver. Owl Engine uses OpenGL "
							  "meanwhile.";
		} else {
			const auto& device = devices.front();
			m_failureReason = getUnsuitableDeviceNotice({.name = device.properties.deviceName,
														 .vendorId = device.properties.vendorID,
														 .driverVersion = device.properties.driverVersion,
														 .apiVersion = device.properties.apiVersion},
														getMissingRequirements(device.getSupport()));
		}
		OWL_CORE_ERROR("Vulkan: No suitable device among {} (Vulkan {} and the features of renderer.md needed).",
					   devices.size(), formatApiVersion(g_RequiredDeviceApiVersion))
		m_state = State::Error;
		return;
	}
	m_physicalDevice = m_phyProps->device;
	OWL_CORE_INFO("Vulkan: Using {}.", m_phyProps->getVersionString())
}

void VulkanCore::createLogicalDevice() {
	std::vector<VkDeviceQueueCreateInfo> deviceQueuesCi;
	constexpr float queuePriority = 1.0f;
	for (const uint32_t queue: std::set{m_phyProps->graphicQueueIndex, m_phyProps->presentQueueIndex}) {
		deviceQueuesCi.push_back({.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
								  .pNext = nullptr,
								  .flags = {},
								  .queueFamilyIndex = queue,
								  .queueCount = 1,
								  .pQueuePriorities = &queuePriority});
	}
	std::vector<const char*> layerNames = {};
	if (m_hasValidation)
		layerNames.emplace_back("VK_LAYER_KHRONOS_validation");
	const std::vector extensionNames = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
	VkPhysicalDeviceVulkan11Features features11{};
	features11.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
	features11.shaderDrawParameters = VK_TRUE;
	VkPhysicalDeviceVulkan13Features features13{};
	features13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
	features13.pNext = &features11;
	features13.shaderDemoteToHelperInvocation = VK_TRUE;
	features13.synchronization2 = VK_TRUE;
	VkPhysicalDeviceVulkan12Features features12{};
	features12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
	features12.pNext = &features13;
	features12.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
	m_drawIndirectCount = m_phyProps->features12.drawIndirectCount == VK_TRUE;
	features12.drawIndirectCount = m_drawIndirectCount ? VK_TRUE : VK_FALSE;
	m_textureCompressionBc = m_phyProps->features.textureCompressionBC == VK_TRUE;
	m_textureCompressionAstc = m_phyProps->features.textureCompressionASTC_LDR == VK_TRUE;
	const VkPhysicalDeviceFeatures features = {.robustBufferAccess = VK_FALSE,
											   .fullDrawIndexUint32 = VK_FALSE,
											   .imageCubeArray = VK_FALSE,
											   .independentBlend = VK_TRUE,
											   .geometryShader = VK_FALSE,
											   .tessellationShader = VK_FALSE,
											   .sampleRateShading = VK_FALSE,
											   .dualSrcBlend = VK_FALSE,
											   .logicOp = VK_FALSE,
											   .multiDrawIndirect = VK_FALSE,
											   .drawIndirectFirstInstance = VK_FALSE,
											   .depthClamp = VK_FALSE,
											   .depthBiasClamp = VK_FALSE,
											   .fillModeNonSolid = VK_FALSE,
											   .depthBounds = VK_FALSE,
											   .wideLines = VK_TRUE,
											   .largePoints = VK_FALSE,
											   .alphaToOne = VK_FALSE,
											   .multiViewport = VK_FALSE,
											   .samplerAnisotropy = VK_TRUE,
											   .textureCompressionETC2 = VK_FALSE,
											   .textureCompressionASTC_LDR =
													   m_textureCompressionAstc ? VK_TRUE : VK_FALSE,
											   .textureCompressionBC = m_textureCompressionBc ? VK_TRUE : VK_FALSE,
											   .occlusionQueryPrecise = VK_FALSE,
											   .pipelineStatisticsQuery = VK_FALSE,
											   .vertexPipelineStoresAndAtomics = VK_FALSE,
											   .fragmentStoresAndAtomics = VK_FALSE,
											   .shaderTessellationAndGeometryPointSize = VK_FALSE,
											   .shaderImageGatherExtended = VK_FALSE,
											   .shaderStorageImageExtendedFormats = VK_FALSE,
											   .shaderStorageImageMultisample = VK_FALSE,
											   .shaderStorageImageReadWithoutFormat = VK_FALSE,
											   .shaderStorageImageWriteWithoutFormat = VK_FALSE,
											   .shaderUniformBufferArrayDynamicIndexing = VK_FALSE,
											   .shaderSampledImageArrayDynamicIndexing = VK_FALSE,
											   .shaderStorageBufferArrayDynamicIndexing = VK_FALSE,
											   .shaderStorageImageArrayDynamicIndexing = VK_FALSE,
											   .shaderClipDistance = VK_FALSE,
											   .shaderCullDistance = VK_FALSE,
											   .shaderFloat64 = VK_FALSE,
											   .shaderInt64 = VK_FALSE,
											   .shaderInt16 = VK_FALSE,
											   .shaderResourceResidency = VK_FALSE,
											   .shaderResourceMinLod = VK_FALSE,
											   .sparseBinding = VK_FALSE,
											   .sparseResidencyBuffer = VK_FALSE,
											   .sparseResidencyImage2D = VK_FALSE,
											   .sparseResidencyImage3D = VK_FALSE,
											   .sparseResidency2Samples = VK_FALSE,
											   .sparseResidency4Samples = VK_FALSE,
											   .sparseResidency8Samples = VK_FALSE,
											   .sparseResidency16Samples = VK_FALSE,
											   .sparseResidencyAliased = VK_FALSE,
											   .variableMultisampleRate = VK_FALSE,
											   .inheritedQueries = VK_FALSE};
	const VkDeviceCreateInfo deviceCi{.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
									  .pNext = &features12,
									  .flags = {},
									  .queueCreateInfoCount = static_cast<uint32_t>(deviceQueuesCi.size()),
									  .pQueueCreateInfos = deviceQueuesCi.data(),
									  .enabledLayerCount = static_cast<uint32_t>(layerNames.size()),
									  .ppEnabledLayerNames = layerNames.data(),
									  .enabledExtensionCount = static_cast<uint32_t>(extensionNames.size()),
									  .ppEnabledExtensionNames = extensionNames.data(),
									  .pEnabledFeatures = &features};
	if (const VkResult result = vkCreateDevice(m_physicalDevice, &deviceCi, nullptr, &m_logicalDevice);
		result != VK_SUCCESS) {
		m_state = State::Error;

		OWL_CORE_ERROR("Vulkan: Cannot create the logical device ({}).", resultString(result))
	}
}

namespace {
auto identityOf(const VkPhysicalDeviceProperties& iProperties) -> PipelineCacheIdentity {
	PipelineCacheIdentity identity{.vendorId = iProperties.vendorID, .deviceId = iProperties.deviceID, .uuid = {}};
	std::ranges::copy(iProperties.pipelineCacheUUID, identity.uuid.begin());
	return identity;
}
}// namespace

void VulkanCore::createPipelineCache() {
	if (m_logicalDevice == nullptr || !m_phyProps)
		return;
	const auto data = readPipelineCacheFile(getPipelineCachePath(), identityOf(m_phyProps->properties));
	const VkPipelineCacheCreateInfo info{.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO,
										 .pNext = nullptr,
										 .flags = {},
										 .initialDataSize = data.size(),
										 .pInitialData = data.empty() ? nullptr : data.data()};
	if (const VkResult result = vkCreatePipelineCache(m_logicalDevice, &info, nullptr, &m_pipelineCache);
		result != VK_SUCCESS) {
		OWL_CORE_WARN("Vulkan: Cannot create the pipeline cache ({}), pipelines are built from scratch.",
					  resultString(result))
		m_pipelineCache = nullptr;
		return;
	}
	OWL_CORE_DEBUG("Vulkan: Pipeline cache created ({} bytes read).", data.size())
}

void VulkanCore::releasePipelineCache() {
	if (m_pipelineCache == nullptr || m_logicalDevice == nullptr)
		return;
	size_t size = 0;
	if (vkGetPipelineCacheData(m_logicalDevice, m_pipelineCache, &size, nullptr) == VK_SUCCESS && size > 0) {
		std::vector<uint8_t> data(size);
		if (vkGetPipelineCacheData(m_logicalDevice, m_pipelineCache, &size, data.data()) == VK_SUCCESS) {
			data.resize(size);
			std::ignore = writePipelineCacheFile(getPipelineCachePath(), data);
		}
	}
	vkDestroyPipelineCache(m_logicalDevice, m_pipelineCache, nullptr);
	m_pipelineCache = nullptr;
}

void VulkanCore::setupDebugging() {

	OWL_DIAG_PUSH
	OWL_DIAG_DISABLE_CLANG17("-Wcast-function-type-strict")
	g_VkCreateDebugUtilsMessengerExt = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
			vkGetInstanceProcAddr(m_instance, "vkCreateDebugUtilsMessengerEXT"));
	g_VkDestroyDebugUtilsMessengerExt = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
			vkGetInstanceProcAddr(m_instance, "vkDestroyDebugUtilsMessengerEXT"));
	OWL_DIAG_POP

	if (const VkResult result =
				g_VkCreateDebugUtilsMessengerExt(m_instance, &g_DebugUtilsMessagerCi, nullptr, &m_debugUtilsMessenger);
		result != VK_SUCCESS) {
		OWL_CORE_ERROR("Vulkan: Cannot set up the debug messenger ({}).", resultString(result))
		m_state = State::Error;
	}
}

void VulkanCore::createQueues() {
	vkGetDeviceQueue(m_logicalDevice, m_phyProps->graphicQueueIndex, 0, &m_graphicQueue);
	vkGetDeviceQueue(m_logicalDevice, m_phyProps->presentQueueIndex, 0, &m_presentQueue);
}

auto VulkanCore::getCurrentExtent() const -> VkExtent2D {
	VkExtent2D extent;
	if (m_phyProps->surfaceCapabilities.currentExtent.width != std::numeric_limits<uint32_t>::max()) {
		extent = m_phyProps->surfaceCapabilities.currentExtent;
#ifdef OWL_PLATFORM_ANDROID
		const auto window = app::Application::get().getWindow().getSize();
		if ((extent.width > extent.height) != (window.x() > window.y()))
			std::swap(extent.width, extent.height);
#endif
	} else {
		auto sizes = app::Application::get().getWindow().getSize();
		extent.width = std::clamp(sizes.x(), m_phyProps->surfaceCapabilities.minImageExtent.width,
								  m_phyProps->surfaceCapabilities.maxImageExtent.width);
		extent.height = std::clamp(sizes.y(), m_phyProps->surfaceCapabilities.minImageExtent.height,
								   m_phyProps->surfaceCapabilities.maxImageExtent.height);
	}
	return extent;
}

auto VulkanCore::getCurrentSize() const -> math::vec2ui {
	math::vec2ui extent;
	if (m_phyProps->surfaceCapabilities.currentExtent.width != std::numeric_limits<uint32_t>::max()) {
		extent = toSize(getCurrentExtent());
	} else {
		auto sizes = app::Application::get().getWindow().getSize();
		extent.x() = std::clamp(sizes.x(), m_phyProps->surfaceCapabilities.minImageExtent.width,
								m_phyProps->surfaceCapabilities.maxImageExtent.width);
		extent.y() = std::clamp(sizes.y(), m_phyProps->surfaceCapabilities.minImageExtent.height,
								m_phyProps->surfaceCapabilities.maxImageExtent.height);
	}
	return extent;
}

auto VulkanCore::getSurfaceFormat() const -> VkSurfaceFormatKHR {
	VkSurfaceFormatKHR surfaceFormat = m_phyProps->surfaceFormats.front();
	for (const auto& availableFormat: m_phyProps->surfaceFormats) {
		if (availableFormat.format == VK_FORMAT_B8G8R8A8_UNORM &&
			availableFormat.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
			surfaceFormat = availableFormat;
		}
	}
	return surfaceFormat;
}

auto VulkanCore::getPresentMode() const -> VkPresentModeKHR {
	const auto offers = [this](const VkPresentModeKHR iMode) -> bool {
		return std::ranges::find(m_phyProps->presentModes, iMode) != m_phyProps->presentModes.end();
	};
	switch (choosePresentMode(
			m_presentPreference, m_vSync, m_lowLatencyPresent,
			{.mailbox = offers(VK_PRESENT_MODE_MAILBOX_KHR), .immediate = offers(VK_PRESENT_MODE_IMMEDIATE_KHR)})) {
		case PresentMode::Immediate:
			return VK_PRESENT_MODE_IMMEDIATE_KHR;
		case PresentMode::Mailbox:
			return VK_PRESENT_MODE_MAILBOX_KHR;
		case PresentMode::Auto:
		case PresentMode::Fifo:
			break;
	}
	return VK_PRESENT_MODE_FIFO_KHR;
}

auto VulkanCore::getDeviceName() const -> std::string {
	if (!m_phyProps)
		return {};
	return std::string{m_phyProps->properties.deviceName};
}

auto VulkanCore::getTimestampPeriod() const -> float {
	if (!m_phyProps)
		return 0.f;
	return m_phyProps->properties.limits.timestampPeriod;
}

auto VulkanCore::getGraphicQueueTimestampBits() const -> uint32_t {
	if (!m_phyProps || m_phyProps->graphicQueueIndex >= m_phyProps->queueFamilies.size())
		return 0;
	return m_phyProps->queueFamilies[m_phyProps->graphicQueueIndex].timestampValidBits;
}

auto VulkanCore::getImagecount() const -> uint32_t {
	uint32_t imageCount = m_phyProps->surfaceCapabilities.minImageCount + 1;
	if (m_phyProps->surfaceCapabilities.maxImageCount > 0 &&
		imageCount > m_phyProps->surfaceCapabilities.maxImageCount) {
		imageCount = m_phyProps->surfaceCapabilities.maxImageCount;
	}
	return imageCount;
}

auto VulkanCore::getCurrentTransform() const -> VkSurfaceTransformFlagBitsKHR {
#ifdef OWL_PLATFORM_ANDROID
	// The game draws upright in the orientation of the window: the system turns the image to the screen.
	if ((m_phyProps->surfaceCapabilities.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) != 0)
		return VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
#endif
	return m_phyProps->surfaceCapabilities.currentTransform;
}

auto VulkanCore::getQueueIndices() const -> std::vector<uint32_t> {
	if (m_phyProps->graphicQueueIndex == m_phyProps->presentQueueIndex)
		return {m_phyProps->graphicQueueIndex};
	return {m_phyProps->graphicQueueIndex, m_phyProps->presentQueueIndex};
}

void VulkanCore::updateSurfaceInformation() { m_phyProps->updateSurfaceInformation(); }

auto VulkanCore::getMaxSamplerAnisotropy() const -> float { return m_phyProps->properties.limits.maxSamplerAnisotropy; }

auto VulkanCore::getSamplerAnisotropy() const -> float {
	const float limit = m_phyProps ? m_phyProps->properties.limits.maxSamplerAnisotropy : 1.f;
	return std::clamp(static_cast<float>(m_samplerAnisotropy), 1.f, std::max(limit, 1.f));
}

auto VulkanCore::getMinBufferOffsetAlignment() const -> VkDeviceSize {
	const auto& limits = m_phyProps->properties.limits;
	return std::max<VkDeviceSize>({limits.minUniformBufferOffsetAlignment, limits.minStorageBufferOffsetAlignment, 16});
}

auto VulkanCore::beginSingleTimeCommands() const -> VkCommandBuffer {
	const auto& core = get();
	const VkCommandBufferAllocateInfo allocInfo{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
												.pNext = nullptr,
												.commandPool = m_commandPool,
												.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
												.commandBufferCount = 1};

	VkCommandBuffer commandBuffer = nullptr;
	if (const VkResult result = vkAllocateCommandBuffers(core.getLogicalDevice(), &allocInfo, &commandBuffer);
		result != VK_SUCCESS) {
		OWL_CORE_ERROR("Vulkan: Cannot create the command buffer of a buffer copy.")
		return nullptr;
	}

	constexpr VkCommandBufferBeginInfo beginInfo{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
												 .pNext = nullptr,
												 .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
												 .pInheritanceInfo = nullptr};
	if (const VkResult result = vkBeginCommandBuffer(commandBuffer, &beginInfo); result != VK_SUCCESS) {
		OWL_CORE_ERROR("Vulkan: Cannot begin the command buffer of a buffer copy.")
		return nullptr;
	}
	FrameProfiler::get().beginOneShot(commandBuffer);
	return commandBuffer;
}

void VulkanCore::endSingleTimeCommands(VkCommandBuffer iCommandBuffer) const {
	const auto& core = get();
	auto& profiler = FrameProfiler::get();
	profiler.endOneShot(iCommandBuffer);
	if (const VkResult result = vkEndCommandBuffer(iCommandBuffer); result != VK_SUCCESS) {
		OWL_CORE_ERROR("Vulkan: Cannot end a single-time command buffer.")
		return;
	}

	const VkSubmitInfo submitInfo{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
								  .pNext = nullptr,
								  .waitSemaphoreCount = 0,
								  .pWaitSemaphores = nullptr,
								  .pWaitDstStageMask = nullptr,
								  .commandBufferCount = 1,
								  .pCommandBuffers = &iCommandBuffer,
								  .signalSemaphoreCount = 0,
								  .pSignalSemaphores = nullptr};
	constexpr VkFenceCreateInfo fenceInfo{.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, .pNext = nullptr, .flags = {}};
	VkFence fence = nullptr;
	if (const VkResult result = vkCreateFence(core.getLogicalDevice(), &fenceInfo, nullptr, &fence);
		result != VK_SUCCESS) {
		OWL_CORE_ERROR("Vulkan: Cannot create the fence of a single-time command buffer.")
		return;
	}
	if (const VkResult result = vkQueueSubmit(core.getGraphicQueue(), 1, &submitInfo, fence); result != VK_SUCCESS) {
		OWL_CORE_ERROR("Vulkan: Cannot submit a single-time command buffer.")
		vkDestroyFence(core.getLogicalDevice(), fence, nullptr);
		return;
	}
	profiler.countSubmit();
	profiler.countFenceWait();
	vkWaitForFences(core.getLogicalDevice(), 1, &fence, VK_TRUE, UINT64_MAX);
	vkDestroyFence(core.getLogicalDevice(), fence, nullptr);

	vkFreeCommandBuffers(core.getLogicalDevice(), m_commandPool, 1, &iCommandBuffer);
}

[[nodiscard]] auto VulkanCore::createCommandBuffer() const -> VkCommandBuffer {
	VkCommandBuffer cmd = nullptr;
	const VkCommandBufferAllocateInfo allocInfo{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
												.pNext = nullptr,
												.commandPool = m_commandPool,
												.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
												.commandBufferCount = 1};
	if (const VkResult result = vkAllocateCommandBuffers(m_logicalDevice, &allocInfo, &cmd); result != VK_SUCCESS) {
		OWL_CORE_ERROR("Vulkan: Cannot allocate the command buffers ({}).", resultString(result))
	}
	return cmd;
}

void VulkanCore::createCommandPool() {
	const VkCommandPoolCreateInfo poolInfo{.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
										   .pNext = nullptr,
										   .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
										   .queueFamilyIndex = getGraphQueueFamilyIndex()};

	if (const VkResult result = vkCreateCommandPool(getLogicalDevice(), &poolInfo, nullptr, &m_commandPool);
		result != VK_SUCCESS) {
		OWL_CORE_ERROR("Vulkan: Cannot create the command pool ({}).", resultString(result))
		m_state = State::Error;
	}
}

InstanceInformations::InstanceInformations() {
	vkEnumerateInstanceVersion(&version);
	OWL_CORE_DEBUG("Vulkan: Found API version {}.{}.", VK_API_VERSION_MAJOR(version), VK_API_VERSION_MINOR(version))
	// Get the list of available layers
	{
		supportedLayers.clear();
		uint32_t layerCount = 0;
		vkEnumerateInstanceLayerProperties(&layerCount, nullptr);
		std::vector<VkLayerProperties> layers(layerCount);
		if (const VkResult result = vkEnumerateInstanceLayerProperties(&layerCount, layers.data());
			result == VK_SUCCESS) {
			for (const auto& [layerName, specVersion, implementationVersion, description]: layers) {
				supportedLayers.emplace_back(layerName);
#ifdef OWL_RENDERER_VERBOSE_CAPABILITIES
				OWL_CORE_TRACE("Vulkan: Instance layer '{}' version {} ({}).", layerName, specVersion, description)
#endif
			}
		} else {
			OWL_CORE_WARN("Vulkan: Cannot enumerate the instance layers ({}).", resultString(result))
		}
	}
	// Get extensions supported by the instance and store for later use
	{
		supportedExtensions.clear();
		uint32_t extCount = 0;
		vkEnumerateInstanceExtensionProperties(nullptr, &extCount, nullptr);
		if (extCount > 0) {
			std::vector<VkExtensionProperties> extensions(extCount);
			if (const VkResult result = vkEnumerateInstanceExtensionProperties(nullptr, &extCount, &extensions.front());
				result == VK_SUCCESS) {
				for (const auto& [extensionName, specVersion]: extensions) {
					supportedExtensions.emplace_back(extensionName);
#ifdef OWL_RENDERER_VERBOSE_CAPABILITIES
					OWL_CORE_TRACE("Vulkan: Instance extension '{}' version {}.", extensionName, specVersion)
#endif
				}
			} else {
				OWL_CORE_WARN("Vulkan: Cannot enumerate the instance extensions ({}).", resultString(result))
			}
		}
	}
}

auto InstanceInformations::hasMinimalVersion(const uint8_t iMajor, const uint8_t iMinor, const uint8_t iPatch) const
		-> bool {
	return VK_API_VERSION_MAJOR(version) > iMajor ||
		   (VK_API_VERSION_MAJOR(version) == iMajor && VK_API_VERSION_MINOR(version) > iMinor) ||
		   (VK_API_VERSION_MAJOR(version) == iMajor && VK_API_VERSION_MINOR(version) == iMinor &&
			VK_API_VERSION_PATCH(version) >= iPatch);
}

auto InstanceInformations::hasLayer(const std::string& iLayer) const -> bool {
	return std::ranges::find(supportedLayers.begin(), supportedLayers.end(), iLayer) != supportedLayers.end();
}

auto InstanceInformations::hasExtension(const std::string& iExtension) const -> bool {
	return std::ranges::find(supportedExtensions.begin(), supportedExtensions.end(), iExtension) !=
		   supportedExtensions.end();
}

auto InstanceInformations::hasLayers(const std::vector<std::string>& iLayers) const -> bool {
	return std::ranges::all_of(iLayers.begin(), iLayers.end(),
							   [&](const auto& iLayer) -> bool { return this->hasLayer(iLayer); });
}

auto InstanceInformations::hasExtensions(const std::vector<std::string>& iExtensions) const -> bool {
	return std::ranges::all_of(iExtensions.begin(), iExtensions.end(),
							   [&](const auto& iExtension) -> bool { return this->hasExtension(iExtension); });
}

// ============= InstanceInformations =====================

auto VulkanCore::get() -> VulkanCore& {
	static VulkanCore instance;
	return instance;
}

}// namespace owl::renderer::gpu::vulkan::internal
