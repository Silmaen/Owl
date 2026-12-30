/**
 * @file VulkanCore.h
 * @author Silmaen
 * @date 11/02/2024
 * Copyright (c) 2024 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "PhysicalDeviceCapabilities.h"
#include "math/vectors.h"
#include "renderer/gpu/PresentMode.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

/**
 * @brief
 *  Namespace for vulkan internal functions.
 */
namespace owl::renderer::gpu::vulkan::internal {

constexpr uint32_t g_maxFrameInFlight = 2;

/**
 * @brief
 *  Simple struct to gather the vulkan configurations.
 */
struct VulkanConfiguration {
	/// If the validation layers should be activated.
	bool activeValidation = false;
	/// If the debug message should be activated.
	bool debugMessage = false;
};

/**
 * @brief
 *  Information about the vulkan's instance.
 */
struct InstanceInformations {
	/**
	 * @brief
	 *  Default constructor.
	 */
	InstanceInformations();

	/**
	 * @brief
	 *  Check whether the runtime Vulkan instance supports at least the requested API version.
	 * @param[in] iMajor Major version number.
	 * @param[in] iMinor Minor version number.
	 * @param[in] iPatch Patch version number.
	 * @return True when the available API meets or exceeds the requested version.
	 */
	[[nodiscard]] auto hasMinimalVersion(uint8_t iMajor, uint8_t iMinor, uint8_t iPatch = 0) const -> bool;

	/**
	 * @brief
	 *  Check if a layer is available on this device.
	 * @param[in] iLayer The layer name to test.
	 * @return True if available
	 */
	[[nodiscard]] auto hasLayer(const std::string& iLayer) const -> bool;

	/**
	 * @brief
	 *  Check if an extension is available on this device.
	 * @param[in] iExtension The extension name to test.
	 * @return True if available
	 */
	[[nodiscard]] auto hasExtension(const std::string& iExtension) const -> bool;

	/**
	 * @brief
	 *  Check if some layers are available on this device.
	 * @param[in] iLayers The layer's names to test.
	 * @return True if all available.
	 */
	[[nodiscard]] auto hasLayers(const std::vector<std::string>& iLayers) const -> bool;

	/**
	 * @brief
	 *  Check if some extensions are available on this device.
	 * @param[in] iExtensions The extension's names to test.
	 * @return True if all available.
	 */
	[[nodiscard]] auto hasExtensions(const std::vector<std::string>& iExtensions) const -> bool;

	uint32_t version = 0;
	std::vector<std::string> supportedExtensions;
	std::vector<std::string> supportedLayers;
};
/**
 * @brief
 *  Class gathering Vulkan core functions.
 */
class VulkanCore final {
public:
	VulkanCore(const VulkanCore&) = delete;

	VulkanCore(VulkanCore&&) = delete;

	auto operator=(const VulkanCore&) -> VulkanCore& = delete;

	auto operator=(VulkanCore&&) -> VulkanCore& = delete;

	~VulkanCore();

	/**
	 * @brief
	 *  Singleton get instance.
	 * @return Instance of Vulkan core.
	 */
	static auto get() -> VulkanCore&;

	/**
	 * @brief
	 *  Initialize the vulkan core.
	 * @param[in] iConfiguration The Given configuration.
	 */
	void init(const VulkanConfiguration& iConfiguration);

	/**
	 * @brief
	 *  Release the vulkan core.
	 */
	void release();

	/**
	 * @brief
	 *  Check if the current core is in good health.
	 * @return True if everything ok.
	 */
	[[nodiscard]] auto isHealthy() const -> bool;

	/**
	 * @brief
	 *  Access to the vulkan instance.
	 * @return The vulkan instance.
	 */
	[[nodiscard]] auto getInstance() const -> VkInstance { return m_instance; }

	/**
	 * @brief
	 *  Access to the physical device.
	 * @return The physical device.
	 */
	[[nodiscard]] auto getPhysicalDevice() const -> VkPhysicalDevice { return m_physicalDevice; }

