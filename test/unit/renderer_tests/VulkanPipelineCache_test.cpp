/**
 * @file VulkanPipelineCache_test.cpp
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

// The Vulkan backend comes with the render module.
#if OWL_WITH_NATIVE_GPU
#include <renderer/gpu/vulkan/internal/PipelineCacheFile.h>

using namespace owl::renderer::gpu::vulkan::internal;

namespace {

auto device() -> PipelineCacheIdentity {
	PipelineCacheIdentity identity{.vendorId = 0x10de, .deviceId = 0x2684, .uuid = {}};
	for (size_t index = 0; index < identity.uuid.size(); ++index) identity.uuid[index] = static_cast<uint8_t>(index);
	return identity;
}

// Header of `VkPipelineCacheHeaderVersionOne` followed by a few bytes of payload.
auto cacheOf(const PipelineCacheIdentity& iDevice) -> std::vector<uint8_t> {
	std::vector<uint8_t> data(48, 0xab);
	const uint32_t words[]{32, 1, iDevice.vendorId, iDevice.deviceId};
	std::memcpy(data.data(), words, sizeof(words));
	std::memcpy(data.data() + 16, iDevice.uuid.data(), iDevice.uuid.size());
	return data;
}

}// namespace

TEST(VulkanPipelineCache, OnlyTheSameDeviceAndDriverReadTheData) {
	const auto data = cacheOf(device());
	EXPECT_TRUE(isPipelineCacheCompatible(data, device()));
	auto otherDriver = device();
	otherDriver.uuid[3] = 99;
	EXPECT_FALSE(isPipelineCacheCompatible(data, otherDriver));
	auto otherDevice = device();
	otherDevice.deviceId = 1;
	EXPECT_FALSE(isPipelineCacheCompatible(data, otherDevice));
	EXPECT_FALSE(isPipelineCacheCompatible(std::vector<uint8_t>(data.begin(), data.begin() + 20), device()));
	auto badVersion = data;
	badVersion[4] = 2;
	EXPECT_FALSE(isPipelineCacheCompatible(badVersion, device()));
	auto badSize = data;
	badSize[0] = 200;
	EXPECT_FALSE(isPipelineCacheCompatible(badSize, device()));
}

TEST(VulkanPipelineCache, AFileIsWrittenAndReadBackAndAMismatchDiscarded) {
	const auto dir = std::filesystem::temp_directory_path() / "owl_pipeline_cache_test";
	std::filesystem::remove_all(dir);
	const auto file = dir / "sub" / "vulkan_pipelines.bin";
	EXPECT_TRUE(readPipelineCacheFile(file, device()).empty());
	const auto data = cacheOf(device());
	ASSERT_TRUE(writePipelineCacheFile(file, data));
	EXPECT_EQ(readPipelineCacheFile(file, device()), data);
	auto otherDriver = device();
	otherDriver.uuid[0] = 7;
	EXPECT_TRUE(readPipelineCacheFile(file, otherDriver).empty());
	std::ofstream{file, std::ios::binary} << "garbage";
	EXPECT_TRUE(readPipelineCacheFile(file, device()).empty());
	EXPECT_EQ(getPipelineCachePath().filename(), "vulkan_pipelines.bin");
	std::filesystem::remove_all(dir);
}

#endif
