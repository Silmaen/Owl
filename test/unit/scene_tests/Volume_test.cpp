/**
 * @file Volume_test.cpp
 * @author Silmaen
 * @date 23/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <core/Timestep.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/SceneSerializer.h>
#include <scene/component/components.h>
#include <scene/systems/EngineSystems.h>

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

using namespace owl;
using namespace owl::scene;

namespace {

class VolumeTest : public ::testing::Test {
protected:
	void SetUp() override { core::Log::init(core::Log::Level::Off); }
	void TearDown() override { core::Log::invalidate(); }

	static void run(Scene& ioScene, const int iFrames) {
		core::Timestep step;
		for (int frame = 0; frame < iFrames; ++frame) {
			step.forceUpdate(std::chrono::milliseconds(16));
			ioScene.onUpdateRuntime(step, false);
		}
	}
};

}// namespace

TEST_F(VolumeTest, TheComponentRoundTripsAndIsClamped) {
	const auto scene = mkShared<Scene>();
	auto entity = scene->createEntityWithUUID(21, "Fog");
	auto& volume = entity.addComponent<component::Volume>();
	volume.look.shape = renderer::VolumeShape::Sphere;
	volume.look.source = renderer::VolumeSource::Grid;
	volume.look.extinction = 2.5f;
	volume.look.anisotropy = 0.4f;
	volume.look.coverage = 0.8f;
	volume.windDrift = 0.5f;
	volume.gridResolution = 24;
	volume.dissipation = 12.f;
	volume.castShadows = true;
	const auto text = SceneSerializer(scene).serializeToString();
	const auto loaded = mkShared<Scene>();
	ASSERT_TRUE(SceneSerializer(loaded).deserializeFromBuffer(std::vector<uint8_t>{text.begin(), text.end()}));
	const auto& read = loaded->findEntityByUUID(21).getComponent<component::Volume>();
	EXPECT_EQ(read.look.shape, renderer::VolumeShape::Sphere);
	EXPECT_EQ(read.look.source, renderer::VolumeSource::Grid);
	EXPECT_FLOAT_EQ(read.look.extinction, 2.5f);
	EXPECT_FLOAT_EQ(read.look.anisotropy, 0.4f);
	EXPECT_FLOAT_EQ(read.look.coverage, 0.8f);
	EXPECT_FLOAT_EQ(read.windDrift, 0.5f);
	EXPECT_EQ(read.gridResolution, 24u);
	EXPECT_FLOAT_EQ(read.dissipation, 12.f);
	EXPECT_TRUE(read.castShadows);

	auto wild = text;
	const auto replace = [&wild](const std::string& iFrom, const std::string& iTo) -> void {
		if (const auto at = wild.find(iFrom); at != std::string::npos)
			wild.replace(at, iFrom.size(), iTo);
	};
	replace("anisotropy: 0.4", "anisotropy: 7");
	replace("coverage: 0.8", "coverage: -3");
	replace("gridResolution: 24", "gridResolution: 5000");
	const auto clamped = mkShared<Scene>();
	ASSERT_TRUE(SceneSerializer(clamped).deserializeFromBuffer(std::vector<uint8_t>{wild.begin(), wild.end()}));
	const auto& value = clamped->findEntityByUUID(21).getComponent<component::Volume>();
	EXPECT_FLOAT_EQ(value.look.anisotropy, 0.9f);
	EXPECT_FLOAT_EQ(value.look.coverage, 0.f);
	EXPECT_EQ(value.gridResolution, renderer::g_maxVolumeGridResolution);
}

TEST_F(VolumeTest, PuffsGoOnlyIntoAGridVolumeAndAreReadBack) {
	component::Volume noise;
	noise.inject({0.f, 0.f, 0.f}, 0.2f, 1.f);
	EXPECT_EQ(noise.m_runtime.grid, nullptr);
	component::Volume smoke;
	smoke.look.source = renderer::VolumeSource::Grid;
	smoke.gridResolution = 16;
	smoke.inject({0.f, 0.f, 0.f}, 0.2f, 2.f);
	ASSERT_NE(smoke.m_runtime.grid, nullptr);
	auto world = math::identity<float, 4>();
	world(0, 0) = 4.f;
	world(1, 1) = 4.f;
	world(2, 2) = 4.f;
	world(0, 3) = 10.f;
	smoke.injectAt(world, {10.f, 0.f, 0.f}, 1.f, 3.f);
	EXPECT_GT(smoke.getSmokeAt(world, {10.f, 0.f, 0.f}), 0.f);
	EXPECT_FLOAT_EQ(smoke.getSmokeAt(world, {100.f, 0.f, 0.f}), 0.f);
	EXPECT_FLOAT_EQ(noise.getSmokeAt(world, {10.f, 0.f, 0.f}), 0.f);
	const component::Volume copy = smoke;
	EXPECT_EQ(copy.m_runtime.grid, nullptr);
}

TEST_F(VolumeTest, TheWindCarriesTheSmokeAndTheNoise) {
	component::Volume smoke;
	smoke.look.source = renderer::VolumeSource::Grid;
	smoke.gridResolution = 16;
	smoke.dissipation = 0.f;
	smoke.inject({-0.25f, 0.f, 0.f}, 0.15f, 3.f);
	const auto identity = math::identity<float, 4>();
	const float before = smoke.getSmokeAt(identity, {0.25f, 0.f, 0.f});
	for (int step = 0; step < 10; ++step) smoke.advance({0.5f, 0.f, 0.f}, {2.f, 0.f, 0.f}, 0.1f);
	EXPECT_GT(smoke.getSmokeAt(identity, {0.25f, 0.f, 0.f}), before);
	EXPECT_NEAR(smoke.m_runtime.drift.x(), 2.f, 1e-4f);
	smoke.windDrift = 0.f;
	smoke.advance({0.5f, 0.f, 0.f}, {2.f, 0.f, 0.f}, 1.f);
	EXPECT_NEAR(smoke.m_runtime.drift.x(), 2.f, 1e-4f);
}

TEST_F(VolumeTest, AnEmitterPuffsIntoItsVolumeAndTheSceneBlowsItAway) {
	const auto scene = mkShared<Scene>();
	auto air = scene->createEntityWithUUID(30, "Air");
	auto& atmosphere = air.addComponent<component::Atmosphere>();
	atmosphere.wind = {4.f, 0.f, 0.f};
	atmosphere.windAloft = {4.f, 0.f, 0.f};
	auto fog = scene->createEntityWithUUID(31, "Smoke");
	auto& volume = fog.addComponent<component::Volume>();
	volume.look.source = renderer::VolumeSource::Grid;
	volume.gridResolution = 16;
	volume.dissipation = 0.f;
	auto emitter = scene->createEntityWithUUID(32, "Chimney");
	auto& particles = emitter.addComponent<component::ParticleEmitter>();
	particles.smokeVolume = core::UUID{31};
	particles.smokeAmount = 5.f;
	particles.smokeRadius = 0.3f;
	run(*scene, 30);
	ASSERT_NE(volume.m_runtime.grid, nullptr);
	EXPECT_GT(volume.m_runtime.grid->getTotal(), 0.f);
	EXPECT_GT(volume.m_runtime.drift.x(), 0.f);
}