	/**
	 * @brief
	 *  Access to the logical device.
	 * @return The logical device.
	 */
	[[nodiscard]] auto getLogicalDevice() const -> VkDevice { return m_logicalDevice; }

	/**
	 * @brief
	 *  The pipeline cache every pipeline is created with, loaded from the cache directory at start and written back
	 *  at release (see `PipelineCacheFile.h`).
	 * @return The cache, null when it could not be made.
	 */
	[[nodiscard]] auto getPipelineCache() const -> VkPipelineCache { return m_pipelineCache; }

	/**
	 * @brief
	 *  Get The API version of the vulkan instance.
	 * @return The API version of the vulkan instance.
	 */
	[[nodiscard]] auto getApiVersion() const -> uint32_t { return m_instanceInfo->version; }

	/**
	 * @brief
	 *  Check if the logical device enables the optional `drawIndirectCount` feature.
	 * @return True when `vkCmdDrawIndexedIndirectCount` may be recorded.
	 */
	[[nodiscard]] auto hasDrawIndirectCount() const -> bool { return m_drawIndirectCount; }

	/**
	 * @brief
	 *  Check if the logical device enables BC compressed textures (`textureCompressionBC`).
	 * @return True when BC7 images may be sampled.
	 */
	[[nodiscard]] auto hasTextureCompressionBc() const -> bool { return m_textureCompressionBc; }

	/**
	 * @brief
	 *  Check if the logical device enables ASTC LDR compressed textures (`textureCompressionASTC_LDR`).
	 * @return True when ASTC 4x4 images may be sampled.
	 */
	[[nodiscard]] auto hasTextureCompressionAstc() const -> bool { return m_textureCompressionAstc; }

	/**
	 * @brief
	 *  Get why no device could be used, worded for a player.
	 * @return The reason, empty when a device was selected.
	 */
	[[nodiscard]] auto getFailureReason() const -> const std::string& { return m_failureReason; }

	/**
	 * @brief
	 *  The different core states.
	 */
	enum struct State : uint8_t {
		/// Just created or reset.
		Created,
		/// Initialized and ready.
		Initialized,
		/// Something is wrong.
		Error
	};

	/**
	 * @brief
	 *  Access to the actual state of the core.
	 * @return The state of the core.
	 */
	[[nodiscard]] auto getState() const -> const State& { return m_state; }

	/**
	 * @brief
	 *  Get the graphic queue index.
	 * @return The graph queue index.
	 */
	[[nodiscard]] auto getGraphQueueFamilyIndex() const -> uint32_t { return m_phyProps->graphicQueueIndex; }

	/**
	 * @brief
	 *  Access to the graphic queue.
	 * @return The graphic queue.
	 */
	[[nodiscard]] auto getGraphicQueue() const -> VkQueue { return m_graphicQueue; }

	/**
	 * @brief
	 *  Access to the present queue.
	 * @return The present queue.
	 */
	[[nodiscard]] auto getPresentQueue() const -> VkQueue { return m_presentQueue; }

	/**
	 * @brief
	 *  Get the current Extent.
	 * @return The current Extent.
	 */
	[[nodiscard]] auto getCurrentExtent() const -> VkExtent2D;

	/**
	 * @brief
	 *  Get the current Size.
	 * @return The current size.
	 */
	[[nodiscard]] auto getCurrentSize() const -> math::vec2ui;

	/**
	 * @brief
	 *  Get the surface format.
	 * @return The surface format.
	 */
	[[nodiscard]] auto getSurfaceFormat() const -> VkSurfaceFormatKHR;

	/**
	 * @brief
	 *  Get the present mode.
	 * @return The present mode.
	 */
	[[nodiscard]] auto getPresentMode() const -> VkPresentModeKHR;

