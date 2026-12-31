/**
 * @file LuaProjection_test.cpp
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/component/components.h>
#include <script/ScriptInstance.h>

#include <cstdint>
#include <numbers>
#include <string>
#include <variant>
#include <vector>

using namespace owl;
using scene::component::UiRect;

namespace {

class LuaProjectionTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		m_scene = mkShared<scene::Scene>();
		auto camera = m_scene->createEntity("Camera");
		camera.getComponent<scene::component::Transform>().transform.translation() = {0.f, 0.f, 10.f};
		auto& component = camera.addComponent<scene::component::Camera>();
		component.primary = true;
		component.camera.setPerspective(std::numbers::pi_v<float> / 2.f, 0.1f, 1000.f);
		m_scene->onViewportResize({800u, 600u});
		m_target = m_scene->createEntity("Target");
		m_target.getComponent<scene::component::Transform>().transform.translation() = {10.f, 0.f, 0.f};
		m_label = m_scene->createEntity("Label");
		m_label.addComponent<UiRect>();
	}

	void TearDown() override { core::Log::invalidate(); }

	void run(const std::string& iSource) const {
		const script::ScriptInstance instance;
		instance.setScene(m_scene.get());
		const std::vector<uint8_t> data{iSource.begin(), iSource.end()};
		ASSERT_TRUE(instance.createFromBuffer(data, "lua_projection", 1));
		instance.onCreate();
	}

	[[nodiscard]] auto getNumber(const std::string& iKey) const -> double {
		const auto value = m_scene->getGameState().get(iKey);
		if (!value)
			return -1.;
		if (const auto* integer = std::get_if<int64_t>(&*value); integer != nullptr)
			return static_cast<double>(*integer);
		return static_cast<double>(std::get<float>(*value));
	}

	shared<scene::Scene> m_scene;
	scene::Entity m_label;
	scene::Entity m_target;
};

}// namespace

TEST_F(LuaProjectionTest, ScriptsProjectPointsAndEntities) {
	run("function on_create()\n"
		"  local x, y, d = scene.world_to_viewport(0, 0, 0)\n"
		"  gamestate.set('x', x)\n"
		"  gamestate.set('y', y)\n"
		"  gamestate.set('d', d)\n"
		"  gamestate.set('behind', scene.world_to_viewport(0, 0, 30) == nil and 1 or 0)\n"
		"  local ex = scene.entity_to_viewport(scene.find_entity('Target'))\n"
		"  gamestate.set('ex', ex)\n"
		"  local list = scene.points_to_viewport({0, 0, 0, 0, 0, 30})\n"
		"  gamestate.set('count', #list)\n"
		"  gamestate.set('second_depth', list[6])\n"
		"  local many = scene.entities_to_viewport({scene.find_entity('Target')})\n"
		"  gamestate.set('many_x', many[1])\n"
		"end\n");
	EXPECT_NEAR(getNumber("x"), 400.0, 1e-2);
	EXPECT_NEAR(getNumber("y"), 300.0, 1e-2);
	EXPECT_NEAR(getNumber("d"), 10.0, 1e-3);
	EXPECT_EQ(getNumber("behind"), 1.0);
	// 10 units right at 10 units: the right border of a 4:3 view is 13.3 units away.
	EXPECT_NEAR(getNumber("ex"), 400.0 + 400.0 * 0.75, 0.5);
	EXPECT_EQ(getNumber("count"), 6.0);
	EXPECT_LE(getNumber("second_depth"), 0.0);
	EXPECT_NEAR(getNumber("many_x"), getNumber("ex"), 1e-3);
}

TEST_F(LuaProjectionTest, ScriptsProjectWorldPositionsFarFromTheZero) {
	m_scene->getPrimaryCamera().addComponent<scene::component::WorldPosition>().position = {3e10, 0.0, 10.0};
	m_target.addComponent<scene::component::WorldPosition>().position = {3e10 + 10.0, 0.0, 0.0};
	m_scene->shiftWorldOrigin({3e10, 0.0, 0.0});
	run("function on_create()\n"
		"  local target = scene.find_entity('Target')\n"
		"  local x, y, z = transform.get_world_position(target)\n"
		"  local px, _, depth = scene.world_position_to_viewport(x, y, z)\n"
		"  gamestate.set('px', px)\n"
		"  gamestate.set('depth', depth)\n"
		"  gamestate.set('ex', (scene.entity_to_viewport(target)))\n"
		"  gamestate.set('many', scene.world_positions_to_viewport({x, y, z})[1])\n"
		"end\n");
	EXPECT_NEAR(getNumber("px"), 700.0, 0.1);
	EXPECT_NEAR(getNumber("depth"), 10.0, 1e-3);
	EXPECT_NEAR(getNumber("ex"), getNumber("px"), 1e-2);
	EXPECT_NEAR(getNumber("many"), getNumber("px"), 1e-3);
}

TEST_F(LuaProjectionTest, ScriptsPinAWidget) {
	run("function on_create()\n"
		"  local label = scene.find_entity('Label')\n"
		"  ui.follow(label, scene.find_entity('Target'), 0, 1, 0, {screen_y = -8, clamp = true, margin = 12})\n"
		"end\n");
	const auto& follow = m_label.getComponent<UiRect>().follow;
	EXPECT_EQ(follow.target, UiRect::Follow::Target::Entity);
	EXPECT_EQ(follow.entity, m_target.getUUID());
	EXPECT_FLOAT_EQ(follow.offset.y(), 1.f);
	EXPECT_FLOAT_EQ(follow.screenOffset.y(), -8.f);
	EXPECT_TRUE(follow.clampToEdge);
	EXPECT_FLOAT_EQ(follow.edgeMargin, 12.f);
	run("function on_create()\n"
		"  ui.follow_point(scene.find_entity('Label'), 4, 5, 6)\n"
		"end\n");
	EXPECT_EQ(follow.target, UiRect::Follow::Target::Point);
	EXPECT_FLOAT_EQ(follow.offset.z(), 6.f);
	run("function on_create()\n"
		"  ui.unfollow(scene.find_entity('Label'))\n"
		"end\n");
	EXPECT_FALSE(follow.isActive());
}
