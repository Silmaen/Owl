/**
 * @file Star_test.cpp
 * @author Silmaen
 * @date 26/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/component/components.h>

#include <cmath>
#include <numbers>

using namespace owl;
using namespace owl::scene;

namespace {

class StarTest : public ::testing::Test {
protected:
	void SetUp() override { core::Log::init(core::Log::Level::Off); }
	void TearDown() override { core::Log::invalidate(); }

	static auto makeStar(Scene& ioScene, const math::vec3d& iPosition, const float iIntensity) -> Entity {
		auto entity = ioScene.createEntity("Star");
		auto& light = entity.addComponent<component::Light>();
		light.intensity = iIntensity;
		entity.addComponent<component::WorldPosition>().position = iPosition;
		ioScene.syncWorldPositions();
		entity.addComponent<component::Star>();
		return entity;
	}
};

}// namespace

TEST_F(StarTest, TheIlluminanceFallsWithTheSquareOfTheDistance) {
	component::Star star;
	star.referenceDistance = 1000.;
	EXPECT_DOUBLE_EQ(star.getFalloff(1000.), 1.);
	EXPECT_DOUBLE_EQ(star.getFalloff(2000.), 0.25);
	EXPECT_DOUBLE_EQ(star.getFalloff(500.), 4.);
	star.referenceDistance = 0.;
	EXPECT_DOUBLE_EQ(star.getFalloff(1.e12), 1.);
}

TEST_F(StarTest, TheApparentRadiusShrinksWithTheDistance) {
	component::Star star;
	star.radius = 10.;
	EXPECT_NEAR(star.getAngularRadius(20.), std::numbers::pi / 6., 1e-12);
	EXPECT_NEAR(star.getAngularRadius(1.e6), 1.e-5, 1e-12);
	EXPECT_DOUBLE_EQ(star.getAngularRadius(5.), std::numbers::pi / 2.);
	star.radius = 0.;
	EXPECT_DOUBLE_EQ(star.getAngularRadius(20.), 0.);
}

TEST_F(StarTest, TheTemperatureGivesTheColourOfABlackBody) {
	const auto red = component::Star::colorOfTemperature(3000.f);
	EXPECT_FLOAT_EQ(red.x(), 1.f);
	EXPECT_LT(red.z(), 0.5f * red.x());
	const auto sun = component::Star::colorOfTemperature(component::g_solarTemperature);
	EXPECT_FLOAT_EQ(sun.x(), 1.f);
	EXPECT_GT(sun.z(), 0.8f);
	const auto blue = component::Star::colorOfTemperature(20000.f);
	EXPECT_FLOAT_EQ(blue.z(), 1.f);
	EXPECT_LT(blue.x(), blue.z());
}

TEST_F(StarTest, AReceiverIsLitFromWhereTheStarStandsForIt) {
	Scene scene;
	const auto sun = makeStar(scene, {0., 0., 0.}, 1000.f);
	auto& star = sun.getComponent<component::Star>();
	star.referenceDistance = 1.e9;
	star.radius = 1.e7;
	const auto near = component::getStarLight(sun, {1.e9, 0., 0.});
	EXPECT_TRUE(near.star);
	EXPECT_NEAR(near.toLight.x(), -1., 1e-12);
	EXPECT_NEAR(near.illuminance.y(), 1000.f, 1e-2f);
	EXPECT_NEAR(near.angularRadius, 1.e-2f, 1e-5f);
	// A giant on the other side, twice as far: lit from the other side, a quarter of the light.
	const auto far = component::getStarLight(sun, {0., 0., -2.e9});
	EXPECT_NEAR(far.toLight.z(), 1., 1e-12);
	EXPECT_NEAR(far.illuminance.y(), 250.f, 1e-2f);
	EXPECT_NEAR(component::getBrightness(far), 250.f, 1e-2f);
}

TEST_F(StarTest, AStarTakesTheColourOfItsTemperature) {
	Scene scene;
	const auto sun = makeStar(scene, {0., 0., 0.}, 1.f);
	sun.getComponent<component::Light>().color = {0.f, 1.f, 0.f};
	EXPECT_NEAR(component::getLightLinearColor(sun).x(), 0.f, 1e-6f);
	sun.getComponent<component::Star>().temperature = 3000.f;
	EXPECT_NEAR(component::getLightLinearColor(sun).x(), 1.f, 1e-6f);
}

TEST_F(StarTest, APlainDirectionalLightKeepsItsDirection) {
	Scene scene;
	auto entity = scene.createEntity("Sun");
	auto& light = entity.addComponent<component::Light>();
	light.intensity = 500.f;
	light.angularRadius = 0.01f;
	// Pointing down -Y: the light comes from +Y.
	entity.getComponent<component::Transform>().transform.rotation() = {-std::numbers::pi_v<float> / 2.f, 0.f, 0.f};
	const auto seen = component::getStarLight(entity, {1.e12, 0., 0.});
	EXPECT_FALSE(seen.star);
	EXPECT_NEAR(seen.toLight.y(), 1., 1e-6);
	EXPECT_NEAR(seen.illuminance.x(), 500.f, 1e-3f);
	EXPECT_NEAR(seen.angularRadius, 0.01f, 1e-7f);
}

TEST_F(StarTest, AnEntityWithoutLightGivesNoLight) {
	Scene scene;
	const auto entity = scene.createEntity("Nothing");
	EXPECT_NEAR(component::getBrightness(component::getStarLight(entity, {})), 0.f, 1e-9f);
	EXPECT_NEAR(component::getLightLinearColor(entity).y(), 0.f, 1e-9f);
}