	/**
	 * @brief
	 *  Request vertical synchronisation for the next swap chain creation.
	 * @param[in] iEnabled True for FIFO (MAILBOX with the low-latency present), false for IMMEDIATE when the surface
	 *  offers it.
	 */
	void setVSync(const bool iEnabled) { m_vSync = iEnabled; }

	/**
	 * @brief
	 *  Prefer MAILBOX over FIFO at the next swap chain creation when vertical synchronisation is on.
	 * @param[in] iEnabled True to prefer MAILBOX.
	 */
	void setLowLatencyPresent(const bool iEnabled) { m_lowLatencyPresent = iEnabled; }

	/**
	 * @brief
	 *  Ask for a present mode of the next swap chain.
	 * @param[in] iMode The mode, `Auto` to follow the vertical synchronisation.
	 */
	void setPresentModePreference(const PresentMode iMode) { m_presentPreference = iMode; }

	/**
	 * @brief
	 *  Get the name of the selected physical device.
	 * @return The device name, empty before initialisation.
	 */
	[[nodiscard]] auto getDeviceName() const -> std::string;

	/**
	 * @brief
	 *  Get the duration of one timestamp tick.
	 * @return Nanoseconds per tick, 0 before initialisation.
	 */
	[[nodiscard]] auto getTimestampPeriod() const -> float;

	/**
	 * @brief
	 *  Get the number of valid timestamp bits of the graphics queue family.
	 * @return The bit count, 0 when the queue cannot write timestamps.
	 */
	[[nodiscard]] auto getGraphicQueueTimestampBits() const -> uint32_t;

	/**
	 * @brief
	 *  Get image count.
	 * @return The image count.
	 */
	[[nodiscard]] auto getImagecount() const -> uint32_t;

	/**
	 * @brief
	 *  Get the current transform.
	 * @return The current transform.
	 */
	[[nodiscard]] auto getCurrentTransform() const -> VkSurfaceTransformFlagBitsKHR;

	/**
	 * @brief
	 *  Get the distinct queue family indices used by the device.
	 * @return The unique queue family indices (one entry when graphics and present share a family).
	 */
	[[nodiscard]] auto getQueueIndices() const -> std::vector<uint32_t>;

	/**
	 * @brief
	 *  Force to check for surface changes.
	 */
	void updateSurfaceInformation();

	/**
	 * @brief
	 *  Get the max sampler anisotropy.
	 * @return The max sampler anisotropy.
	 */
	[[nodiscard]] auto getMaxSamplerAnisotropy() const -> float;

	/**
	 * @brief
	 *  Set the anisotropic filtering asked for the filtered textures.
	 * @param[in] iSamples 1 (off), 2, 4, 8 or 16.
	 */
	void setSamplerAnisotropy(const uint32_t iSamples) { m_samplerAnisotropy = iSamples; }

	/**
	 * @brief
	 *  Anisotropy of the samplers of the filtered textures: the one asked for, within the GPU limit.
	 * @return The anisotropy, 1 when off.
	 */
	[[nodiscard]] auto getSamplerAnisotropy() const -> float;

	/**
	 * @brief
	 *  Alignment that satisfies both the uniform and the storage buffer offset limits.
	 * @return The alignment in bytes (a power of two).
	 */
	[[nodiscard]] auto getMinBufferOffsetAlignment() const -> VkDeviceSize;

	/**
	 * @brief
	 *  Allocate and start recording a one-shot command buffer (closed by `endSingleTimeCommands`).
	 * @return The freshly recording command buffer.
	 */
	[[nodiscard]] auto beginSingleTimeCommands() const -> VkCommandBuffer;

	/**
	 * @brief
	 *  End single time commands.
	 * @param[in] iCommandBuffer The Vulkan command buffer.
	 */
	void endSingleTimeCommands(VkCommandBuffer iCommandBuffer) const;

