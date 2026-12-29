/**
 * @file PhysicVehicle_test.cpp
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <physics/PhysicCommand.h>
#include <scene/Entity.h>
#include <scene/PrefabSerializer.h>
#include <scene/Scene.h>
#include <scene/component/components.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <string>
#include <vector>

using namespace owl;
using namespace owl::physics;
using namespace owl::scene;

namespace {

void runFrames(Scene& ioScene, const int iFrames) {
	core::Timestep ts;
	ts.forceUpdate(std::chrono::microseconds(16'667));
	for (int f = 0; f < iFrames; ++f) PhysicCommand::frame(ioScene, ts);
}

auto placeOf(const Entity& iEntity) -> math::vec3f {
	return iEntity.getComponent<component::Transform>().transform.translation();
}

class VehicleTest : public testing::Test {
protected:
	void SetUp() override { core::Log::init(core::Log::Level::Off); }

	void TearDown() override {
		PhysicCommand::destroy(m_scene);
		core::Log::invalidate();
	}

	void addFlatGround() {
		auto ground = m_scene.createEntity("ground");
		ground.getComponent<component::Transform>().transform.translation() = {0.f, -0.5f, 0.f};
		auto& [body] = ground.addComponent<component::PhysicBody>();
		body.type = SceneBody::BodyType::Static;
		body.dimension = SceneBody::Dimension::Space;
		body.colliderSize = {400.f, 1.f, 400.f};
		body.friction = 1.f;
	}

	// A car of about one tonne, 2 m wide and 4 m long, heading to -Z: front wheels steer, rear wheels drive.
	auto addCar(const math::vec3f& iPosition, const math::vec3f& iEuler = {0.f, 0.f, 0.f}) -> Entity {
		auto car = m_scene.createEntity("car");
		auto& transform = car.getComponent<component::Transform>().transform;
		transform.translation() = iPosition;
		transform.rotation() = iEuler;
		auto& [body] = car.addComponent<component::PhysicBody>();
		body.type = SceneBody::BodyType::Dynamic;
		body.dimension = SceneBody::Dimension::Space;
		body.colliderSize = {2.f, 0.5f, 4.f};
		body.density = 250.f;
		auto& vehicle = car.addComponent<component::WheeledVehicle>();
		for (const float x: {-1.f, 1.f}) {
			for (const float z: {-1.5f, 1.5f}) {
				component::WheeledVehicle::Wheel wheel;
				wheel.attachment = {x, -0.25f, z};
				wheel.steerable = z < 0.f;
				wheel.driven = z > 0.f;
				vehicle.wheels.push_back(wheel);
			}
		}
		return car;
	}

	auto vehicleOf(const Entity& iCar) -> component::WheeledVehicle& {
		return iCar.getComponent<component::WheeledVehicle>();
	}

	Scene m_scene;
};

}// namespace

TEST_F(VehicleTest, TheWheelsAreBuiltOnTheBody) {
	addFlatGround();
	const auto car = addCar({0.f, 0.9f, 0.f});
	PhysicCommand::init(m_scene);
	runFrames(m_scene, 2);
	EXPECT_NE(vehicleOf(car).vehicleId, 0u);
}

TEST_F(VehicleTest, ACarRestsOnItsSuspension) {
	addFlatGround();
	const auto car = addCar({0.f, 0.9f, 0.f});
	PhysicCommand::init(m_scene);
	runFrames(m_scene, 240);
	for (const auto& wheel: vehicleOf(car).wheels) {
		EXPECT_TRUE(wheel.m_contact);
		EXPECT_GT(wheel.m_suspensionLength, 0.1f);
		EXPECT_LT(wheel.m_suspensionLength, 0.4f);
	}
	EXPECT_GT(placeOf(car).y(), 0.5f);
	EXPECT_LT(placeOf(car).y(), 1.1f);
	EXPECT_NEAR(vehicleOf(car).m_speed, 0.f, 0.05f);
}

TEST_F(VehicleTest, ACarAccelerates) {
	addFlatGround();
	const auto car = addCar({0.f, 0.9f, 0.f});
	PhysicCommand::init(m_scene);
	runFrames(m_scene, 60);
	vehicleOf(car).throttle = 1.f;
	runFrames(m_scene, 180);
	EXPECT_GT(vehicleOf(car).m_speed, 3.f);
	EXPECT_LT(placeOf(car).z(), -5.f);
	EXPECT_NEAR(placeOf(car).x(), 0.f, 0.5f);
	EXPECT_GT(std::abs(vehicleOf(car).wheels[1].m_spinSpeed), 1.f);
}

TEST_F(VehicleTest, ACarReverses) {
	addFlatGround();
	const auto car = addCar({0.f, 0.9f, 0.f});
	PhysicCommand::init(m_scene);
	runFrames(m_scene, 60);
	vehicleOf(car).throttle = -1.f;
	runFrames(m_scene, 240);
	EXPECT_LT(vehicleOf(car).m_speed, -1.f);
	EXPECT_GT(placeOf(car).z(), 2.f);
}

TEST_F(VehicleTest, ACarSteers) {
	addFlatGround();
	const auto car = addCar({0.f, 0.9f, 0.f});
	PhysicCommand::init(m_scene);
	runFrames(m_scene, 60);
	vehicleOf(car).throttle = 1.f;
	vehicleOf(car).steering = 1.f;
	runFrames(m_scene, 200);
	EXPECT_NE(vehicleOf(car).wheels[0].m_steerAngle, 0.f);
	EXPECT_EQ(vehicleOf(car).wheels[1].m_steerAngle, 0.f);
	EXPECT_GT(placeOf(car).x(), 1.f);
}

TEST_F(VehicleTest, ASteeringToTheLeftTurnsTheOtherWay) {
	addFlatGround();
	const auto car = addCar({0.f, 0.9f, 0.f});
	PhysicCommand::init(m_scene);
	runFrames(m_scene, 60);
	vehicleOf(car).throttle = 1.f;
	vehicleOf(car).steering = -1.f;
	runFrames(m_scene, 200);
	EXPECT_LT(placeOf(car).x(), -1.f);
}

TEST_F(VehicleTest, ACarBrakesAndStops) {
	addFlatGround();
	const auto car = addCar({0.f, 0.9f, 0.f});
	PhysicCommand::init(m_scene);
	runFrames(m_scene, 60);
	vehicleOf(car).throttle = 1.f;
	runFrames(m_scene, 180);
	const float speed = vehicleOf(car).m_speed;
	ASSERT_GT(speed, 3.f);
	vehicleOf(car).throttle = 0.f;
	vehicleOf(car).brake = 1.f;
	runFrames(m_scene, 240);
	EXPECT_LT(std::abs(vehicleOf(car).m_speed), 0.2f);
}

TEST_F(VehicleTest, ACarRestsOnAPlanetWhoseGravityIsNotDownward) {
	m_scene.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
	auto planet = m_scene.createEntity("planet");
	auto& [planetBody] = planet.addComponent<component::PhysicBody>();
	planetBody.type = SceneBody::BodyType::Static;
	planetBody.dimension = SceneBody::Dimension::Space;
	planetBody.shape = SceneBody::Shape::Sphere;
	planetBody.colliderSize = {100.f, 100.f, 100.f};
	planetBody.friction = 1.f;
	auto& source = planet.addComponent<component::GravitySource>();
	source.type = component::GravitySource::Type::Point;
	source.strength = 9.81f;
	source.radius = 50.f;
	const auto car = addCar({50.9f, 0.f, 0.f}, {0.f, 0.f, -std::numbers::pi_v<float> / 2.f});
	PhysicCommand::init(m_scene);
	runFrames(m_scene, 300);
	for (const auto& wheel: vehicleOf(car).wheels) EXPECT_TRUE(wheel.m_contact);
	const auto place = placeOf(car);
	EXPECT_GT(place.x(), 50.4f);
	EXPECT_LT(place.x(), 51.2f);
	EXPECT_NEAR(place.y(), 0.f, 0.3f);
	EXPECT_NEAR(place.z(), 0.f, 0.3f);
	EXPECT_NEAR(vehicleOf(car).m_speed, 0.f, 0.1f);
}

TEST_F(VehicleTest, LandingGearCarriesABodyWithoutEngine) {
	addFlatGround();
	auto craft = m_scene.createEntity("craft");
	craft.getComponent<component::Transform>().transform.translation() = {0.f, 2.f, 0.f};
	auto& [body] = craft.addComponent<component::PhysicBody>();
	body.type = SceneBody::BodyType::Dynamic;
	body.dimension = SceneBody::Dimension::Space;
	body.colliderSize = {2.f, 0.4f, 3.f};
	body.density = 100.f;
	auto& vehicle = craft.addComponent<component::WheeledVehicle>();
	for (const math::vec3f& place:
		 {math::vec3f{-0.8f, -0.2f, -1.f}, math::vec3f{0.8f, -0.2f, -1.f}, math::vec3f{0.f, -0.2f, 1.2f}}) {
		component::WheeledVehicle::Wheel leg;
		leg.attachment = place;
		leg.radius = 0.15f;
		leg.suspensionLength = 0.6f;
		leg.suspensionTravel = 0.4f;
		leg.suspensionFrequency = 1.f;
		leg.suspensionDamping = 0.8f;
		vehicle.wheels.push_back(leg);
	}
	PhysicCommand::init(m_scene);
	runFrames(m_scene, 300);
	for (const auto& leg: vehicle.wheels) EXPECT_TRUE(leg.m_contact);
	EXPECT_GT(placeOf(craft).y(), 0.4f);
	EXPECT_LT(placeOf(craft).y(), 1.2f);
}

TEST_F(VehicleTest, AVehicleWithoutADynamicBodyIsNotBuilt) {
	auto box = m_scene.createEntity("box");
	auto& [body] = box.addComponent<component::PhysicBody>();
	body.type = SceneBody::BodyType::Static;
	body.dimension = SceneBody::Dimension::Space;
	box.addComponent<component::WheeledVehicle>().wheels.emplace_back();
	PhysicCommand::init(m_scene);
	runFrames(m_scene, 2);
	EXPECT_EQ(box.getComponent<component::WheeledVehicle>().vehicleId, 0u);
}

TEST_F(VehicleTest, ARemovedVehicleLeavesItsBodyFallingUnderTheGravity) {
	addFlatGround();
	const auto car = addCar({0.f, 0.9f, 0.f});
	PhysicCommand::init(m_scene);
	runFrames(m_scene, 120);
	const Entity target = car;
	target.removeComponent<component::WheeledVehicle>();
	runFrames(m_scene, 240);
	EXPECT_LT(placeOf(car).y(), 0.4f);
}

TEST_F(VehicleTest, ACarSpawnedFromAPrefabIsBuilt) {
	addFlatGround();
	PhysicCommand::init(m_scene);
	runFrames(m_scene, 1);
	const auto model = addCar({0.f, 0.9f, 0.f});
	const std::string text = PrefabSerializer::serializeToString(model, m_scene, "car");
	Entity doomed = model;
	m_scene.destroyEntity(doomed);
	runFrames(m_scene, 1);
	const auto car = PrefabSerializer::instantiateFromString(text, m_scene, "car.owlprefab");
	ASSERT_TRUE(car);
	ASSERT_TRUE(car.hasComponent<component::WheeledVehicle>());
	EXPECT_EQ(vehicleOf(car).wheels.size(), 4u);
	m_scene.startSpawnedSubtree(car);
	runFrames(m_scene, 2);
	EXPECT_NE(vehicleOf(car).vehicleId, 0u);
}

TEST_F(VehicleTest, AWheelThatIsOffIsNotBuilt) {
	addFlatGround();
	const auto car = addCar({0.f, 0.9f, 0.f});
	vehicleOf(car).wheels[0].enabled = false;
	PhysicCommand::init(m_scene);
	runFrames(m_scene, 60);
	EXPECT_EQ(vehicleOf(car).m_built, (std::vector<uint32_t>{1, 2, 3}));
	EXPECT_FALSE(vehicleOf(car).wheels[0].m_contact);
	EXPECT_TRUE(vehicleOf(car).wheels[2].m_contact);
}

TEST_F(VehicleTest, SlickDrivenTyresDoNotPull) {
	addFlatGround();
	const auto car = addCar({0.f, 0.9f, 0.f});
	vehicleOf(car).wheels[1].friction = 0.f;
	vehicleOf(car).wheels[3].friction = 0.f;
	PhysicCommand::init(m_scene);
	runFrames(m_scene, 60);
	vehicleOf(car).throttle = 1.f;
	runFrames(m_scene, 180);
	EXPECT_LT(std::abs(vehicleOf(car).m_speed), 0.5f);
}

TEST_F(VehicleTest, BrakingOneSideTurnsTheCar) {
	addFlatGround();
	const auto car = addCar({0.f, 0.9f, 0.f});
	PhysicCommand::init(m_scene);
	runFrames(m_scene, 60);
	vehicleOf(car).throttle = 1.f;
	runFrames(m_scene, 180);
	const float heading = car.getComponent<component::Transform>().transform.rotation().y();
	vehicleOf(car).throttle = 0.f;
	vehicleOf(car).brake = 1.f;
	vehicleOf(car).wheels[2].brakeShare = 0.f;
	vehicleOf(car).wheels[3].brakeShare = 0.f;
	runFrames(m_scene, 120);
	EXPECT_GT(std::abs(car.getComponent<component::Transform>().transform.rotation().y() - heading), 0.02f);
}
