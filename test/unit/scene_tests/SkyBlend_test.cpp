/**
 * @file SkyBlend_test.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/SceneSerializer.h>
#include <scene/component/components.h>

#include <chrono>
#include <string>

using namespace owl;
using namespace owl::scene;

namespace {

auto makeFrame() -> core::Timestep {
	core::Timestep ts;
	ts.forceUpdate(std::chrono::microseconds(16'667));
	return ts;
}

class SkyBlendTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		auto planet = m_scene.createEntity("Planet");
		planet.addComponent<component::WorldPosition>();
		auto& settings = planet.addComponent<component::Planet>().settings;
		settings.radius = 1000.0;
		settings.skyFadeStart = 100.f;
		settings.skyFadeEnd = 500.f;
		m_camera = m_scene.createEntity("Eye");
		m_camera.addComponent<component::WorldPosition>();
		m_camera.addComponent<component::Camera>().primary = true;
		m_scene.syncWorldPositions();
	}

	void TearDown() override { core::Log::invalidate(); }

	// The sky blend after a frame with the camera at an altitude over the planet.
	auto blendAt(const double iAltitude) -> float {
		m_camera.getComponent<component::WorldPosition>().position = {0.0, 1000.0 + iAltitude, 0.0};
		m_scene.syncWorldPositions();
		m_scene.onUpdateRuntime(makeFrame(), false);
		return m_scene.getSkyBlend();
	}

	Scene m_scene;
	Entity m_camera;
};

}// namespace

TEST_F(SkyBlendTest, StarsFadeInAboveTheAtmosphere) {
	m_scene.onStartRuntime();
	EXPECT_EQ(blendAt(0.0), 0.f);
	EXPECT_EQ(blendAt(100.0), 0.f);
	const float middle = blendAt(300.0);
	EXPECT_GT(middle, 0.4f);
	EXPECT_LT(middle, 0.6f);
	EXPECT_EQ(blendAt(500.0), 1.f);
	EXPECT_EQ(blendAt(5000.0), 1.f);
}

TEST_F(SkyBlendTest, APlanetWithoutAFadeLeavesTheSkyAlone) {
	m_scene.onStartRuntime();
	for (const auto [handle, planet]: m_scene.view<component::Planet>().each()) planet.settings.skyFadeEnd = 0.f;
	EXPECT_EQ(blendAt(0.0), 1.f);
}

TEST_F(SkyBlendTest, TheFadeSurvivesTheSceneFile) {
	const auto scene = mkShared<Scene>();
	auto planet = scene->createEntity("Planet");
	auto& settings = planet.addComponent<component::Planet>().settings;
	settings.skyFadeStart = 120.f;
	settings.skyFadeEnd = 480.f;
	const auto saved = SceneSerializer(scene).serializeToString();
	const auto loaded = mkShared<Scene>();
	ASSERT_TRUE(SceneSerializer(loaded).deserializeFromBuffer({saved.begin(), saved.end()}));
	const auto read = loaded->findEntityByUUID(planet.getUUID());
	ASSERT_TRUE(read);
	EXPECT_EQ(read.getComponent<component::Planet>().settings.skyFadeStart, 120.f);
	EXPECT_EQ(read.getComponent<component::Planet>().settings.skyFadeEnd, 480.f);
}