	/**
	 * @brief
	 *  Allocate a fresh primary command buffer from the engine command pool.
	 * @return The newly created command buffer (not yet recording).
	 */
	[[nodiscard]] auto createCommandBuffer() const -> VkCommandBuffer;

	/**
	 * @brief
	 *  Tag a Vulkan object with a debug name (no-op unless debug messaging is enabled).
	 *
	 * The name surfaces in validation-layer messages — notably object-leak reports
	 * at `vkDestroyDevice` — so an unnamed leaked object is one the engine did not
	 * create (e.g. an ImGui-backend resource).
	 * @param[in] iType The Vulkan object type.
	 * @param[in] iHandle The object handle reinterpreted as `uint64_t`.
	 * @param[in] iName The debug name to attach.
	 */
	void setObjectName(VkObjectType iType, uint64_t iHandle, std::string_view iName) const;

private:
	/**
	 * @brief
	 *  Default Constructor.
	 */
	VulkanCore();

	/// Vulkan requested configuration.
	VulkanConfiguration m_config{};
	/// Vertical synchronisation request for the swap chain present mode.
	bool m_vSync = true;
	/// MAILBOX instead of FIFO under vertical synchronisation: lower latency, but frames not paced by the display.
	bool m_lowLatencyPresent = false;
	/// Anisotropic filtering asked for the filtered textures, 1 for off.
	uint32_t m_samplerAnisotropy = 16;
	/// Present mode asked for, `Auto` to follow the vertical synchronisation.
	PresentMode m_presentPreference = PresentMode::Auto;
	/// Vulkan instance.
	VkInstance m_instance = nullptr;
	/// Vulkan selected physical device.
	VkPhysicalDevice m_physicalDevice = nullptr;
	/// Vulkan logical device.
	VkDevice m_logicalDevice = nullptr;
	/// Debug messenger.
	VkDebugUtilsMessengerEXT m_debugUtilsMessenger{};
	/// Information about the instance.
	uniq<InstanceInformations> m_instanceInfo{nullptr};
	/// If  validation layer are enabled.
	bool m_hasValidation = false;
	/// If debug message are enabled.
	bool m_debugMessage = false;
	/// The internal state.
	State m_state = State::Created;
	/// Save of the current physical device properties.
	uniq<PhysicalDeviceCapabilities> m_phyProps;
	/// Whether the logical device enables the optional `drawIndirectCount` feature.
	bool m_drawIndirectCount = false;
	/// Whether the logical device enables the optional `textureCompressionBC` feature.
	bool m_textureCompressionBc = false;
	/// Whether the logical device enables the optional `textureCompressionASTC_LDR` feature.
	bool m_textureCompressionAstc = false;
	/// Why no device could be used, empty when one was selected.
	std::string m_failureReason;
	/// The graphic queue.
	VkQueue m_graphicQueue = nullptr;
	/// The present queue.
	VkQueue m_presentQueue = nullptr;
	/// The command pool.
	VkCommandPool m_commandPool{nullptr};
	/// Pipeline cache of the device, kept on disk between runs.
	VkPipelineCache m_pipelineCache{nullptr};

	/**
	 * @brief
	 *  Create instance.
	 */
	void createInstance();

	/**
	 * @brief
	 *  Select physical device.
	 */
	void selectPhysicalDevice();

	/**
	 * @brief
	 *  Create logical device.
	 */
	void createLogicalDevice();

	/**
	 * @brief
	 *  Setup debugging.
	 */
	void setupDebugging();

	/**
	 * @brief
	 *  Create queues.
	 */
	void createQueues();

	/**
	 * @brief
	 *  Create the pipeline cache from the file a previous run of the same device and driver wrote.
	 */
	void createPipelineCache();

	/**
	 * @brief
	 *  Write the pipeline cache to its file and destroy it.
	 */
	void releasePipelineCache();

	/**
	 * @brief
	 *  Create command pool.
	 */
	void createCommandPool();
};
}// namespace owl::renderer::gpu::vulkan::internal
