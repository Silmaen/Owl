/**
 * @file Screenshot.h
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "math/vectors.h"

#include <chrono>
#include <filesystem>
#include <string>
#include <string_view>

namespace owl::renderer::gpu {
class Framebuffer;
}// namespace owl::renderer::gpu

namespace owl::scene {
class Scene;

/// Built-in input action taking a screenshot in the runner and in Owl Nest Play (F12 by default).
inline constexpr std::string_view g_screenshotAction = "screenshot";

/**
 * @brief
 *  Folder of the screenshots of a game: `screenshots` in its game directory.
 * @param[in] iGameName The game.
 * @return The folder, not created.
 */
[[nodiscard]] OWL_API auto getScreenshotDirectory(const std::string& iGameName) -> std::filesystem::path;

/**
 * @brief
 *  A file name for a screenshot taken at a time that no file of the folder has yet:
 *  `screenshot_YYYYMMDD_HHMMSS.png`, then `_2`, `_3`... for several in the same second.
 * @param[in] iDirectory The folder.
 * @param[in] iTime The time it is taken.
 * @return The path.
 */
[[nodiscard]] OWL_API auto nextScreenshotPath(const std::filesystem::path& iDirectory,
											  std::chrono::system_clock::time_point iTime) -> std::filesystem::path;

/**
 * @brief
 *  Write the first colour attachment of a framebuffer as an opaque PNG.
 * @param[in,out] ioFramebuffer The framebuffer, read back.
 * @param[in] iPath The file; its folder is created.
 * @return True when written; false when the backend cannot read the attachment back.
 */
OWL_API auto writeScreenshot(renderer::gpu::Framebuffer& ioFramebuffer, const std::filesystem::path& iPath) -> bool;

/**
 * @brief
 *  Draw the runtime view of a scene (world and HUD) into a framebuffer of its own and write it as a PNG, for a window
 *  that draws straight into its swap chain.
 * @param[in,out] ioScene The scene, in Play.
 * @param[in] iSize Size of the image, the viewport size.
 * @param[in] iPath The file; its folder is created.
 * @return True when written.
 */
OWL_API auto captureScreenshot(Scene& ioScene, const math::vec2ui& iSize, const std::filesystem::path& iPath) -> bool;

}// namespace owl::scene
