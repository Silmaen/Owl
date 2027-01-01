/**
 * @file PlanetSpin_test.cpp
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <physics/PhysicCommand.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/component/components.h>

#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <vector>

using namespace owl;
using namespace owl::physics;
using namespace owl::scene;

namespace {

auto makeFrame() -> core::Timestep {
	core::Timestep ts;
	ts.forceUpdate(std::chrono::microseconds(16'667));
	return ts;
}

void runFrames(Scene& ioScene, const int iFrames) {
	for (int f = 0; f < iFrames; ++f) ioScene.onUpdateRuntime(makeFrame(), false);
}

// A 1 km planet with 40 m of relief, pulling toward its centre, turning once in `iPeriod` seconds about +Y.
auto addPlanet(Scene& ioScene, const double iPeriod) -> Entity {
	ioScene.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	auto planet = ioScene.createEntity("Planet");
	planet.addComponent<component::WorldPosition>();
	auto& component = planet.addComponent<component::Planet>();
	component.settings.radius = 1000.0;
	component.settings.heightScale = 40.f;
	component.settings.seaLevel = 0.f;
	component.settings.detailAmplitude = 0.2f;
	component.settings.detailFrequency = 8.f;
	component.seed = 7;
	auto& source = planet.addComponent<component::GravitySource>();
	source.type = component::GravitySource::Type::Spherical;
	source.strength = 10.f;
	source.radius = 1000.f;
	planet.addComponent<component::Spin>().period = iPeriod;
	return planet;
}

auto addBox(Scene& ioScene, const math::vec3f& iPosition) -> Entity {
	auto box = ioScene.createEntity("Box");
	box.getComponent<component::Transform>().transform.translation() = iPosition;
	auto& [body] = box.addComponent<component::PhysicBody>();
	body.type = SceneBody::BodyType::Dynamic;
	body.dimension = SceneBody::Dimension::Space;
	body.shape = SceneBody::Shape::Box;
	body.friction = 1.f;
	return box;
}

auto groundRadius(Entity& ioPlanet, const math::vec3d& iPosition) -> double {
	return component::getPlanetGround(ioPlanet, iPosition).value_or(component::PlanetGround{}).point.norm();
}

// Where an entity stands in the frame of the planet: fixed while it rests on the turning ground.
auto localOf(Scene& ioScene, const Entity& iPlanet, const Entity& iEntity) -> math::vec3d {
	return component::getPlanetFrame(ioScene, iPlanet).toLocal(ioScene.getEntityWorldPosition(iEntity));
}

// Velocity of the ground under a world point of a planet turning about +Y.
auto groundVelocity(const Entity& iPlanet, const math::vec3d& iPoint) -> math::vec3f {
	const auto velocity = iPlanet.getComponent<component::Spin>().getAngularVelocity() ^ iPoint;
	return {static_cast<float>(velocity.x()), static_cast<float>(velocity.y()), static_cast<float>(velocity.z())};
}

class PlanetSpinTest : public testing::Test {
protected:
	void SetUp() override { core::Log::init(core::Log::Level::Off); }

	void TearDown() override { core::Log::invalidate(); }
};

}// namespace

TEST_F(PlanetSpinTest, ABodyRestsOnTheTurningGround) {
	Scene scene;
	// 21 m/s at the equator.
	auto planet = addPlanet(scene, 300.0);
	const double ground = groundRadius(planet, {2000.0, 0.0, 0.0});
	auto box = addBox(scene, {static_cast<float>(ground) + 1.f, 0.f, 0.f});
	scene.onStartRuntime();
	PhysicCommand::setVelocity3D(box, groundVelocity(planet, scene.getEntityWorldPosition(box)));
	runFrames(scene, 180);
	const math::vec3d settled = localOf(scene, planet, box);
	// Five seconds more: the ground under the box moves by 100 m.
	runFrames(scene, 300);
	const math::vec3d after = localOf(scene, planet, box);
	EXPECT_LT((after - settled).norm(), 0.3);
	EXPECT_NEAR(after.norm(), groundRadius(planet, scene.getEntityWorldPosition(box)) + 0.5, 0.2);
	const auto relative = PhysicCommand::getVelocity3D(box) - groundVelocity(planet, scene.getEntityWorldPosition(box));
	EXPECT_LT(relative.norm(), 0.2f);
	EXPECT_TRUE(PhysicCommand::isTouching(scene, box, planet));
	scene.onEndRuntime();
}

TEST_F(PlanetSpinTest, AWarpedBodyLandsOnTheReliefAndTurnsWithIt) {
	Scene scene;
	auto planet = addPlanet(scene, 3600.0);
	const double ground = groundRadius(planet, {2000.0, 0.0, 0.0});
	// 200 m over the relief, still over the ground.
	auto box = addBox(scene, {static_cast<float>(ground) + 200.f, 0.f, 0.f});
	scene.onStartRuntime();
	PhysicCommand::setVelocity3D(box, groundVelocity(planet, scene.getEntityWorldPosition(box)));
	runFrames(scene, 1);
	scene.setTimeScale(1000.f);
	runFrames(scene, 30);
	ASSERT_TRUE(PhysicCommand::isOnRails(scene));
	const math::vec3d landed = localOf(scene, planet, box);
	EXPECT_NEAR(landed.norm(), groundRadius(planet, scene.getEntityWorldPosition(box)) + 0.5, 0.05);
	// It stays where it landed while the planet turns under the warp.
	runFrames(scene, 60);
	EXPECT_LT((localOf(scene, planet, box) - landed).norm(), 0.01);
	// Out of the warp it rests there, with the ground.
	scene.setTimeScale(1.f);
	runFrames(scene, 120);
	EXPECT_LT((localOf(scene, planet, box) - landed).norm(), 0.3);
	const auto relative = PhysicCommand::getVelocity3D(box) - groundVelocity(planet, scene.getEntityWorldPosition(box));
	EXPECT_LT(relative.norm(), 0.2f);
	scene.onEndRuntime();
}

TEST_F(PlanetSpinTest, ABodyRestingWhenTheWarpStartsStaysWhereItIs) {
	Scene scene;
	auto planet = addPlanet(scene, 600.0);
	const double ground = groundRadius(planet, {2000.0, 0.0, 0.0});
	auto box = addBox(scene, {static_cast<float>(ground) + 1.f, 0.f, 0.f});
	scene.onStartRuntime();
	PhysicCommand::setVelocity3D(box, groundVelocity(planet, scene.getEntityWorldPosition(box)));
	runFrames(scene, 180);
	const math::vec3d rest = localOf(scene, planet, box);
	scene.setTimeScale(1000.f);
	runFrames(scene, 60);
	EXPECT_LT((localOf(scene, planet, box) - rest).norm(), 0.1);
	scene.setTimeScale(1.f);
	runFrames(scene, 60);
	EXPECT_LT((localOf(scene, planet, box) - rest).norm(), 0.3);
	scene.onEndRuntime();
}

TEST_F(PlanetSpinTest, AFastFallThroughOneWarpedStepStopsOnTheGround) {
	Scene scene;
	auto planet = addPlanet(scene, 3600.0);
	planet.getComponent<component::GravitySource>().strength = 100.f;
	// Flung at the planet: one warped step carries it far below the ground.
	auto box = addBox(scene, {1500.f, 0.f, 0.f});
	scene.onStartRuntime();
	PhysicCommand::setVelocity3D(box, {-300.f, 0.f, 0.f});
	runFrames(scene, 1);
	scene.setTimeScale(10'000.f);
	runFrames(scene, 5);
	const math::vec3d local = localOf(scene, planet, box);
	EXPECT_NEAR(local.norm(), groundRadius(planet, scene.getEntityWorldPosition(box)) + 0.5, 0.05);
	scene.onEndRuntime();
}

TEST_F(PlanetSpinTest, AStepPassingThePeriapsisUnderTheGroundLands) {
	Scene scene;
	auto planet = addPlanet(scene, 3600.0);
	// At the apoapsis, 30 km from the centre, on an ellipse whose periapsis (900 m) is under the ground: near it the
	// body moves at about 150 m/s, so a warped step of about 40 s starts and ends kilometres over the relief and
	// passes the periapsis in between.
	constexpr double mu = 10.0 * 1000.0 * 1000.0;
	constexpr double apoapsis = 30'000.0;
	constexpr double periapsis = 900.0;
	const double speed = std::sqrt(mu * (2.0 / apoapsis - 2.0 / (apoapsis + periapsis)));
	auto box = addBox(scene, {static_cast<float>(apoapsis), 0.f, 0.f});
	scene.onStartRuntime();
	PhysicCommand::setVelocity3D(box, {0.f, 0.f, static_cast<float>(speed)});
	runFrames(scene, 1);
	scene.setTimeScale(10'000.f);
	// About 1900 s to the periapsis, 167 s per frame.
	runFrames(scene, 15);
	ASSERT_TRUE(PhysicCommand::isOnRails(scene));
	const math::vec3d local = localOf(scene, planet, box);
	EXPECT_NEAR(local.norm(), groundRadius(planet, scene.getEntityWorldPosition(box)) + 0.5, 0.05);
	scene.onEndRuntime();
}

TEST_F(PlanetSpinTest, ABodyRestsOnTheGroundOfAnOrbitingPlanet) {
	Scene scene;
	scene.getPhysicsSettings().gravityModel = PhysicsSettings::GravityModel::Patched;
	auto star = scene.createEntity("Star");
	// The planet starts at the world origin: its ground keeps the precision of the float positions.
	star.addComponent<component::WorldPosition>().position = {-1.0e6, 0.0, 0.0};
	auto& field = star.addComponent<component::GravitySource>();
	field.type = component::GravitySource::Type::Spherical;
	field.radius = 1000.f;
	// 500 m/s on a circular orbit of 1000 km.
	field.strength = 2.5e5f;
	auto planet = addPlanet(scene, 3600.0);
	planet.getComponent<component::Spin>().enabled = false;
	auto& orbit = planet.addComponent<component::Orbit>();
	orbit.parent = star.getUUID();
	orbit.semiMajorAxis = 1.0e6;
	const double ground = groundRadius(planet, {2000.0, 0.0, 0.0});
	auto box = addBox(scene, {static_cast<float>(ground) + 1.f, 0.f, 0.f});
	scene.onStartRuntime();
	runFrames(scene, 1);
	const auto carried = [&]() -> math::vec3d {
		return component::getCarriedVelocity(scene, planet, scene.getEntityWorldPosition(box));
	};
	const auto start = carried();
	PhysicCommand::setVelocity3D(
			box, {static_cast<float>(start.x()), static_cast<float>(start.y()), static_cast<float>(start.z())});
	runFrames(scene, 180);
	const math::vec3d settled = localOf(scene, planet, box);
	runFrames(scene, 300);
	EXPECT_LT((localOf(scene, planet, box) - settled).norm(), 0.3);
	const auto velocity = PhysicCommand::getVelocity3D(box);
	const auto now = carried();
	const math::vec3d relative{static_cast<double>(velocity.x()) - now.x(), static_cast<double>(velocity.y()) - now.y(),
							   static_cast<double>(velocity.z()) - now.z()};
	EXPECT_LT(relative.norm(), 0.2);
	EXPECT_TRUE(PhysicCommand::isTouching(scene, box, planet));
	scene.onEndRuntime();
}

TEST_F(PlanetSpinTest, BatchGroundMatchesTheSingleCalls) {
	Scene scene;
	auto planet = addPlanet(scene, 300.0);
	scene.onStartRuntime();
	runFrames(scene, 60);
	const std::array<math::vec3d, 3> positions{math::vec3d{2000.0, 0.0, 0.0}, math::vec3d{0.0, 1200.0, 300.0},
											   math::vec3d{-50.0, -900.0, 10.0}};
	std::vector<component::PlanetGround> grounds;
	std::vector<component::PlanetGround> heights;
	ASSERT_TRUE(component::getPlanetGrounds(planet, positions, true, grounds));
	ASSERT_TRUE(component::getPlanetGrounds(planet, positions, false, heights));
	ASSERT_EQ(grounds.size(), positions.size());
	ASSERT_EQ(heights.size(), positions.size());
	for (size_t index = 0; index < positions.size(); ++index) {
		const auto single = component::getPlanetGround(planet, positions[index]);
		ASSERT_TRUE(single.has_value());
		EXPECT_DOUBLE_EQ(grounds[index].height, single->height);
		EXPECT_DOUBLE_EQ(grounds[index].point.x(), single->point.x());
		EXPECT_DOUBLE_EQ(grounds[index].point.z(), single->point.z());
		EXPECT_DOUBLE_EQ(grounds[index].normal.x(), single->normal.x());
		EXPECT_DOUBLE_EQ(grounds[index].normal.y(), single->normal.y());
		EXPECT_DOUBLE_EQ(heights[index].height, single->height);
		EXPECT_DOUBLE_EQ(heights[index].normal.norm(), 0.0);
	}
	std::vector<component::PlanetGround> none;
	EXPECT_FALSE(component::getPlanetGrounds(Entity{}, positions, true, none));
	ASSERT_EQ(none.size(), positions.size());
	EXPECT_DOUBLE_EQ(none[1].point.norm(), 0.0);
	scene.onEndRuntime();
}
