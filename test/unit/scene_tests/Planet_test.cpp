/**
 * @file Planet_test.cpp
 * @author Silmaen
 * @date 30/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/SceneSerializer.h>
#include <scene/component/components.h>
#include <scene/pcg/PcgGraph.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <numbers>
#include <string>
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
	planet.settings.rockSlope = 0.3f;
	planet.settings.snowAltitude = 0.55f;
	planet.settings.biomeFrequency = 7.f;
	planet.settings.textureFadeEnd = 9000.f;
	planet.settings.geomorphRange = 0.6f;
	planet.settings.aerialDistance = 2500.f;
	planet.settings.atmosphereContinuous = true;
	planet.settings.ocean = true;
	planet.settings.liquids.front().shallowColor = {0.2f, 0.5f, 0.6f};
	planet.settings.liquids.front().depth = 75.f;
	planet.settings.liquids.front().roughness = 0.2f;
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
									   .layers = 5u,
									   .distance = 250.f,
									   .seed = 9});
	planet.settings.nightLights = "nam:textures/city_lights.png";
	planet.settings.nightIntensity = 120.f;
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
	EXPECT_TRUE(read.eclipses);
	EXPECT_EQ(read.settings, planet.settings.clamped());
	EXPECT_TRUE(read.settings.layered);
	EXPECT_EQ(read.settings.layers[2].texture, "nam:textures/rock.png");
	EXPECT_FLOAT_EQ(read.settings.layers[2].tiling, 33.f);
	EXPECT_FLOAT_EQ(read.settings.geomorphRange, 0.6f);
	EXPECT_FLOAT_EQ(read.settings.aerialDistance, 2500.f);
	EXPECT_TRUE(read.settings.atmosphereContinuous);
	EXPECT_TRUE(read.settings.ocean);
	EXPECT_FLOAT_EQ(read.settings.liquids.front().depth, 75.f);
	EXPECT_FLOAT_EQ(read.settings.liquids.front().roughness, 0.2f);
	ASSERT_EQ(read.settings.liquids.size(), 2u);
	EXPECT_EQ(read.settings.getSeaLiquid().name, "lava");
	EXPECT_FLOAT_EQ(read.settings.getSeaLiquid().emission, 8000.f);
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
	EXPECT_EQ(read.settings.nightLights, "nam:textures/city_lights.png");
	EXPECT_FLOAT_EQ(read.settings.nightIntensity, 120.f);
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
									  .height = 40.f});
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
	EXPECT_EQ(read.shells[1].kind, renderer::PlanetShellKind::Ring);
	EXPECT_FLOAT_EQ(read.shells[1].outerRadius, 3.f);
	renderer::PlanetSettings crowded;
	crowded.shells.assign(9, {});
	crowded.shells[0].opacity = 7.f;
	crowded.shells[1].innerRadius = 5.f;
	crowded.shells[1].outerRadius = 2.f;
	const auto clamped = crowded.clamped();
	EXPECT_EQ(clamped.shells.size(), renderer::g_planetMaxShells);
	EXPECT_FLOAT_EQ(clamped.shells[0].opacity, 1.f);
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

TEST_F(PlanetTest, ALayerlessPlanetFileReadsWithTheDefaultLayers) {
	const auto scene = mkShared<Scene>();
	scene->createEntityWithUUID(12, "Old").addComponent<component::Planet>();
	std::string text = SceneSerializer(scene).serializeToString();
	for (const char* key: {"layered", "rockSlope"}) {
		const auto at = text.find(std::string{key} + ":");
		ASSERT_NE(at, std::string::npos);
		text.erase(at, text.find('\n', at) - at);
	}
	const auto loaded = mkShared<Scene>();
	ASSERT_TRUE(SceneSerializer(loaded).deserializeFromBuffer(std::vector<uint8_t>{text.begin(), text.end()}));
	const auto& read = loaded->findEntityByUUID(12).getComponent<component::Planet>();
	EXPECT_FALSE(read.settings.layered);
	EXPECT_FLOAT_EQ(read.settings.rockSlope, renderer::PlanetSettings{}.rockSlope);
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
