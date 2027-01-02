/**
 * @file Planet_test.cpp
 * @author Silmaen
 * @date 30/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <renderer/SunOcclusion.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/SceneSerializer.h>
#include <scene/component/components.h>
#include <scene/pcg/PcgGraph.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <numbers>
#include <span>
#include <string>
#include <system_error>
#include <vector>

using namespace owl;
using namespace owl::scene;

namespace {

constexpr auto g_heightGraph = R"(FormatVersion: 1
PcgGraph:
  nodes:
    - id: 1
      type: source.gradient
      position: [0, 0]
      values:
        direction: radial
    - id: 2
      type: field.invert
      position: [200, 0]
      values: {}
    - id: 3
      type: output.height
      position: [400, 0]
      values: {}
  links:
    - {from: 1, fromPin: Field, to: 2, toPin: Field}
    - {from: 2, fromPin: Field, to: 3, toPin: Height}
)";

constexpr auto g_tileGraph = R"(FormatVersion: 1
PcgGraph:
  nodes:
    - id: 1
      type: source.constant
      position: [0, 0]
      values:
        value: 1
    - id: 2
      type: output.tiles
      position: [200, 0]
      values:
        tile: 0
  links:
    - {from: 1, fromPin: Field, to: 2, toPin: Mask}
)";

class PlanetTest : public ::testing::Test {
protected:
	void SetUp() override { core::Log::init(core::Log::Level::Off); }
	void TearDown() override { core::Log::invalidate(); }
};

}// namespace

TEST_F(PlanetTest, AGraphWritesTheHeightsOfThePlanet) {
	const auto map = component::evaluatePlanetHeights(g_heightGraph, "heights", 16, 5);
	ASSERT_EQ(map.size, (math::vec2ui{16, 16}));
	ASSERT_EQ(map.values.size(), 256u);
	EXPECT_TRUE(
			std::ranges::all_of(map.values, [](const float iValue) -> bool { return iValue >= 0.f && iValue <= 1.f; }));
	// An inverted radial gradient: high in the middle, low at the corners.
	EXPECT_GT(map.values[8 * 16 + 8], map.values[0]);
	EXPECT_TRUE(component::evaluatePlanetHeights(g_tileGraph, "tiles", 16, 5).values.empty());
	EXPECT_TRUE(component::evaluatePlanetHeights("not: [a graph", "broken", 16, 5).values.empty());
	const auto graph = pcg::deserialize(g_heightGraph, "heights");
	ASSERT_TRUE(graph);
	const auto result = pcg::evaluate(*graph, {.size = {8, 8}, .seed = 1});
	ASSERT_TRUE(result);
	EXPECT_EQ(result->height.size, (math::vec2ui{8, 8}));
	EXPECT_TRUE(result->warnings.empty());
}

TEST_F(PlanetTest, DistinctSidesEvaluateTheGraphOncePerSide) {
	constexpr auto g_noiseGraph = R"(FormatVersion: 1
PcgGraph:
  nodes:
    - {id: 1, type: source.noise, position: [0, 0], values: {}}
    - {id: 2, type: output.height, position: [200, 0], values: {}}
  links:
    - {from: 1, fromPin: Field, to: 2, toPin: Height}
)";
	const auto one = component::evaluatePlanetHeights(g_noiseGraph, "noise", 16, 5);
	const auto six = component::evaluatePlanetHeights(g_noiseGraph, "noise", 16, 5, true);
	ASSERT_EQ(one.values.size(), 256u);
	ASSERT_EQ(six.size, (math::vec2ui{16, 96}));
	ASSERT_EQ(six.windows, renderer::PlanetHeightMap::g_sides);
	// The +Y side is the relief of the planet without the option, the others are not.
	for (size_t side = 0; side < six.windows; ++side)
		EXPECT_EQ(std::ranges::equal(one.values, std::span{six.values}.subspan(side * 256, 256)), side == 2);
	// Baked, it reads back whole, under a key of its own.
	const auto key = component::getPlanetHeightsKey(g_noiseGraph, 16, 5, true);
	EXPECT_NE(key, component::getPlanetHeightsKey(g_noiseGraph, 16, 5));
	const auto read = component::decodePlanetHeights(component::encodePlanetHeights(six, key), key);
	ASSERT_TRUE(read.has_value());
	EXPECT_EQ(*read, six);
	component::Planet planet;
	const auto before = planet.getSurface();
	EXPECT_EQ(planet.getSurface(), before);
	planet.distinctSides = true;
	EXPECT_NE(planet.getSurface(), before);
}

TEST_F(PlanetTest, AReferenceResolutionKeepsTheReliefOnAnotherMap) {
	constexpr auto g_noiseGraph = R"(FormatVersion: 1
PcgGraph:
  nodes:
    - {id: 1, type: source.noise, position: [0, 0], values: {scale: 16, octaves: 1}}
    - {id: 2, type: output.height, position: [200, 0], values: {}}
  links:
    - {from: 1, fromPin: Field, to: 2, toPin: Height}
)";
	const auto reference = component::evaluatePlanetHeights(g_noiseGraph, "noise", 32, 5);
	const auto fine = component::evaluatePlanetHeights(g_noiseGraph, "noise", 125, 5, false, 32);
	const auto small = component::evaluatePlanetHeights(g_noiseGraph, "noise", 16, 5, false, 32);
	const auto moved = component::evaluatePlanetHeights(g_noiseGraph, "noise", 125, 5);
	ASSERT_EQ(fine.size, (math::vec2ui{125, 125}));
	ASSERT_EQ(small.size, (math::vec2ui{16, 16}));
	const auto apart = [&reference](const renderer::PlanetHeightMap& iMap) -> float {
		float most = 0.f;
		for (int step = 0; step < 200; ++step) {
			const double turn = 0.4 * step;
			const math::vec3d direction{std::cos(turn), std::sin(1.7 * turn), std::sin(turn)};
			const auto unit = direction / direction.norm();
			most = std::max(most, std::abs(iMap.sample(unit) - reference.sample(unit)));
		}
		return most;
	};
	EXPECT_LT(apart(fine), 0.02f);
	EXPECT_LT(apart(small), 0.05f);
	EXPECT_GT(apart(moved), 0.1f);
	// The key changes with the reference only when it changes the map.
	const auto key = component::getPlanetHeightsKey(g_noiseGraph, 32, 5);
	EXPECT_EQ(component::getPlanetHeightsKey(g_noiseGraph, 32, 5, false, 32), key);
	EXPECT_NE(component::getPlanetHeightsKey(g_noiseGraph, 32, 5, false, 16), key);
	component::Planet planet;
	const auto before = planet.getSurface();
	planet.referenceResolution = 64;
	EXPECT_NE(planet.getSurface(), before);
}

TEST_F(PlanetTest, TheKeyOfAHeightMapFollowsItsGraphSeedAndResolution) {
	const auto key = component::getPlanetHeightsKey(g_heightGraph, 16, 5);
	EXPECT_EQ(key.size(), 32u);
	EXPECT_EQ(component::getPlanetHeightsKey(g_heightGraph, 16, 5), key);
	EXPECT_NE(component::getPlanetHeightsKey(g_heightGraph, 32, 5), key);
	EXPECT_NE(component::getPlanetHeightsKey(g_heightGraph, 16, 6), key);
	EXPECT_NE(component::getPlanetHeightsKey(g_tileGraph, 16, 5), key);
	// The resolution is clamped as the planet clamps it.
	EXPECT_EQ(component::getPlanetHeightsKey(g_heightGraph, 1, 5),
			  component::getPlanetHeightsKey(g_heightGraph, component::Planet::minHeightResolution, 5));
	EXPECT_EQ(component::getBakedPlanetHeightsPath(key), "baked/planet_heights/" + key + ".owlheights");
}

TEST_F(PlanetTest, AnEvaluatedHeightMapIsKeptForTheNextLoad) {
	const std::string graph = std::string{g_heightGraph} + "# kept heights test\n";
	const auto key = component::getPlanetHeightsKey(graph, 16, 5);
	EXPECT_FALSE(component::isPlanetHeightsKept(key));
	const auto first = component::loadPlanetHeights(graph, "heights", 16, 5);
	EXPECT_TRUE(component::isPlanetHeightsKept(key));
	EXPECT_EQ(component::loadPlanetHeights(graph, "heights", 16, 5), first);
	EXPECT_FALSE(component::isPlanetHeightsKept(component::getPlanetHeightsKey(graph, 16, 6)));
	// A graph that fails is not kept: its warning comes back at each load.
	EXPECT_TRUE(component::loadPlanetHeights("not: [a graph", "broken", 16, 5).empty());
	EXPECT_FALSE(component::isPlanetHeightsKept(component::getPlanetHeightsKey("not: [a graph", 16, 5)));
}

TEST_F(PlanetTest, ABakedHeightMapRoundTripsAndRefusesAnotherKey) {
	const auto map = component::evaluatePlanetHeights(g_heightGraph, "heights", 16, 5);
	const auto key = component::getPlanetHeightsKey(g_heightGraph, 16, 5);
	const auto bytes = component::encodePlanetHeights(map, key);
	const auto decoded = component::decodePlanetHeights(bytes, key);
	ASSERT_TRUE(decoded.has_value());
	EXPECT_EQ(*decoded, map);
	EXPECT_FALSE(component::decodePlanetHeights(bytes, component::getPlanetHeightsKey(g_heightGraph, 16, 6)));
	EXPECT_FALSE(component::decodePlanetHeights(std::span{bytes}.first(bytes.size() - 1), key));
	EXPECT_FALSE(component::decodePlanetHeights(std::span{bytes}.first(10), key));
	auto badMagic = bytes;
	badMagic[0] = 'X';
	EXPECT_FALSE(component::decodePlanetHeights(badMagic, key));
	auto badVersion = bytes;
	badVersion[4] = 0xff;
	EXPECT_FALSE(component::decodePlanetHeights(badVersion, key));
	// A map wider than 2048 cells goes in 16 bits a cell.
	const auto wide = renderer::PlanetHeightMap::fromValues({4096, 2}, std::vector<float>(size_t{4096} * 2, 0.75f));
	const auto packed = component::encodePlanetHeights(wide, key);
	EXPECT_LT(packed.size(), size_t{4096} * 2 * sizeof(float));
	const auto read = component::decodePlanetHeights(packed, key);
	ASSERT_TRUE(read.has_value());
	EXPECT_EQ(*read, wide);
}

TEST_F(PlanetTest, APlanetLoadsItsBakedHeightsAndIgnoresAStaleOne) {
	// Read relative to the working directory, as an asset directory or the pack would serve it.
	const std::string graph = std::string{g_heightGraph} + "# baked heights test\n";
	const auto key = component::getPlanetHeightsKey(graph, 16, 5);
	const std::filesystem::path baked{component::getBakedPlanetHeightsPath(key)};
	std::filesystem::create_directories(baked.parent_path());
	const auto evaluated = component::evaluatePlanetHeights(graph, "heights", 16, 5);
	ASSERT_FALSE(evaluated.values.empty());
	EXPECT_EQ(component::loadPlanetHeights(graph, "heights", 16, 5), evaluated);

	const renderer::PlanetHeightMap flat{.size = {16, 16}, .values = std::vector<float>(256, 0.25f), .packed = {}};
	const auto write = [&baked](const std::vector<uint8_t>& iBytes) -> void {
		std::ofstream file{baked, std::ios::binary};
		file.write(reinterpret_cast<const char*>(iBytes.data()), static_cast<std::streamsize>(iBytes.size()));
	};
	write(component::encodePlanetHeights(flat, key));
	EXPECT_EQ(component::loadPlanetHeights(graph, "heights", 16, 5), flat);
	// Another seed or an edited graph has another key: the map baked for this one is not theirs.
	EXPECT_EQ(component::loadPlanetHeights(graph, "heights", 16, 6),
			  component::evaluatePlanetHeights(graph, "heights", 16, 6));
	EXPECT_EQ(component::loadPlanetHeights(g_heightGraph, "heights", 16, 5),
			  component::evaluatePlanetHeights(g_heightGraph, "heights", 16, 5));
	// A map baked for another key, found at the path of this one, is stale.
	write(component::encodePlanetHeights(flat, component::getPlanetHeightsKey(g_tileGraph, 16, 5)));
	EXPECT_EQ(component::loadPlanetHeights(graph, "heights", 16, 5), evaluated);
	std::filesystem::remove(baked);
	std::error_code error;
	std::filesystem::remove(baked.parent_path(), error);
	std::filesystem::remove(baked.parent_path().parent_path(), error);
}

TEST_F(PlanetTest, TheComponentRoundTripsThroughTheSceneFile) {
	const auto scene = mkShared<Scene>();
	auto entity = scene->createEntityWithUUID(11, "World");
	auto& planet = entity.addComponent<component::Planet>();
	planet.graph = "pcg/planet.owlpcg";
	planet.seed = 99;
	planet.heightResolution = 64;
	planet.eclipses = true;
	planet.settings.radius = 6.4e6;
	planet.settings.atmosphere = false;
	planet.settings.lowColor = {0.1f, 0.2f, 0.3f};
	planet.settings.scaledSpaceDistance = 5e7;
	planet.settings.layered = true;
	planet.settings.layers[2].texture = "nam:textures/rock.png";
	planet.settings.layers[2].tiling = 33.f;
	planet.settings.layers[3].color = {0.5f, 0.6f, 0.7f};
	planet.settings.layers[3].minSlope = 0.3f;
	planet.settings.layers[2].minAltitude = 0.55f;
	planet.settings.layers[3].facingAxis = {1.f, 0.f, 0.f};
	planet.settings.layers[3].minFacing = 0.2f;
	planet.settings.layers[3].facingBlend = 0.1f;
	planet.settings.landforms.push_back({.kind = renderer::PlanetLandformKind::Band,
										 .axis = {0.f, 0.f, 1.f},
										 .angle = 80.f,
										 .width = 6.f,
										 .height = -0.15f});
	planet.settings.layers.push_back(renderer::makePlanetBiomeLayers(renderer::PlanetBiome::Desert)[1]);
	planet.settings.biomeFrequency = 7.f;
	planet.settings.textureFadeEnd = 9000.f;
	planet.settings.geomorphRange = 0.6f;
	planet.settings.detailOctaves = 6;
	planet.settings.detailLacunarity = 2.5f;
	planet.settings.detailGain = 0.4f;
	planet.settings.detailMask = 0.7f;
	planet.settings.microAmplitude = 0.3f;
	planet.settings.microWavelength = 1.5f;
	planet.settings.aerialDistance = 2500.f;
	planet.settings.atmosphereContinuous = true;
	planet.settings.atmosphereVeilObjects = true;
	planet.settings.ocean = true;
	planet.settings.liquids.front().shallowColor = {0.2f, 0.5f, 0.6f};
	planet.settings.liquids.front().depth = 75.f;
	planet.settings.liquids.front().roughness = 0.2f;
	planet.settings.liquids.front().clarity = 3.5f;
	planet.settings.liquids.push_back(renderer::PlanetLiquid::preset(renderer::PlanetLiquidPreset::Lava));
	planet.settings.seaLiquid = "lava";
	planet.settings.waves = true;
	planet.settings.waveHeight = 0.7f;
	planet.settings.foamDepth = 2.5f;
	planet.settings.seabed = true;
	planet.settings.layers[1].roughness = 0.8f;
	planet.settings.layers[2].normal = "nam:textures/rock_normal.png";
	planet.settings.scatter.push_back({.mesh = "meshes/rock.glb",
									   .density = 0.01f,
									   .maxSlope = 0.3f,
									   .layers = {"sand", "rock"},
									   .distance = 250.f,
									   .seed = 9,
									   .castShadows = false,
									   .shadowDistance = 40.f,
									   .impostorDistance = 120.f,
									   .groundColor = {0.1f, 0.3f, 0.2f},
									   .groundRoughness = 0.7f,
									   .groundCover = 0.6f});
	planet.settings.nightLights = "nam:textures/city_lights.png";
	planet.settings.nightIntensity = 120.f;
	planet.settings.overlay = "runtime://scan";
	planet.settings.stamps = {renderer::PlanetStamp{.kind = renderer::PlanetStampKind::Dig,
													.direction = {1.f, 0.f, 0.f},
													.radius = 12.f,
													.falloff = 3.f,
													.height = 4.f}};
	planet.settings.overlayBlend = renderer::PlanetOverlayBlend::Emit;
	planet.settings.overlayOpacity = 0.5f;
	planet.settings.overlayEmission = 300.f;
	planet.distinctSides = true;
	planet.referenceResolution = 32;
	planet.collision.enabled = false;
	planet.collision.patchSize = 12.5f;
	planet.collision.patchResolution = 6;
	const auto text = SceneSerializer(scene).serializeToString();
	const auto loaded = mkShared<Scene>();
	ASSERT_TRUE(SceneSerializer(loaded).deserializeFromBuffer(std::vector<uint8_t>{text.begin(), text.end()}));
	const auto copy = loaded->findEntityByUUID(11);
	ASSERT_TRUE(copy.hasComponent<component::Planet>());
	const auto& read = copy.getComponent<component::Planet>();
	EXPECT_EQ(read.graph, "pcg/planet.owlpcg");
	EXPECT_EQ(read.seed, 99u);
	EXPECT_EQ(read.heightResolution, 64u);
	EXPECT_TRUE(read.distinctSides);
	EXPECT_EQ(read.referenceResolution, 32u);
	EXPECT_TRUE(read.eclipses);
	EXPECT_EQ(read.settings, planet.settings.clamped());
	EXPECT_TRUE(read.settings.layered);
	EXPECT_EQ(read.settings.layers[2].texture, "nam:textures/rock.png");
	EXPECT_FLOAT_EQ(read.settings.layers[2].tiling, 33.f);
	EXPECT_FLOAT_EQ(read.settings.geomorphRange, 0.6f);
	EXPECT_EQ(read.settings.detailOctaves, 6u);
	EXPECT_FLOAT_EQ(read.settings.detailLacunarity, 2.5f);
	EXPECT_FLOAT_EQ(read.settings.detailGain, 0.4f);
	EXPECT_FLOAT_EQ(read.settings.detailMask, 0.7f);
	EXPECT_FLOAT_EQ(read.settings.microAmplitude, 0.3f);
	EXPECT_FLOAT_EQ(read.settings.microWavelength, 1.5f);
	EXPECT_FLOAT_EQ(read.settings.aerialDistance, 2500.f);
	EXPECT_TRUE(read.settings.atmosphereContinuous);
	EXPECT_TRUE(read.settings.atmosphereVeilObjects);
	EXPECT_TRUE(read.settings.ocean);
	EXPECT_FLOAT_EQ(read.settings.liquids.front().depth, 75.f);
	EXPECT_FLOAT_EQ(read.settings.liquids.front().roughness, 0.2f);
	EXPECT_FLOAT_EQ(read.settings.liquids.front().clarity, 3.5f);
	ASSERT_EQ(read.settings.liquids.size(), 2u);
	EXPECT_EQ(read.settings.getSeaLiquid().name, "lava");
	EXPECT_EQ(read.settings.getSeaLiquid(), renderer::PlanetLiquid::preset(renderer::PlanetLiquidPreset::Lava));
	EXPECT_TRUE(read.settings.waves);
	EXPECT_FLOAT_EQ(read.settings.waveHeight, 0.7f);
	EXPECT_FLOAT_EQ(read.settings.foamDepth, 2.5f);
	EXPECT_TRUE(read.settings.seabed);
	EXPECT_FLOAT_EQ(read.settings.layers[1].roughness, 0.8f);
	EXPECT_FLOAT_EQ(read.settings.layers[0].roughness, 0.5f);
	EXPECT_EQ(read.settings.layers[2].normal, "nam:textures/rock_normal.png");
	EXPECT_TRUE(read.settings.layers[0].normal.empty());
	ASSERT_EQ(read.settings.scatter.size(), 1u);
	EXPECT_EQ(read.settings.scatter[0], planet.settings.scatter[0].clamped());
	EXPECT_FLOAT_EQ(read.settings.scatter[0].groundCover, 0.6f);
	EXPECT_FLOAT_EQ(read.settings.scatter[0].groundColor.y(), 0.3f);
	EXPECT_EQ(read.settings.nightLights, "nam:textures/city_lights.png");
	EXPECT_FLOAT_EQ(read.settings.nightIntensity, 120.f);
	EXPECT_EQ(read.settings.overlay, "runtime://scan");
	EXPECT_EQ(read.settings.stamps, planet.settings.stamps);
	EXPECT_EQ(read.settings.overlayBlend, renderer::PlanetOverlayBlend::Emit);
	EXPECT_FLOAT_EQ(read.settings.overlayOpacity, 0.5f);
	EXPECT_FLOAT_EQ(read.settings.overlayEmission, 300.f);
	EXPECT_EQ(read.collision, planet.collision);
}

TEST_F(PlanetTest, TheShellsRoundTripAndAreClamped) {
	const auto scene = mkShared<Scene>();
	auto entity = scene->createEntityWithUUID(12, "Gas");
	auto& planet = entity.addComponent<component::Planet>();
	planet.settings.shells.push_back({.kind = renderer::PlanetShellKind::Clouds,
									  .texture = "nam:textures/clouds.png",
									  .color = {0.9f, 0.9f, 1.f},
									  .opacity = 0.6f,
									  .rotation = 30.f,
									  .spin = 1.5f,
									  .height = 40.f,
									  .volumetric = true,
									  .thickness = 900.f,
									  .coverage = 0.3f,
									  .cloudType = 0.9f,
									  .extinction = 0.02f,
									  .noiseScale = 700.f,
									  .volumetricRange = 5000.f});
	planet.settings.shells.push_back(
			{.kind = renderer::PlanetShellKind::Ring, .texture = {}, .innerRadius = 1.5f, .outerRadius = 3.f});
	const auto text = SceneSerializer(scene).serializeToString();
	const auto loaded = mkShared<Scene>();
	ASSERT_TRUE(SceneSerializer(loaded).deserializeFromBuffer(std::vector<uint8_t>{text.begin(), text.end()}));
	const auto& read = loaded->findEntityByUUID(12).getComponent<component::Planet>().settings;
	ASSERT_EQ(read.shells.size(), 2u);
	EXPECT_EQ(read.shells[0].texture, "nam:textures/clouds.png");
	EXPECT_FLOAT_EQ(read.shells[0].spin, 1.5f);
	EXPECT_FLOAT_EQ(read.shells[0].height, 40.f);
	EXPECT_TRUE(read.shells[0].volumetric);
	EXPECT_FLOAT_EQ(read.shells[0].thickness, 900.f);
	EXPECT_FLOAT_EQ(read.shells[0].coverage, 0.3f);
	EXPECT_FLOAT_EQ(read.shells[0].cloudType, 0.9f);
	EXPECT_FLOAT_EQ(read.shells[0].extinction, 0.02f);
	EXPECT_FLOAT_EQ(read.shells[0].noiseScale, 700.f);
	EXPECT_FLOAT_EQ(read.shells[0].volumetricRange, 5000.f);
	EXPECT_FALSE(read.shells[1].volumetric);
	EXPECT_EQ(read.shells[1].kind, renderer::PlanetShellKind::Ring);
	EXPECT_FLOAT_EQ(read.shells[1].outerRadius, 3.f);
	renderer::PlanetSettings crowded;
	crowded.shells.assign(9, {});
	crowded.shells[0].opacity = 7.f;
	crowded.shells[0].coverage = 3.f;
	crowded.shells[0].thickness = -4.f;
	crowded.shells[1].innerRadius = 5.f;
	crowded.shells[1].outerRadius = 2.f;
	const auto clamped = crowded.clamped();
	EXPECT_EQ(clamped.shells.size(), renderer::g_planetMaxShells);
	EXPECT_FLOAT_EQ(clamped.shells[0].opacity, 1.f);
	EXPECT_FLOAT_EQ(clamped.shells[0].coverage, 1.f);
	EXPECT_FLOAT_EQ(clamped.shells[0].thickness, 1.f);
	EXPECT_GT(clamped.shells[1].outerRadius, clamped.shells[1].innerRadius);
}

TEST_F(PlanetTest, CollisionSettingsAreClamped) {
	component::PlanetCollision collision;
	collision.patchSize = -3.f;
	collision.patchResolution = 1000;
	const auto clamped = collision.clamped();
	EXPECT_FLOAT_EQ(clamped.patchSize, component::PlanetCollision::minPatchSize);
	EXPECT_EQ(clamped.patchResolution, component::PlanetCollision::maxPatchResolution);
	collision.patchSize = std::numeric_limits<float>::quiet_NaN();
	EXPECT_FLOAT_EQ(collision.clamped().patchSize, component::PlanetCollision{}.patchSize);
}

TEST_F(PlanetTest, TheGroundIsReadInTheFrameOfThePlanet) {
	auto scene = mkShared<Scene>();
	scene->shiftWorldOrigin({5e8, 0.0, 0.0});
	auto planet = scene->createEntity("Planet");
	auto& component = planet.addComponent<component::Planet>();
	component.settings.radius = 2000.0;
	component.settings.heightScale = 100.f;
	component.settings.seaLevel = 0.f;
	planet.addComponent<component::WorldPosition>().position = {5e8 + 100.0, 0.0, 0.0};
	planet.getComponent<component::Transform>().transform.rotation() = {0.f, 0.f, std::numbers::pi_v<float> * 0.5f};
	scene->syncWorldPositions();
	const auto frame = component::getPlanetFrame(*scene, planet);
	EXPECT_DOUBLE_EQ(frame.centre.x(), 5e8 + 100.0);
	// A quarter turn around Z: the planet's X axis points along the world Y.
	EXPECT_NEAR(frame.axisX.y(), 1.0, 1e-6);
	EXPECT_NEAR(frame.axisY.x(), -1.0, 1e-6);
	const math::vec3d point{5e8 + 100.0, 3000.0, 0.0};
	EXPECT_LT((frame.toWorld(frame.toLocal(point)) - point).norm(), 1e-6);
	const auto ground = component::getPlanetGround(planet, point);
	ASSERT_TRUE(ground.has_value());
	const math::vec3d local = frame.toLocal(ground->point);
	EXPECT_NEAR(local.x(), component.getSurface()->getSurfaceRadius({1.0, 0.0, 0.0}), 1e-3);
	EXPECT_NEAR(ground->height, local.norm() - 2000.0, 1e-6);
	EXPECT_GT(ground->normal.y(), 0.5);
	EXPECT_FALSE(component::getPlanetGround(scene->createEntity("Rock"), point).has_value());
}

TEST_F(PlanetTest, TheSurfaceIsMadeAgainOnlyWhenItsSourceChanges) {
	const auto dir = std::filesystem::temp_directory_path() / "planetTest";
	std::filesystem::create_directories(dir);
	std::ofstream{dir / "heights.owlpcg"} << g_heightGraph;
	component::Planet planet;
	planet.graph = (dir / "heights.owlpcg").string();
	planet.heightResolution = 16;
	const auto first = planet.getSurface();
	ASSERT_TRUE(first);
	EXPECT_EQ(first->getHeights().size, (math::vec2ui{16, 16}));
	EXPECT_EQ(planet.getSurface(), first);
	planet.settings.heightScale = 10.f;
	const auto second = planet.getSurface();
	EXPECT_NE(second, first);
	EXPECT_EQ(second->getHeights(), first->getHeights());
	planet.seed = 3;
	EXPECT_NE(planet.getSurface(), second);
	auto& terrain = planet.getTerrain();
	EXPECT_EQ(terrain.getSurface(), planet.getSurface());
	// A copy builds its own terrain.
	const component::Planet copy = planet;
	EXPECT_FALSE(copy.m_runtime.terrain);
	EXPECT_FALSE(copy.m_runtime.surface);
	planet.graph = (dir / "missing.owlpcg").string();
	EXPECT_TRUE(planet.getSurface()->getHeights().values.empty());
	std::filesystem::remove_all(dir);
}

TEST_F(PlanetTest, ThePlanetCentreIsItsWorldPosition) {
	auto scene = mkShared<Scene>();
	scene->shiftWorldOrigin({1e9, 0.0, 0.0});
	auto planet = scene->createEntity("Planet");
	planet.addComponent<component::Planet>();
	planet.getComponent<component::Transform>().transform.translation() = {10.f, 0.f, 0.f};
	EXPECT_DOUBLE_EQ(scene->getEntityWorldPosition(planet).x(), 1e9 + 10.0);
	planet.addComponent<component::WorldPosition>().position = {2e9, 5.0, 0.0};
	EXPECT_DOUBLE_EQ(scene->getEntityWorldPosition(planet).x(), 2e9);
	EXPECT_DOUBLE_EQ(scene->getEntityWorldPosition(planet).y(), 5.0);
}

TEST_F(PlanetTest, AChildFarFromATurningPlanetKeepsItsPlaceToTheMillimetre) {
	auto scene = mkShared<Scene>();
	auto planet = scene->createEntity("Planet");
	auto& spin = planet.addComponent<component::Spin>();
	spin.axis = {0.3f, 1.f, 0.1f};
	auto site = scene->createEntity("Site");
	scene->setParent(site, planet);
	const math::vec3 lever{600'123.f, 1'250.f, -2'000.f};
	site.getComponent<component::Transform>().transform.translation() = lever;
	for (int step = 0; step < 50; ++step) {
		spin.angle = 37.0 + 0.0013 * step;
		planet.getComponent<component::Transform>().transform.rotation() = spin.getEulerAngles();
		math::vec3d axisX;
		math::vec3d axisY;
		math::vec3d axisZ;
		spin.getAxes(axisX, axisY, axisZ);
		const math::vec3d expected = axisX * static_cast<double>(lever.x()) + axisY * static_cast<double>(lever.y()) +
									 axisZ * static_cast<double>(lever.z());
		EXPECT_LT((scene->getEntityWorldPosition(site) - expected).norm(), 1e-3) << "step " << step;
	}
}

TEST_F(PlanetTest, EveryPlanetCastingEclipsesHidesTheSun) {
	auto scene = mkShared<Scene>();
	const auto addPlanet = [&scene](const math::vec3d& iCentre, const bool iEclipses) -> Entity {
		auto planet = scene->createEntity("Planet");
		auto& component = planet.addComponent<component::Planet>();
		component.settings.radius = 500.0;
		component.eclipses = iEclipses;
		planet.addComponent<component::WorldPosition>().position = iCentre;
		return planet;
	};
	for (int index = 0; index < 24; ++index) static_cast<void>(addPlanet({0.0, 1e6 + 1e4 * index, 0.0}, true));
	static_cast<void>(addPlanet({0.0, -1e6, 0.0}, false));
	const Entity last = addPlanet({2000.0, 0.0, 0.0}, true);
	scene->syncWorldPositions();

	std::vector<renderer::SunOccluder> occluders;
	component::collectSunOccluders(*scene, entt::null, occluders);
	EXPECT_EQ(occluders.size(), 25u);
	// The last planet of the registry stands between the eye and the sun.
	EXPECT_FLOAT_EQ(renderer::computeSunVisibility({0.0, 0.0, 0.0}, {1.0, 0.0, 0.0}, 0.00465, occluders), 0.f);

	component::collectSunOccluders(*scene, static_cast<entt::entity>(last), occluders);
	EXPECT_EQ(occluders.size(), 24u);
	EXPECT_FLOAT_EQ(renderer::computeSunVisibility({0.0, 0.0, 0.0}, {1.0, 0.0, 0.0}, 0.00465, occluders), 1.f);
}

TEST_F(PlanetTest, ALayerlessPlanetFileReadsWithTheDefaultLayers) {
	const std::string text = "Scene: old\n"
							 "Entities:\n"
							 "  - Entity: 12\n"
							 "    Planet:\n"
							 "      radius: 1000\n";
	const auto loaded = mkShared<Scene>();
	ASSERT_TRUE(SceneSerializer(loaded).deserializeFromBuffer(std::vector<uint8_t>{text.begin(), text.end()}));
	const auto& read = loaded->findEntityByUUID(12).getComponent<component::Planet>();
	EXPECT_FALSE(read.settings.layered);
	EXPECT_EQ(read.settings.layers, renderer::PlanetSettings{}.layers);
	// A file without the octaves, the mask and the micro relief keeps the detail it was made with.
	EXPECT_EQ(read.settings.detailOctaves, 4u);
	EXPECT_FLOAT_EQ(read.settings.detailLacunarity, 2.f);
	EXPECT_FLOAT_EQ(read.settings.detailGain, 0.5f);
	EXPECT_FLOAT_EQ(read.settings.detailMask, 0.f);
	EXPECT_FLOAT_EQ(read.settings.microAmplitude, 0.f);
}

TEST_F(PlanetTest, TheFourFixedLayersOfAnOlderFileMapOntoTheLayerList) {
	const std::string text = "Scene: old\n"
							 "Entities:\n"
							 "  - Entity: 31\n"
							 "    Planet:\n"
							 "      layered: true\n"
							 "      sandColor: [0.7, 0.6, 0.5]\n"
							 "      rockTexture: 'nam:textures/rock.png'\n"
							 "      rockTiling: 24\n"
							 "      snowRoughness: 0.2\n"
							 "      grassNormal: 'nam:textures/grass_normal.png'\n"
							 "      rockSlope: 0.2\n"
							 "      rockBlend: 0.05\n"
							 "      snowAltitude: 0.6\n"
							 "      snowBlend: 0.08\n"
							 "      beachWidth: 0.03\n"
							 "      polarSnow: 0.4\n"
							 "      scatter:\n"
							 "        - {mesh: meshes/rock.glb, layers: 5}\n"
							 "        - {mesh: meshes/tree.glb, layers: 15}\n";
	const auto loaded = mkShared<Scene>();
	ASSERT_TRUE(SceneSerializer(loaded).deserializeFromBuffer(std::vector<uint8_t>{text.begin(), text.end()}));
	const auto& settings = loaded->findEntityByUUID(31).getComponent<component::Planet>().settings;
	ASSERT_EQ(settings.layers.size(), 4u);
	const auto layer = [&settings](const char* iName) -> const renderer::PlanetLayer& {
		return settings.layers[renderer::findPlanetLayer(settings, iName).value_or(0)];
	};
	EXPECT_FLOAT_EQ(layer("sand").color.x(), 0.7f);
	EXPECT_FLOAT_EQ(layer("sand").altitudeBlend, 0.03f);
	EXPECT_EQ(layer("rock").texture, "nam:textures/rock.png");
	EXPECT_FLOAT_EQ(layer("rock").tiling, 24.f);
	EXPECT_FLOAT_EQ(layer("rock").minSlope, 0.25f);
	EXPECT_FLOAT_EQ(layer("rock").slopeBlend, 0.05f);
	EXPECT_FLOAT_EQ(layer("snow").roughness, 0.2f);
	EXPECT_FLOAT_EQ(layer("snow").minAltitude, 0.68f);
	EXPECT_FLOAT_EQ(layer("snow").altitudeBlend, 0.08f);
	EXPECT_FLOAT_EQ(layer("snow").polarDrop, 0.4f);
	EXPECT_EQ(layer("grass").normal, "nam:textures/grass_normal.png");
	ASSERT_EQ(settings.scatter.size(), 2u);
	EXPECT_EQ(settings.scatter[0].layers, (std::vector<std::string>{"sand", "rock"}));
	EXPECT_TRUE(settings.scatter[1].layers.empty());
}

TEST_F(PlanetTest, ALayerKeyByNameChangesThatLayerOfTheList) {
	const auto scene = mkShared<Scene>();
	auto& planet = scene->createEntityWithUUID(32, "World").addComponent<component::Planet>();
	planet.settings.layered = true;
	planet.settings.layers = renderer::makePlanetBiomeLayers(renderer::PlanetBiome::Volcanic);
	std::string text = SceneSerializer(scene).serializeToString();
	const auto at = text.find("layered:");
	ASSERT_NE(at, std::string::npos);
	text.insert(at, "basaltRoughness: 0.15\n" + std::string(at - text.rfind('\n', at) - 1, ' '));
	const auto loaded = mkShared<Scene>();
	ASSERT_TRUE(SceneSerializer(loaded).deserializeFromBuffer(std::vector<uint8_t>{text.begin(), text.end()}));
	const auto& settings = loaded->findEntityByUUID(32).getComponent<component::Planet>().settings;
	ASSERT_EQ(settings.layers.size(), planet.settings.layers.size());
	const auto basalt = renderer::findPlanetLayer(settings, "basalt");
	ASSERT_TRUE(basalt.has_value());
	EXPECT_FLOAT_EQ(settings.layers[*basalt].roughness, 0.15f);
	EXPECT_EQ(settings.layers[0], planet.settings.layers[0]);
}

TEST_F(PlanetTest, TheSunReferenceRoundTrips) {
	const auto scene = mkShared<Scene>();
	scene->createEntityWithUUID(21, "Sun").addComponent<component::Light>();
	auto& planet = scene->createEntityWithUUID(22, "World").addComponent<component::Planet>();
	planet.sun = core::UUID{21};
	const auto text = SceneSerializer(scene).serializeToString();
	const auto loaded = mkShared<Scene>();
	ASSERT_TRUE(SceneSerializer(loaded).deserializeFromBuffer(std::vector<uint8_t>{text.begin(), text.end()}));
	EXPECT_EQ(loaded->findEntityByUUID(22).getComponent<component::Planet>().sun, core::UUID{21});
}

TEST_F(PlanetTest, TheSunIsTheReferenceElseTheBrightestDirectionalLight) {
	const auto scene = mkShared<Scene>();
	auto planet = scene->createEntityWithUUID(30, "World");
	planet.addComponent<component::Planet>();
	EXPECT_FALSE(component::getPlanetSun(planet));
	auto fill = scene->createEntityWithUUID(31, "Fill");
	fill.addComponent<component::Light>().intensity = 2000.f;
	auto sun = scene->createEntityWithUUID(32, "Sun");
	sun.addComponent<component::Light>().intensity = 100000.f;
	auto point = scene->createEntityWithUUID(33, "Lamp");
	auto& lamp = point.addComponent<component::Light>();
	lamp.type = component::Light::Type::Point;
	lamp.intensity = 1e9f;
	EXPECT_EQ(component::getPlanetSun(planet).getUUID(), core::UUID{32});
	planet.getComponent<component::Planet>().sun = core::UUID{31};
	EXPECT_EQ(component::getPlanetSun(planet).getUUID(), core::UUID{31});
	fill.getComponent<component::Light>().enabled = false;
	EXPECT_EQ(component::getPlanetSun(planet).getUUID(), core::UUID{32});
	planet.getComponent<component::Planet>().sun = core::UUID{33};
	EXPECT_EQ(component::getPlanetSun(planet).getUUID(), core::UUID{32});
}

TEST_F(PlanetTest, TheBaseShapeRoundTripsAndShapesTheGround) {
	const auto scene = mkShared<Scene>();
	auto& planet = scene->createEntityWithUUID(41, "Pebble").addComponent<component::Planet>();
	planet.settings.radius = 300.0;
	planet.settings.heightScale = 0.f;
	planet.settings.detailAmplitude = 0.f;
	planet.settings.seaLevel = 0.f;
	planet.settings.shape.kind = renderer::PlanetShapeKind::Spheres;
	planet.settings.shape.spheres = {renderer::PlanetShapeSphere{.centre = {-0.4f, 0.f, 0.f}, .radius = 0.55f},
									 renderer::PlanetShapeSphere{.centre = {0.45f, 0.1f, 0.f}, .radius = 0.4f}};
	planet.settings.shape.smoothness = 0.3f;
	planet.settings.shape.noiseAmplitude = 0.02f;
	const auto text = SceneSerializer(scene).serializeToString();
	EXPECT_NE(text.find("shape:"), std::string::npos);
	const auto loaded = mkShared<Scene>();
	ASSERT_TRUE(SceneSerializer(loaded).deserializeFromBuffer(std::vector<uint8_t>{text.begin(), text.end()}));
	auto& read = loaded->findEntityByUUID(41).getComponent<component::Planet>();
	EXPECT_EQ(read.settings.shape, planet.settings.shape.clamped());
	const auto tip = read.getGround({1000.0, 0.0, 0.0});
	const auto side = read.getGround({0.0, 0.0, 1000.0});
	EXPECT_GT(tip.point.norm(), side.point.norm() * 1.3);
	// A sphere writes no shape.
	const auto plain = mkShared<Scene>();
	plain->createEntityWithUUID(42, "Round").addComponent<component::Planet>();
	EXPECT_EQ(SceneSerializer(plain).serializeToString().find("shape:"), std::string::npos);
}

TEST_F(PlanetTest, ABodyWithoutASeaRoundTripsThroughTheSceneFile) {
	const auto scene = mkShared<Scene>();
	auto& planet = scene->createEntityWithUUID(43, "Dry").addComponent<component::Planet>();
	planet.settings.sea = false;
	const auto text = SceneSerializer(scene).serializeToString();
	EXPECT_NE(text.find("sea: false"), std::string::npos);
	const auto loaded = mkShared<Scene>();
	ASSERT_TRUE(SceneSerializer(loaded).deserializeFromBuffer(std::vector<uint8_t>{text.begin(), text.end()}));
	EXPECT_FALSE(loaded->findEntityByUUID(43).getComponent<component::Planet>().settings.sea);
	// A body with a sea writes no key.
	planet.settings.sea = true;
	EXPECT_EQ(SceneSerializer(scene).serializeToString().find("sea: "), std::string::npos);
}

TEST_F(PlanetTest, AFreeShapeWithLandformsKeepsItsSurfaceFromCallToCall) {
	component::Planet planet;
	planet.settings.radius = 11000.0;
	planet.settings.shape.kind = renderer::PlanetShapeKind::Spheres;
	planet.settings.shape.spheres = {renderer::PlanetShapeSphere{.centre = {-0.25f, 0.f, 0.05f}, .radius = 0.66f},
									 renderer::PlanetShapeSphere{.centre = {0.42f, -0.06f, -0.05f}, .radius = 0.48f}};
	planet.settings.shape.smoothness = 0.4f;
	planet.settings.shape.noiseAmplitude = 0.08f;
	// Directions that are not unit vectors, as an author types them.
	for (const auto& axis:
		 {math::vec3{0.3f, -0.7f, 0.65f}, math::vec3{0.81f, 0.33f, -0.12f}, math::vec3{1.f, 2.f, 3.f}})
		planet.settings.landforms.push_back({.kind = renderer::PlanetLandformKind::Cap,
											 .axis = axis,
											 .angle = 25.f,
											 .width = 8.f,
											 .height = -0.93f});
	planet.settings.stamps.push_back({.kind = renderer::PlanetStampKind::Flatten,
									  .direction = {0.2f, 0.9f, -0.4f},
									  .radius = 300.f,
									  .falloff = 100.f,
									  .height = 0.f});
	planet.settings.layers.front().facingAxis = {0.4f, 0.1f, 0.9f};
	const auto clamped = planet.settings.clamped();
	EXPECT_EQ(clamped.clamped(), clamped);
	const auto first = planet.getSurface();
	ASSERT_TRUE(first);
	EXPECT_EQ(planet.getSurface(), first);
	const auto ground = planet.getGround({20000.0, 0.0, 0.0});
	EXPECT_GT(ground.point.norm(), 0.0);
	EXPECT_EQ(planet.getSurface(), first);
}

TEST_F(PlanetTest, AMeshShapeReadsItsRadiusMap) {
	const auto mesh = test::getTestAssetsPath("render_tests") / "meshes" / "textured_cube.glb";
	const auto map = component::loadPlanetShapeMap(mesh.string());
	ASSERT_EQ(map.resolution, renderer::g_planetShapeMapResolution);
	// A cube seen from its centre: the corners are the farthest, the face centres 1 / sqrt(3) of them.
	EXPECT_NEAR(map.sample({1.0, 0.0, 0.0}), 1.0 / std::sqrt(3.0), 0.02);
	EXPECT_NEAR(map.sample(math::vec3d{1.0, 1.0, 1.0}.normalized()), 1.0, 0.02);
	EXPECT_TRUE(component::loadPlanetShapeMap("meshes/none.glb").radii.empty());
	const auto surface = component::buildPlanetSurface({}, 1, 16, [&mesh]() -> renderer::PlanetSettings {
		renderer::PlanetSettings settings;
		settings.shape.kind = renderer::PlanetShapeKind::Mesh;
		settings.shape.mesh = mesh.string();
		return settings;
	}());
	EXPECT_EQ(surface->getShapeMap(), map);
}

TEST(Planet, AStampLevelsTheGroundWhereItIsAdded) {
	Scene scene;
	auto entity = scene.createEntity("pad site");
	auto& planet = entity.addComponent<component::Planet>();
	planet.settings.radius = 1000.0;
	planet.settings.heightScale = 100.f;
	planet.settings.seaLevel = 0.f;
	planet.settings.detailAmplitude = 0.f;
	planet.requestSurface(nullptr);
	const renderer::PlanetStamp pad{.direction = {0.f, 0.f, 1.f}, .radius = 20.f};
	EXPECT_EQ(component::addPlanetStamp(entity, pad, true), 1u);
	const auto& stamps = entity.getComponent<component::Planet>().settings.stamps;
	ASSERT_EQ(stamps.size(), 1u);
	EXPECT_GT(stamps.front().height, 0.f) << "the height of the ground at the centre";
	const Entity bare = scene.createEntity("bare");
	EXPECT_EQ(component::addPlanetStamp(bare, pad, true), 0u);
}
