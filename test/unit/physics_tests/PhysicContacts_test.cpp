/**
 * @file PhysicContacts_test.cpp
 * @author Silmaen
 * @date 29/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <physics/PhysicCommand.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/component/components.h>

#include <chrono>
#include <string>

using namespace owl;
using namespace owl::physics;
using namespace owl::scene;

namespace {

auto addBox(Scene& ioScene, const std::string& iName, const math::vec3f& iPosition, const math::vec3f& iSize,
			const SceneBody::BodyType iType) -> Entity {
	auto entity = ioScene.createEntity(iName);
	entity.getComponent<component::Transform>().transform.translation() = iPosition;
	auto& [body] = entity.addComponent<component::PhysicBody>();
	body.type = iType;
	body.dimension = SceneBody::Dimension::Space;
	body.shape = SceneBody::Shape::Box;
	body.colliderSize = iSize;
	return entity;
}

}// namespace

TEST(PhysicContacts, ThePartThatTouchesIsReportedWithItsPointAndImpulse) {
	core::Log::init(core::Log::Level::Off);
	Scene scene;
	scene.getPhysicsSettings().interpolate = false;
	const auto ground =
			addBox(scene, "ground", {0.f, -0.5f, 0.f}, {40.f, 1.f, 40.f}, SceneBody::BodyType::Static);
	auto lander = addBox(scene, "lander", {0.f, 3.f, 0.f}, {1.f, 1.f, 1.f}, SceneBody::BodyType::Dynamic);
	auto leg = addBox(scene, "leg", {2.f, 2.f, 0.f}, {0.4f, 1.f, 0.4f}, SceneBody::BodyType::Dynamic);
	leg.getComponent<component::PhysicBody>().body.part = true;
	scene.setParent(leg, lander);
	PhysicCommand::init(scene);
	core::Timestep step;
	step.forceUpdate(std::chrono::microseconds(16'667));
	bool found = false;
	for (int frame = 0; frame < 120 && !found; ++frame) {
		PhysicCommand::frame(scene, step);
		for (const auto& contact: PhysicCommand::getContacts(scene, lander)) {
			if (contact.other != ground)
				continue;
			found = true;
			EXPECT_EQ(contact.part, leg);
			EXPECT_NEAR(contact.point.x(), 2.f, 0.3f);
			EXPECT_NEAR(contact.point.y(), 0.f, 0.05f);
			EXPECT_LT(contact.normal.y(), -0.9f) << "from the leg toward the ground";
			EXPECT_GT(contact.speed, 1.f);
			EXPECT_GT(contact.impulse, 0.f);
			const auto fromGround = PhysicCommand::getContacts(scene, ground);
			ASSERT_FALSE(fromGround.empty());
			EXPECT_EQ(fromGround.front().other, leg);
			EXPECT_GT(fromGround.front().normal.y(), 0.9f);
		}
	}
	EXPECT_TRUE(found);
	PhysicCommand::frame(scene, step);
	EXPECT_TRUE(PhysicCommand::getContacts(scene, lander).empty()) << "a resting contact begins once";
	PhysicCommand::destroy(scene);
	core::Log::invalidate();
}
