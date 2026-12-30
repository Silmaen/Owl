/**
 * @file QualitySettings.cpp
 * @author Silmaen
 * @date 20/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "renderer/QualitySettings.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace owl::renderer {

namespace {
constexpr uint32_t g_minShadowResolution = 256;
constexpr uint32_t g_maxShadowResolution = 4096;
constexpr std::array g_presets{QualityPreset::Low, QualityPreset::Medium, QualityPreset::High, QualityPreset::Ultra};

// Largest supported MSAA sample count (8, 4, 2 or 1) not above the requested one.
constexpr auto supportedMsaa(const uint32_t iSamples) -> uint32_t {
	for (const uint32_t samples: std::array{8u, 4u, 2u})
		if (iSamples >= samples)
			return samples;
	return 1u;
}
// Largest anisotropy (16, 8, 4, 2 or 1) not above the requested one.
constexpr auto supportedAnisotropy(const uint32_t iSamples) -> uint32_t {
	for (const uint32_t samples: std::array{16u, 8u, 4u, 2u})
		if (iSamples >= samples)
			return samples;
	return 1u;
}
}// namespace

auto QualitySettings::clamped() const -> QualitySettings {
	QualitySettings result = *this;
	result.renderScale = std::clamp(renderScale, 0.25f, 1.f);
	result.shadowScale = std::clamp(shadowScale, 0.25f, 2.f);
	result.maxCascades = std::clamp(maxCascades, 1u, 4u);
	result.lodBias = std::clamp(lodBias, -2.f, 4.f);
	result.msaaSamples = supportedMsaa(msaaSamples);
	result.particleScale = std::clamp(particleScale, 0.f, 2.f);
	result.textureScale = std::clamp(textureScale, 0.25f, 1.f);
	result.volumeSteps = std::clamp(volumeSteps, 8u, 256u);
	result.cloudScale = std::clamp(cloudScale, 0.25f, 1.f);
	result.anisotropy = supportedAnisotropy(anisotropy);
	result.impostorScreenSize = std::clamp(impostorScreenSize, 0.f, 1.f);
	result.targetFrameMs = std::clamp(targetFrameMs, 4.f, 100.f);
	result.shadowCacheFrames = std::clamp(shadowCacheFrames, 1u, 30u);
	result.farBodyPixels = std::clamp(farBodyPixels, 0.f, 512.f);
	result.bodyMemoryMb = std::min(bodyMemoryMb, 65536u);
	result.liquidDetail = std::min(liquidDetail, 3u);
	return result;
}

auto QualitySettings::fromPreset(const QualityPreset iPreset) -> QualitySettings {
	switch (iPreset) {
		case QualityPreset::Low:
			return {.renderScale = 0.5f,
					.shadowScale = 0.25f,
					.maxCascades = 2,
					.lodBias = 2.f,
					.msaaSamples = 1,
					.particleScale = 0.5f,
					.textureScale = 0.5f,
					.volumeSteps = 16,
					.cloudScale = 0.25f,
					.anisotropy = 2,
					.shadowCacheFrames = 8,
					.farBodyPixels = 64.f,
					.bodyMemoryMb = 256,
					.liquidDetail = 0};
		case QualityPreset::Medium:
			return {.renderScale = 1.f,
					.shadowScale = 0.5f,
					.maxCascades = 3,
					.lodBias = 1.f,
					.msaaSamples = 1,
					.particleScale = 0.75f,
					.textureScale = 1.f,
					.volumeSteps = 32,
					.cloudScale = 0.5f,
					.anisotropy = 8,
					.shadowCacheFrames = 4,
					.farBodyPixels = 32.f,
					.bodyMemoryMb = 512,
					.liquidDetail = 1};
		case QualityPreset::Ultra:
			return {.renderScale = 1.f,
					.shadowScale = 2.f,
					.maxCascades = 4,
					.lodBias = -1.f,
					.msaaSamples = 4,
					.particleScale = 1.f,
					.textureScale = 1.f,
					.volumeSteps = 96,
					.cloudScale = 1.f,
					.liquidDetail = 3};
		case QualityPreset::High:
		case QualityPreset::Custom:
			break;
	}
	return {};
}

auto QualitySettings::getPreset() const -> QualityPreset {
	// The values a preset leaves alone do not tell it.
	const auto self = withPresetValues(*this, QualitySettings{}).clamped();
	for (const auto preset: g_presets) {
		if (fromPreset(preset).clamped() == self)
			return preset;
	}
	return QualityPreset::Custom;
}

auto QualitySettings::withPresetValues(const QualitySettings& iPreset, const QualitySettings& iKept)
		-> QualitySettings {
	QualitySettings result = iPreset;
	result.temporalAntiAliasing = iKept.temporalAntiAliasing;
	result.dynamicResolution = iKept.dynamicResolution;
	result.targetFrameMs = iKept.targetFrameMs;
	return result;
}

auto QualitySettings::presetName(const QualityPreset iPreset) -> std::string_view {
	switch (iPreset) {
		case QualityPreset::Low:
			return "low";
		case QualityPreset::Medium:
			return "medium";
		case QualityPreset::High:
			return "high";
		case QualityPreset::Ultra:
			return "ultra";
		case QualityPreset::Custom:
			break;
	}
	return "custom";
}

auto QualitySettings::parsePreset(const std::string_view iName) -> std::optional<QualityPreset> {
	std::string lower{iName};
	std::ranges::transform(lower, lower.begin(),
						   [](const unsigned char iChar) -> char { return static_cast<char>(std::tolower(iChar)); });
	for (const auto preset: {QualityPreset::Low, QualityPreset::Medium, QualityPreset::High, QualityPreset::Ultra,
							 QualityPreset::Custom}) {
		if (presetName(preset) == lower)
			return preset;
	}
	return std::nullopt;
}

auto QualitySettings::scaledShadowResolution(const uint32_t iResolution) const -> uint32_t {
	const auto scaled = static_cast<uint32_t>(std::lround(static_cast<float>(iResolution) * clamped().shadowScale));
	return std::clamp(scaled, std::min(iResolution, g_minShadowResolution), g_maxShadowResolution);
}

auto QualitySettings::getLiquidLightCount() const -> uint32_t {
	const uint32_t detail = std::min(liquidDetail, 3u);
	return detail == 0 ? 0 : 2u << detail;
}

auto QualitySettings::getLiquidReflectionSteps() const -> uint32_t {
	if (liquidDetail < 2)
		return 0;
	return liquidDetail == 2 ? 24 : 48;
}

auto QualitySettings::textureSkipLevels() const -> uint32_t {
	return static_cast<uint32_t>(std::lround(-std::log2(clamped().textureScale)));
}

auto QualitySettings::biasedScreenSize(const float iScreenSize) const -> float {
	return iScreenSize * std::exp2(-clamped().lodBias);
}

}// namespace owl::renderer
