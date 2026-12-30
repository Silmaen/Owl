/**
 * @file PresentMode.cpp
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "renderer/gpu/PresentMode.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <optional>
#include <string_view>
#include <utility>

namespace owl::renderer::gpu {

namespace {
constexpr std::array<std::pair<PresentMode, std::string_view>, 4> g_names{{{PresentMode::Auto, "auto"},
																		   {PresentMode::Fifo, "fifo"},
																		   {PresentMode::Mailbox, "mailbox"},
																		   {PresentMode::Immediate, "immediate"}}};
}// namespace

auto choosePresentMode(const PresentMode iWanted, const bool iVSync, const bool iLowLatency,
					   const PresentModeOffer& iOffer) -> PresentMode {
	PresentMode wanted = iWanted;
	if (wanted == PresentMode::Auto) {
		if (!iVSync)
			wanted = PresentMode::Immediate;
		else
			wanted = iLowLatency ? PresentMode::Mailbox : PresentMode::Fifo;
	}
	if (wanted == PresentMode::Immediate && iOffer.immediate)
		return PresentMode::Immediate;
	if (wanted != PresentMode::Fifo && iOffer.mailbox)
		return PresentMode::Mailbox;
	return PresentMode::Fifo;
}

auto parsePresentMode(const std::string_view iName) -> std::optional<PresentMode> {
	const auto same = [iName](const std::string_view iKnown) -> bool {
		return std::ranges::equal(iName, iKnown, [](const char iLeft, const char iRight) -> bool {
			return std::tolower(static_cast<unsigned char>(iLeft)) == iRight;
		});
	};
	for (const auto& [mode, name]: g_names)
		if (same(name))
			return mode;
	return std::nullopt;
}

auto presentModeName(const PresentMode iMode) -> std::string_view {
	for (const auto& [mode, name]: g_names)
		if (mode == iMode)
			return name;
	return "auto";
}

}// namespace owl::renderer::gpu
