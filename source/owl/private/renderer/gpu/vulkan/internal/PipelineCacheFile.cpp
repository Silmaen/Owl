/**
 * @file PipelineCacheFile.cpp
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "PipelineCacheFile.h"

#include "platform/AtomicFile.h"
#include "platform/UserDirectory.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string_view>
#include <system_error>
#include <vector>

namespace owl::renderer::gpu::vulkan::internal {

namespace {
// `VkPipelineCacheHeaderVersionOne`: header size, header version, vendor, device, then the 16 bytes of the UUID.
constexpr size_t g_headerSize = 32;
constexpr uint32_t g_headerVersionOne = 1;

auto readWord(const std::span<const uint8_t> iData, const size_t iOffset) -> uint32_t {
	uint32_t word = 0;
	std::memcpy(&word, iData.data() + iOffset, sizeof(word));
	return word;
}
}// namespace

auto isPipelineCacheCompatible(const std::span<const uint8_t> iData, const PipelineCacheIdentity& iDevice) -> bool {
	if (iData.size() < g_headerSize)
		return false;
	const uint32_t headerSize = readWord(iData, 0);
	return headerSize >= g_headerSize && headerSize <= iData.size() && readWord(iData, 4) == g_headerVersionOne &&
		   readWord(iData, 8) == iDevice.vendorId && readWord(iData, 12) == iDevice.deviceId &&
		   std::equal(iDevice.uuid.begin(), iDevice.uuid.end(), iData.begin() + 16);
}

auto getPipelineCachePath() -> std::filesystem::path { return platform::getCacheDirectory() / "vulkan_pipelines.bin"; }

auto readPipelineCacheFile(const std::filesystem::path& iPath, const PipelineCacheIdentity& iDevice)
		-> std::vector<uint8_t> {
	std::ifstream file{iPath, std::ios::binary};
	if (!file)
		return {};
	std::vector<uint8_t> data((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
	if (!isPipelineCacheCompatible(data, iDevice)) {
		OWL_CORE_DEBUG("Vulkan: The pipeline cache '{}' was made by another device or driver, discarded.",
					   iPath.string())
		return {};
	}
	return data;
}

auto writePipelineCacheFile(const std::filesystem::path& iPath, const std::span<const uint8_t> iData) -> bool {
	std::error_code error;
	if (iPath.has_parent_path())
		std::filesystem::create_directories(iPath.parent_path(), error);
	const auto written = platform::writeFileAtomic(
			iPath, std::string_view{reinterpret_cast<const char*>(iData.data()), iData.size()});
	if (!written)
		OWL_CORE_WARN("Vulkan: Cannot write the pipeline cache '{}': {}.", iPath.string(),
					  platform::describe(written.error()))
	return written.has_value();
}

}// namespace owl::renderer::gpu::vulkan::internal
