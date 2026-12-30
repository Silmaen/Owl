/**
 * @file PipelineCacheFile.h
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include "core/Core.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <span>
#include <vector>

namespace owl::renderer::gpu::vulkan::internal {

/**
 * @brief
 *  The device a pipeline cache was made by, as the header of its data names it.
 */
struct PipelineCacheIdentity {
	/// `VkPhysicalDeviceProperties::vendorID`.
	uint32_t vendorId = 0;
	/// `VkPhysicalDeviceProperties::deviceID`.
	uint32_t deviceId = 0;
	/// `VkPhysicalDeviceProperties::pipelineCacheUUID`, changed by the driver whenever its cache format changes.
	std::array<uint8_t, 16> uuid{};
};

/**
 * @brief
 *  Whether pipeline cache data was made by a device: its `VkPipelineCacheHeaderVersionOne` header (size, version 1,
 *  vendor, device and cache UUID) matches.
 * @param[in] iData The cache data.
 * @param[in] iDevice The device.
 * @return True when the driver may read the data.
 */
[[nodiscard]] OWL_API auto isPipelineCacheCompatible(std::span<const uint8_t> iData,
													 const PipelineCacheIdentity& iDevice) -> bool;

/**
 * @brief
 *  Where the pipeline cache of the process lives: `vulkan_pipelines.bin` in the cache directory.
 * @return The path, its folder not created.
 */
[[nodiscard]] OWL_API auto getPipelineCachePath() -> std::filesystem::path;

/**
 * @brief
 *  Read a pipeline cache file made by a device.
 * @param[in] iPath The file.
 * @param[in] iDevice The device.
 * @return The data, empty when the file is missing or was made by another device or driver (it is then discarded).
 */
[[nodiscard]] OWL_API auto readPipelineCacheFile(const std::filesystem::path& iPath,
												 const PipelineCacheIdentity& iDevice) -> std::vector<uint8_t>;

/**
 * @brief
 *  Write pipeline cache data atomically, its folder created.
 * @param[in] iPath The file.
 * @param[in] iData The data.
 * @return True when written.
 */
OWL_API auto writePipelineCacheFile(const std::filesystem::path& iPath, std::span<const uint8_t> iData) -> bool;

}// namespace owl::renderer::gpu::vulkan::internal
