/**
 * @file PlanetMap.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "renderer/PlanetMap.h"

#include "renderer/PlanetTerrain.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>

namespace owl::renderer {

namespace {

auto toByte(const float iValue) -> uint8_t {
	return static_cast<uint8_t>(std::lround(std::clamp(iValue, 0.f, 1.f) * 255.f));
}

auto mix(const math::vec3& iFirst, const math::vec3& iSecond, const float iT) -> math::vec3 {
	return iFirst * (1.f - iT) + iSecond * iT;
}

// Colour of the ground by altitude along the ramp of a planet that is not layered.
auto rampColor(const PlanetSettings& iSettings, const float iAltitude) -> math::vec3 {
	const float t = std::clamp(iAltitude, 0.f, 1.f);
	return t < 0.5f ? mix(iSettings.lowColor, iSettings.highColor, t * 2.f)
					: mix(iSettings.highColor, iSettings.peakColor, (t - 0.5f) * 2.f);
}

}// namespace

auto bakePlanetMap(const PlanetSurface& iSurface, const PlanetMapType iType, const uint32_t iWidth) -> PlanetMapImage {
	PlanetMapImage image;
	const uint32_t width = std::clamp(iWidth, 2u, g_planetMapMaxWidth) & ~1u;
	const uint32_t height = width / 2;
	image.size = {width, height};
	image.pixels.assign(size_t{width} * height * 4, 255);
	const auto& settings = iSurface.getSettings();
	const float sea = std::max(settings.seaLevel, 1e-3f);
	const float land = std::max(1.f - settings.seaLevel, 1e-3f);
	constexpr double pi = std::numbers::pi;
	for (uint32_t row = 0; row < height; ++row) {
		const double latitude = (0.5 - (static_cast<double>(row) + 0.5) / height) * pi;
		for (uint32_t column = 0; column < width; ++column) {
			const double longitude = ((static_cast<double>(column) + 0.5) / width - 0.5) * 2.0 * pi;
			const math::vec3d direction{std::cos(latitude) * std::sin(longitude), std::sin(latitude),
										std::cos(latitude) * std::cos(longitude)};
			const float value = iSurface.getValue(direction);
			uint8_t* const pixel = &image.pixels[(size_t{row} * width + column) * 4];
			if (iType == PlanetMapType::Heights) {
				pixel[0] = pixel[1] = pixel[2] = toByte(value);
				continue;
			}
			const float altitude =
					value >= settings.seaLevel ? (value - settings.seaLevel) / land : (value - settings.seaLevel) / sea;
			const auto normal = iSurface.getGroundNormal(direction);
			const PlanetLayerInput input{.altitude = altitude,
										 .steepness =
												 static_cast<float>(1.0 - std::clamp(normal * direction, 0.0, 1.0)),
										 .latitude = static_cast<float>(std::abs(direction.y())),
										 .biome = getPlanetRegionalNoise(settings, iSurface.getSeed(), direction),
										 .up = {static_cast<float>(direction.x()), static_cast<float>(direction.y()),
												static_cast<float>(direction.z())}};
			const auto weights = computePlanetLayerWeights(settings, input);
			if (iType == PlanetMapType::Layers) {
				const auto dominant = weights.dominant();
				pixel[0] = dominant.has_value() ? static_cast<uint8_t>(*dominant * g_planetMapLayerStep) : 0;
				pixel[1] = dominant.has_value() ? toByte(weights.layers[*dominant]) : 0;
				pixel[2] = pixel[3] = dominant.has_value() ? 255 : 0;
				continue;
			}
			math::vec3 color = settings.getSeaLiquid().deepColor;
			if (altitude >= 0.f || !settings.hasSea()) {
				if (settings.layered) {
					color = settings.getSeaLiquid().deepColor * weights.sea;
					const size_t count = std::min(settings.layers.size(), g_planetMaxLayers);
					for (size_t layer = 0; layer < count; ++layer)
						color = color + settings.layers[layer].color * weights.layers[layer];
				} else {
					color = rampColor(settings, altitude);
				}
			}
			pixel[0] = toByte(color.x());
			pixel[1] = toByte(color.y());
			pixel[2] = toByte(color.z());
		}
	}
	return image;
}

auto planetMapTypeName(const PlanetMapType iType) -> std::string_view {
	switch (iType) {
		case PlanetMapType::Heights:
			return "heights";
		case PlanetMapType::Layers:
			return "layers";
		case PlanetMapType::Colors:
			break;
	}
	return "colors";
}

auto parsePlanetMapType(const std::string_view iName) -> std::optional<PlanetMapType> {
	std::string lower{iName};
	std::ranges::transform(lower, lower.begin(),
						   [](const unsigned char iChar) -> char { return static_cast<char>(std::tolower(iChar)); });
	for (const auto type: {PlanetMapType::Heights, PlanetMapType::Layers, PlanetMapType::Colors}) {
		if (planetMapTypeName(type) == lower)
			return type;
	}
	return std::nullopt;
}

}// namespace owl::renderer
