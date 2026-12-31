/**
 * @file PlanetMap.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "renderer/PlanetMap.h"

#include "core/task/Scheduler.h"
#include "renderer/PlanetTerrain.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <functional>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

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

// The longitude and latitude of the pixels of a map.
struct MapFrame {
	uint32_t width = 0;
	uint32_t height = 0;
	double center = 0.0;

	[[nodiscard]] auto direction(const uint32_t iColumn, const uint32_t iRow) const -> math::vec3d {
		constexpr double pi = std::numbers::pi;
		const double latitude = (0.5 - (static_cast<double>(iRow) + 0.5) / height) * pi;
		const double longitude = center + ((static_cast<double>(iColumn) + 0.5) / width - 0.5) * 2.0 * pi;
		return {std::cos(latitude) * std::sin(longitude), std::sin(latitude), std::cos(latitude) * std::cos(longitude)};
	}
};

void writeColor(uint8_t* oPixel, const math::vec4& iColor) {
	oPixel[0] = toByte(iColor.x());
	oPixel[1] = toByte(iColor.y());
	oPixel[2] = toByte(iColor.z());
	oPixel[3] = toByte(iColor.w());
}

// Colour of a ramp at a position from 0 to 1.
auto samplePalette(const std::vector<math::vec4>& iPalette, const float iPosition) -> math::vec4 {
	const float place = std::clamp(iPosition, 0.f, 1.f) * static_cast<float>(iPalette.size() - 1);
	const auto low = static_cast<size_t>(place);
	const size_t high = std::min(low + 1, iPalette.size() - 1);
	const float share = place - static_cast<float>(low);
	return iPalette[low] * (1.f - share) + iPalette[high] * share;
}

// Run a body over the rows of a map, split between the workers when there is a scheduler.
void forEachRow(core::task::Scheduler* ioScheduler, const uint32_t iHeight,
				const std::function<void(uint32_t)>& iBody) {
	const auto rows = [&iBody](const size_t iBegin, const size_t iEnd) -> void {
		for (size_t row = iBegin; row < iEnd; ++row) iBody(static_cast<uint32_t>(row));
	};
	if (ioScheduler == nullptr)
		rows(0, iHeight);
	else
		ioScheduler->parallelFor(iHeight, 8, rows);
}

void bakeHeights(const PlanetSurface& iSurface, const PlanetMapOptions& iOptions, const MapFrame& iFrame,
				 core::task::Scheduler* ioScheduler, PlanetMapImage& ioImage) {
	const auto& settings = iSurface.getSettings();
	const float shore = settings.hasSea() ? settings.seaLevel : 0.f;
	std::vector<float> values(size_t{iFrame.width} * iFrame.height);
	forEachRow(ioScheduler, iFrame.height, [&](const uint32_t iRow) -> void {
		for (uint32_t column = 0; column < iFrame.width; ++column)
			values[size_t{iRow} * iFrame.width + column] = iSurface.getValue(iFrame.direction(column, iRow));
	});
	float low = 0.f;
	float high = 1.f;
	if (iOptions.stretch) {
		const auto [lowest, highest] = std::ranges::minmax(values);
		low = std::max(lowest, shore);
		high = highest;
	}
	const float range = std::max(high - low, 1e-6f);
	const bool colored = !iOptions.palette.empty();
	for (size_t index = 0; index < values.size(); ++index) {
		uint8_t* const pixel = &ioImage.pixels[index * 4];
		const float place = (values[index] - low) / range;
		if (!colored)
			pixel[0] = pixel[1] = pixel[2] = toByte(place);
		else if (settings.hasSea() && values[index] < shore)
			writeColor(pixel, iOptions.seaColor);
		else
			writeColor(pixel, samplePalette(iOptions.palette, place));
	}
}

void writeLayer(uint8_t* oPixel, const PlanetMapOptions& iOptions, const PlanetLayerWeights& iWeights) {
	const auto dominant = iWeights.dominant();
	if (!iOptions.palette.empty()) {
		writeColor(oPixel,
				   dominant.has_value() ? iOptions.palette[*dominant % iOptions.palette.size()] : iOptions.seaColor);
		return;
	}
	oPixel[0] = dominant.has_value() ? static_cast<uint8_t>(*dominant * g_planetMapLayerStep) : 0;
	oPixel[1] = dominant.has_value() ? toByte(iWeights.layers[*dominant]) : 0;
	oPixel[2] = oPixel[3] = dominant.has_value() ? 255 : 0;
}

}// namespace

auto bakePlanetMap(const PlanetSurface& iSurface, const PlanetMapType iType, const uint32_t iWidth) -> PlanetMapImage {
	PlanetMapOptions options;
	options.type = iType;
	options.width = iWidth;
	return bakePlanetMap(iSurface, options);
}

auto bakePlanetMap(const PlanetSurface& iSurface, const PlanetMapOptions& iOptions, core::task::Scheduler* ioScheduler)
		-> PlanetMapImage {
	PlanetMapImage image;
	const uint32_t width = std::clamp(iOptions.width, 2u, g_planetMapMaxWidth) & ~1u;
	const MapFrame frame{.width = width,
						 .height = width / 2,
						 .center = iOptions.centerLongitude * std::numbers::pi / 180.0};
	image.size = {frame.width, frame.height};
	image.pixels.assign(size_t{frame.width} * frame.height * 4, 255);
	if (iOptions.type == PlanetMapType::Heights) {
		bakeHeights(iSurface, iOptions, frame, ioScheduler, image);
		return image;
	}
	const auto& settings = iSurface.getSettings();
	const float sea = std::max(settings.seaLevel, 1e-3f);
	const float land = std::max(1.f - settings.seaLevel, 1e-3f);
	forEachRow(ioScheduler, frame.height, [&](const uint32_t iRow) -> void {
		for (uint32_t column = 0; column < frame.width; ++column) {
			const math::vec3d direction = frame.direction(column, iRow);
			const float value = iSurface.getValue(direction);
			uint8_t* const pixel = &image.pixels[(size_t{iRow} * frame.width + column) * 4];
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
			if (iOptions.type == PlanetMapType::Layers) {
				writeLayer(pixel, iOptions, weights);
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
			writeColor(pixel, {color.x(), color.y(), color.z(), 1.f});
		}
	});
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
