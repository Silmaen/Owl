/**
 * @file Screenshot.cpp
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "scene/Screenshot.h"

#include "app/Application.h"
#include "platform/UserDirectory.h"
#include "renderer/Renderer.h"
#include "renderer/TextureDecoder.h"
#include "renderer/gpu/Framebuffer.h"
#include "scene/Scene.h"

#include <chrono>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <format>
#include <string>
#include <system_error>
#include <vector>

namespace owl::scene {

auto getScreenshotDirectory(const std::string& iGameName) -> std::filesystem::path {
	return platform::getGameDirectory(iGameName) / "screenshots";
}

auto nextScreenshotPath(const std::filesystem::path& iDirectory, const std::chrono::system_clock::time_point iTime)
		-> std::filesystem::path {
	const std::time_t time = std::chrono::system_clock::to_time_t(iTime);
	std::tm local{};
#if defined(OWL_PLATFORM_WINDOWS)
	localtime_s(&local, &time);
#else
	localtime_r(&time, &local);
#endif
	const std::string stem = std::format("screenshot_{:04}{:02}{:02}_{:02}{:02}{:02}", local.tm_year + 1900,
										 local.tm_mon + 1, local.tm_mday, local.tm_hour, local.tm_min, local.tm_sec);
	std::error_code error;
	auto path = iDirectory / (stem + ".png");
	for (uint32_t index = 2; exists(path, error); ++index) path = iDirectory / std::format("{}_{}.png", stem, index);
	return path;
}

auto writeScreenshot(renderer::gpu::Framebuffer& ioFramebuffer, const std::filesystem::path& iPath) -> bool {
	auto pixels = ioFramebuffer.readColorAttachment(0);
	const auto size = ioFramebuffer.getSpecification().size;
	if (pixels.empty() || pixels.size() != static_cast<size_t>(size.x()) * size.y() * 4) {
		OWL_CORE_WARN("Screenshot: The frame cannot be read back on this backend.")
		return false;
	}
	// The window shows colours only: an opaque image reads the same in any viewer.
	for (size_t index = 3; index < pixels.size(); index += 4) pixels[index] = 255;
	std::error_code error;
	if (iPath.has_parent_path())
		std::filesystem::create_directories(iPath.parent_path(), error);
	if (!renderer::writeImagePng(iPath, size, pixels)) {
		OWL_CORE_WARN("Screenshot: Cannot write '{}'.", iPath.string())
		return false;
	}
	OWL_CORE_INFO("Screenshot: Written to '{}'.", iPath.string())
	return true;
}

auto captureScreenshot(Scene& ioScene, const math::vec2ui& iSize, const std::filesystem::path& iPath) -> bool {
	if (!app::Application::instanced() || iSize.x() == 0 || iSize.y() == 0)
		return false;
	using Format = renderer::gpu::AttachmentSpecification::Format;
	using Tiling = renderer::gpu::AttachmentSpecification::Tiling;
	const auto target = renderer::gpu::Framebuffer::create(app::Application::get().getRenderer().getDevice(),
														   {.size = iSize,
															.attachments = {{Format::Surface, Tiling::Optimal},
																			{Format::RedInteger, Tiling::Optimal},
																			{Format::Depth32F, Tiling::Optimal}},
															.samples = 1,
															.swapChainTarget = false,
															.debugName = "screenshot"});
	if (!target)
		return false;
	target->bind();
	ioScene.onRenderRuntime();
	target->unbind();
	return writeScreenshot(*target, iPath);
}

}// namespace owl::scene
