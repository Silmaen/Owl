/**
 * @file PresentMode.h
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"

#include <cstdint>
#include <optional>
#include <string_view>

namespace owl::renderer::gpu {

/**
 * @brief
 *  How the swap chain presents the frames (Vulkan; OpenGL follows the vertical synchronisation alone).
 */
enum struct PresentMode : uint8_t {
	Auto,///< From the vertical synchronisation: FIFO on (MAILBOX with the low-latency present), IMMEDIATE off.
	Fifo,///< Waits for the display refresh: no tearing, the frames paced by the display.
	Mailbox,///< Replaces the waiting frame: no tearing, lower latency, the GPU renders frames nobody sees.
	Immediate,///< Presents at once: the lowest latency, tearing.
};

/**
 * @brief
 *  Present modes a surface offers, FIFO always among them.
 */
struct PresentModeOffer {
	/// MAILBOX is offered.
	bool mailbox = false;
	/// IMMEDIATE is offered.
	bool immediate = false;
};

/**
 * @brief
 *  Choose the present mode of a swap chain: the one asked for when the surface offers it, else the next offered one
 *  towards FIFO (IMMEDIATE, then MAILBOX, then FIFO).
 * @param[in] iWanted The mode asked for.
 * @param[in] iVSync The vertical synchronisation, read by `Auto`.
 * @param[in] iLowLatency The low-latency present, read by `Auto`.
 * @param[in] iOffer The modes of the surface.
 * @return The mode, never `Auto`.
 */
[[nodiscard]] OWL_API auto choosePresentMode(PresentMode iWanted, bool iVSync, bool iLowLatency,
											 const PresentModeOffer& iOffer) -> PresentMode;

/**
 * @brief
 *  Read a present mode from its setting name (`auto`, `fifo`, `mailbox`, `immediate`, any case).
 * @param[in] iName The name.
 * @return The mode, empty for an unknown name.
 */
[[nodiscard]] OWL_API auto parsePresentMode(std::string_view iName) -> std::optional<PresentMode>;

/**
 * @brief
 *  Setting name of a present mode.
 * @param[in] iMode The mode.
 * @return `auto`, `fifo`, `mailbox` or `immediate`.
 */
[[nodiscard]] OWL_API auto presentModeName(PresentMode iMode) -> std::string_view;

}// namespace owl::renderer::gpu
