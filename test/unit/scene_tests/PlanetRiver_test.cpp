/**
 * @file PlanetRiver_test.cpp
 * @author Silmaen
 * @date 22/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/SceneSerializer.h>
#include <scene/component/components.h>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

using namespace owl;
using namespace owl::scene;

namespace {

class PlanetRiverTest : public ::testing::Test {
protected:
	void SetUp() override { core::Log::init(core::Log::Level::Off); }
	void TearDown() override { core::Log::invalidate(); }
};

// A planet of 1000 m with a river child crossing its +Z pole along X.
auto addRiverPlanet(Scene& ioScene) -> std::pair<Entity, Entity> {
	auto planetEntity = ioScene.createEntityWithUUID(31, "Planet");
	auto& planet = planetEntity.addComponent<component::Planet>();
	planet.settings.radius = 1000.0;
	planet.settings.heightScale = 100.f;
	planet.settings.seaLevel = 0.2f;
	planet.settings.detailAmplitude = 0.f;
	auto river = ioScene.createEntityWithUUID(32, "River");
	auto& spline = river.addComponent<component::Spline>();
	spline.curve.setPoints({{.position = {-100.f, 0.f, 1000.f}, .tangentIn = {}, .tangentOut = {}},
							{.position = {100.f, 0.f, 1000.f}, .tangentIn = {}, .tangentOut = {}}});
	auto& bed = river.addComponent<component::PlanetRiver>();
	bed.width = 10.f;
	bed.depth = 6.f;
	bed.falloff = 4.f;
	bed.liquid = "water";
	ioScene.setParent(river, planetEntity);
	return {planetEntity, river};
}

}// namespace

TEST_F(PlanetRiverTest, TheComponentRoundTripsThroughTheSceneFile) {
	const auto scene = mkShared<Scene>();
	auto [planet, river] = addRiverPlanet(*scene);
	river.getComponent<component::PlanetRiver>().fill = 0.5f;
	river.getComponent<component::PlanetRiver>().liquid.clear();
	river.getComponent<component::PlanetRiver>().lake = true;
	river.getComponent<component::PlanetRiver>().shoreNoise = 2.5f;
	const auto text = SceneSerializer(scene).serializeToString();
	const auto loaded = mkShared<Scene>();
	ASSERT_TRUE(SceneSerializer(loaded).deserializeFromBuffer(std::vector<uint8_t>{text.begin(), text.end()}));
	const auto copy = loaded->findEntityByUUID(32);
	ASSERT_TRUE(copy.hasComponent<component::PlanetRiver>());
	EXPECT_EQ(copy.getComponent<component::PlanetRiver>(), river.getComponent<component::PlanetRiver>());
}

TEST_F(PlanetRiverTest, ThePlanetReadsTheRiversOfItsChildren) {
	Scene scene;
	auto [planet, river] = addRiverPlanet(scene);
	// A river without a spline, or not a child of the planet, is not one of its rivers.
	auto loose = scene.createEntity("Loose");
	loose.addComponent<component::PlanetRiver>();
	scene.setParent(loose, planet);
	auto far = scene.createEntity("Far");
	far.addComponent<component::Spline>();
	far.addComponent<component::PlanetRiver>();
	const auto rivers = component::collectPlanetRivers(scene, planet);
	ASSERT_EQ(rivers.size(), 1u);
	EXPECT_FLOAT_EQ(rivers.front().width, 10.f);
	EXPECT_FLOAT_EQ(rivers.front().depth, 6.f);
	EXPECT_EQ(rivers.front().liquid, "water");
	ASSERT_GE(rivers.front().points.size(), 2u);
	EXPECT_NEAR(rivers.front().points.front().x(), -100.0, 1e-3);
	EXPECT_NEAR(rivers.front().points.back().x(), 100.0, 1e-3);
	// The transform of the river entity places its points in the frame of the planet.
	river.getComponent<component::Transform>().transform.translation() = {0.f, 50.f, 0.f};
	EXPECT_NEAR(component::collectPlanetRivers(scene, planet).front().points.front().y(), 50.0, 1e-3);
}

TEST_F(PlanetRiverTest, ASyncedRiverCarvesTheGroundOfThePlanet) {
	Scene scene;
	auto [planetEntity, river] = addRiverPlanet(scene);
	auto& planet = planetEntity.getComponent<component::Planet>();
	const math::vec3d onBed{0.0, 0.0, 1000.0};
	const double before = planet.getGround(onBed).height;
	const auto first = planet.getSurface();
	component::syncPlanetRivers(scene, planetEntity);
	EXPECT_EQ(planet.m_runtime.rivers.size(), 1u);
	const auto carved = planet.getSurface();
	EXPECT_NE(carved, first);
	EXPECT_EQ(carved->getHeights(), first->getHeights());
	EXPECT_NEAR(before - planet.getGround(onBed).height, 6.0, 1e-2);
	// The same rivers keep the surface.
	component::syncPlanetRivers(scene, planetEntity);
	EXPECT_EQ(planet.getSurface(), carved);
	scene.destroyEntity(river);
	component::syncPlanetRivers(scene, planetEntity);
	EXPECT_TRUE(planet.m_runtime.rivers.empty());
	EXPECT_NEAR(planet.getGround(onBed).height, before, 1e-9);
}

TEST_F(PlanetRiverTest, AnOldPlanetFileReadsItsSeaIntoAWaterLiquid) {
	constexpr auto g_text = R"(Scene: Old
FormatVersion: 7
Entities:
- Entity: 21
  Tag: {tag: Old}
  Planet:
    radius: 500
    seaColor: [0.1, 0.2, 0.3]
    ocean: true
    oceanShallowColor: [0.4, 0.5, 0.6]
    oceanDepth: 25
    seaRoughness: 0.2
)";
	const std::string text{g_text};
	const auto loaded = mkShared<Scene>();
	ASSERT_TRUE(SceneSerializer(loaded).deserializeFromBuffer(std::vector<uint8_t>{text.begin(), text.end()}));
	const auto& settings = loaded->findEntityByUUID(21).getComponent<component::Planet>().settings;
	ASSERT_EQ(settings.liquids.size(), 1u);
	const auto& water = settings.getSeaLiquid();
	EXPECT_EQ(water.name, "water");
	EXPECT_EQ(water.deepColor, (math::vec3{0.1f, 0.2f, 0.3f}));
	EXPECT_EQ(water.shallowColor, (math::vec3{0.4f, 0.5f, 0.6f}));
	EXPECT_FLOAT_EQ(water.depth, 25.f);
	EXPECT_FLOAT_EQ(water.roughness, 0.2f);
	EXPECT_TRUE(settings.ocean);
	EXPECT_FALSE(settings.waves);
	EXPECT_FALSE(settings.seabed);
}
