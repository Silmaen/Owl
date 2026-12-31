/**
 * @file PlanetMap_test.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <core/task/Scheduler.h>
#include <renderer/PlanetMap.h>
#include <renderer/PlanetTerrain.h>
#include <renderer/Renderer.h>
#include <renderer/RendererPlanet.h>
#include <renderer/gpu/RenderDevice.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

using namespace owl;
using namespace owl::renderer;

namespace {

auto settings() -> PlanetSettings {
	PlanetSettings result;
	result.detailAmplitude = 0.f;
	result.seaLevel = 0.3f;
	return result;
}

auto uniformMap(const float iValue) -> PlanetHeightMap {
	return {.size = {4, 4}, .values = std::vector<float>(16, iValue), .packed = {}};
}

auto pixelAt(const PlanetMapImage& iImage, const uint32_t iX, const uint32_t iY) -> const uint8_t* {
	return &iImage.pixels[(size_t{iY} * iImage.size.x() + iX) * 4];
}

}// namespace

TEST(PlanetMap, TheImageIsEquirectangularAndTwiceAsWideAsHigh) {
	const PlanetSurface surface{settings(), uniformMap(0.6f), 1};
	const auto image = bakePlanetMap(surface, PlanetMapType::Heights, 64);
	EXPECT_EQ(image.size, (math::vec2ui{64, 32}));
	EXPECT_EQ(image.pixels.size(), size_t{64} * 32 * 4);
	EXPECT_EQ(bakePlanetMap(surface, PlanetMapType::Heights, 1).size, (math::vec2ui{2, 1}));
	EXPECT_EQ(bakePlanetMap(surface, PlanetMapType::Heights, 100000).size.x(), g_planetMapMaxWidth);
}

TEST(PlanetMap, HeightsAreTheHeightValuesInGrey) {
	const auto high = bakePlanetMap(PlanetSurface{settings(), uniformMap(0.8f), 1}, PlanetMapType::Heights, 16);
	EXPECT_EQ(pixelAt(high, 3, 2)[0], 204);
	EXPECT_EQ(pixelAt(high, 3, 2)[1], 204);
	EXPECT_EQ(pixelAt(high, 3, 2)[3], 255);
	const auto low = bakePlanetMap(PlanetSurface{settings(), uniformMap(0.1f), 1}, PlanetMapType::Heights, 16);
	EXPECT_EQ(pixelAt(low, 9, 5)[0], 26);
}

TEST(PlanetMap, LayersAreEmptyAtSeaAndHoldTheLandWeights) {
	const auto sea = bakePlanetMap(PlanetSurface{settings(), uniformMap(0.1f), 1}, PlanetMapType::Layers, 16);
	for (size_t byte = 0; byte < sea.pixels.size(); byte += 4) {
		EXPECT_EQ(sea.pixels[byte], 0);
		EXPECT_EQ(sea.pixels[byte + 1], 0);
		EXPECT_EQ(sea.pixels[byte + 2], 0);
		EXPECT_EQ(sea.pixels[byte + 3], 0);
	}
	const auto land = bakePlanetMap(PlanetSurface{settings(), uniformMap(0.5f), 1}, PlanetMapType::Layers, 16);
	const auto* middle = pixelAt(land, 8, 4);
	EXPECT_GT(middle[0] + middle[1] + middle[2] + middle[3], 200);
}

TEST(PlanetMap, ColorsShowTheSeaAndTheLand) {
	auto planet = settings();
	planet.liquids.front().deepColor = {0.f, 0.f, 1.f};
	planet.lowColor = {1.f, 0.f, 0.f};
	planet.highColor = {1.f, 0.f, 0.f};
	planet.peakColor = {1.f, 0.f, 0.f};
	const auto sea = bakePlanetMap(PlanetSurface{planet, uniformMap(0.1f), 1}, PlanetMapType::Colors, 16);
	EXPECT_EQ(pixelAt(sea, 4, 4)[2], 255);
	EXPECT_EQ(pixelAt(sea, 4, 4)[0], 0);
	const auto land = bakePlanetMap(PlanetSurface{planet, uniformMap(0.5f), 1}, PlanetMapType::Colors, 16);
	EXPECT_EQ(pixelAt(land, 4, 4)[0], 255);
	EXPECT_EQ(pixelAt(land, 4, 4)[2], 0);
}

TEST(PlanetMap, TypesHaveNames) {
	for (const auto type: {PlanetMapType::Heights, PlanetMapType::Layers, PlanetMapType::Colors})
		EXPECT_EQ(parsePlanetMapType(planetMapTypeName(type)), type);
	EXPECT_EQ(parsePlanetMapType("COLORS"), PlanetMapType::Colors);
	EXPECT_FALSE(parsePlanetMapType("clouds").has_value());
}

TEST(PlanetMap, TheRendererMakesATextureOfTheMap) {
	core::Log::init(core::Log::Level::Off);
	{
		Renderer renderer{gpu::RenderAPI::Type::Null};
		renderer.getDevice().init();
		const PlanetSurface surface{settings(), uniformMap(0.6f), 1};
		const auto texture = renderer.getPlanet().bakeMap(surface, PlanetMapType::Colors, 32);
		ASSERT_NE(texture, nullptr);
		EXPECT_EQ(texture->getSize(), (math::vec2ui{32, 16}));
		const PlanetTerrain terrain;
		EXPECT_EQ(renderer.getPlanet().bakeMap(terrain, PlanetMapType::Heights, 32), nullptr);
	}
	core::Log::invalidate();
}

TEST(PlanetMap, APaletteColoursTheHeightsAndTheSea) {
	PlanetMapOptions options;
	options.type = PlanetMapType::Heights;
	options.width = 16;
	options.palette = {{0.f, 0.f, 0.f, 1.f}, {1.f, 0.f, 0.f, 1.f}};
	options.seaColor = {0.f, 0.f, 1.f, 1.f};
	const auto land = bakePlanetMap(PlanetSurface{settings(), uniformMap(0.6f), 1}, options);
	EXPECT_EQ(pixelAt(land, 3, 2)[0], 153);
	EXPECT_EQ(pixelAt(land, 3, 2)[2], 0);
	const auto sea = bakePlanetMap(PlanetSurface{settings(), uniformMap(0.1f), 1}, options);
	EXPECT_EQ(pixelAt(sea, 3, 2)[0], 0);
	EXPECT_EQ(pixelAt(sea, 3, 2)[2], 255);
}

TEST(PlanetMap, TheMiddleLongitudeTurnsTheMapAndTheWorkersChangeNothing) {
	PlanetHeightMap map{.size = {8, 8}, .values = {}, .packed = {}};
	for (uint32_t index = 0; index < 64; ++index)
		map.values.push_back(0.4f + 0.5f * static_cast<float>(index % 8) / 7.f);
	const PlanetSurface surface{settings(), map, 1};
	PlanetMapOptions options;
	options.type = PlanetMapType::Heights;
	options.width = 64;
	options.stretch = true;
	const auto centred = bakePlanetMap(surface, options);
	core::task::Scheduler scheduler;
	EXPECT_EQ(bakePlanetMap(surface, options, &scheduler).pixels, centred.pixels);
	const auto [low, high] = std::ranges::minmax(centred.pixels);
	EXPECT_EQ(low, 0);
	EXPECT_EQ(high, 255);
	options.centerLongitude = 90.0;
	const auto turned = bakePlanetMap(surface, options);
	for (uint32_t column = 0; column < 48; ++column)
		EXPECT_NEAR(pixelAt(turned, column, 16)[0], pixelAt(centred, column + 16, 16)[0], 1) << column;
}
