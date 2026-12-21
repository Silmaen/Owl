/**
 * @file Storefront.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "platform/Storefront.h"

#include <cstdint>
#include <span>
#include <utility>

namespace owl::platform {

Storefront::~Storefront() = default;

auto Storefront::getName() const -> std::string { return {}; }

auto Storefront::isAvailable() const -> bool { return false; }

auto Storefront::unlockAchievement(std::string_view /*iId*/) -> bool { return false; }

auto Storefront::isAchievementUnlocked(std::string_view /*iId*/) const -> bool { return false; }

auto Storefront::setStat(std::string_view /*iName*/, double /*iValue*/) -> bool { return false; }

auto Storefront::getStat(std::string_view /*iName*/) const -> std::optional<double> { return std::nullopt; }

auto Storefront::writeCloudFile(std::string_view /*iName*/, std::span<const uint8_t> /*iData*/) -> bool {
	return false;
}

auto Storefront::readCloudFile(std::string_view /*iName*/) const -> std::optional<std::vector<uint8_t>> {
	return std::nullopt;
}

auto Storefront::setPresence(std::string_view /*iKey*/, std::string_view /*iValue*/) -> bool { return false; }

auto Storefront::openOverlay(std::string_view /*iPage*/) -> bool { return false; }

auto Storefront::isOverlayActive() const -> bool { return false; }

void Storefront::setOverlayListener(OverlayListener iListener) { m_overlayListener = std::move(iListener); }

void Storefront::notifyOverlay(const bool iActive) const {
	if (m_overlayListener)
		m_overlayListener(iActive);
}

}// namespace owl::platform
