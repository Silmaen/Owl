/**
 * @file Frame_test.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <physics/PhysicCommand.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/SceneSerializer.h>
#include <scene/component/components.h>
#include <script/EntityHandle.h>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <variant>
#include <vector>

using namespace owl;
using namespace owl::physics;
using namespace owl::scene;

namespace {

constexpr double g_systemA = 1.0e16;
constexpr double g_systemB = -2.0e16;

auto addFrame(Scene& ioScene, const std::string& iName, const math::vec3d& iOrigin) -> Entity {
	auto entity = ioScene.createEntity(iName);
	entity.addComponent<component::Frame>().origin = iOrigin;
	return entity;
}

auto addBall(Scene& ioScene, const std::string& iName, const Entity& iFrame, const math::vec3d& iPosition) -> Entity {
	auto entity = ioScene.createEntity(iName);
	auto& [body] = entity.addComponent<component::PhysicBody>();
	body.type = SceneBody::BodyType::Dynamic;
	body.dimension = SceneBody::Dimension::Space;
	body.shape = SceneBody::Shape::Sphere;
	body.colliderSize = {0.5f, 0.5f, 0.5f};
	auto& world = entity.addComponent<component::WorldPosition>();
	world.frame = iFrame.getUUID();
	world.position = iPosition;
	return entity;
}

class FrameTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		OWL_REQUIRE_MODULE(PHYSICS);
		m_scene.getPhysicsSettings().interpolate = false;
		m_scene.getPhysicsSettings().gravity = {0.f, 0.f, 0.f};
		m_systemA = addFrame(m_scene, "A", {g_systemA, 0.0, 0.0});
		m_systemB = addFrame(m_scene, "B", {g_systemB, 3.0e15, 5.0e15});
	}

	void TearDown() override {
		PhysicCommand::destroy(m_scene);
		core::Log::invalidate();
	}

	void run(const int iSteps) {
		for (int i = 0; i < iSteps; ++i) {
			PhysicCommand::step(m_scene);
			PhysicCommand::writeFrameTransforms(m_scene);
			m_scene.syncWorldPositions();
		}
	}

	Scene m_scene;
	Entity m_systemA;
	Entity m_systemB;
};

}// namespace

TEST_F(FrameTest, AnEntityKeepsItsPrecisionInItsFrameAt1e16Metres) {
	const auto probe = addBall(m_scene, "probe", m_systemA, {1.2345, 2.0, 3.0});
	const auto other = addBall(m_scene, "other", m_systemB, {0.001, 0.0, 0.0});
	m_scene.setActiveFrame(m_systemA.getUUID(), math::vec3d{0.0, 0.0, 0.0});
	// The probe is next to the origin of its frame: its transform is exact, whatever the distance from the universe.
	const auto local = probe.getComponent<component::Transform>().transform.translation();
	EXPECT_FLOAT_EQ(local.x(), 1.2345f);
	EXPECT_FLOAT_EQ(local.y(), 2.f);
	// The other system is 3e16 m away.
	EXPECT_GT(std::abs(other.getComponent<component::Transform>().transform.translation().x()), 1.0e16f);
	EXPECT_EQ(m_scene.getActiveFrame(), m_systemA.getUUID());
	// A double of the universe steps by 2 m there: the frame is what keeps the millimetre.
	EXPECT_GE(std::abs((g_systemA + 1.2345) - g_systemA - 1.2345), 0.1);
	EXPECT_EQ(probe.getComponent<component::WorldPosition>().position.x(), 1.2345);
}

TEST_F(FrameTest, SwitchingTheFrameReExpressesWithoutTouchingTheStoredPositions) {
	const auto probe = addBall(m_scene, "probe", m_systemA, {1.2345, 2.0, 3.0});
	const auto other = addBall(m_scene, "other", m_systemB, {0.001, 0.0, 0.0});
	m_scene.setActiveFrame(m_systemA.getUUID(), math::vec3d{0.0, 0.0, 0.0});
	m_scene.setActiveFrame(m_systemB.getUUID(), math::vec3d{0.0, 0.0, 0.0});
	EXPECT_FLOAT_EQ(other.getComponent<component::Transform>().transform.translation().x(), 0.001f);
	EXPECT_GT(std::abs(probe.getComponent<component::Transform>().transform.translation().x()), 1.0e16f);
	EXPECT_EQ(m_scene.getEntityWorldPosition(other).x(), 0.001);
	m_scene.setActiveFrame(m_systemA.getUUID(), math::vec3d{0.0, 0.0, 0.0});
	EXPECT_FLOAT_EQ(probe.getComponent<component::Transform>().transform.translation().x(), 1.2345f);
	EXPECT_EQ(probe.getComponent<component::WorldPosition>().position.x(), 1.2345);
	EXPECT_EQ(other.getComponent<component::WorldPosition>().position.x(), 0.001);
	// Back to the universe: the systems are placed by their origins.
	m_scene.setActiveFrame(core::UUID{0}, math::vec3d{0.0, 0.0, 0.0});
	EXPECT_NEAR(m_scene.getEntityWorldPosition(probe).x(), g_systemA, 4.0);
	// A frame that is not one is refused.
	m_scene.setActiveFrame(probe.getUUID());
	EXPECT_EQ(m_scene.getActiveFrame(), core::UUID{0});
}

TEST_F(FrameTest, ConvertingAPositionBetweenFramesAddsTheDistanceOfTheirOrigins) {
	const auto inUniverse = m_scene.convertPosition({1.0, 2.0, 3.0}, m_systemA.getUUID(), core::UUID{0});
	EXPECT_NEAR(inUniverse.x(), g_systemA + 1.0, 4.0);
	const auto inB = m_scene.convertPosition({1.0, 2.0, 3.0}, m_systemA.getUUID(), m_systemB.getUUID());
	EXPECT_NEAR(inB.x(), g_systemA - g_systemB, 8.0);
	EXPECT_NEAR(inB.y(), -3.0e15, 8.0);
	EXPECT_EQ(m_scene.convertPosition({1.0, 2.0, 3.0}, m_systemA.getUUID(), m_systemA.getUUID()).x(), 1.0);
}

TEST_F(FrameTest, ABodyOfTheActiveFrameMovesByAMillimetreAtATime) {
	const auto probe = addBall(m_scene, "probe", m_systemA, {0.0, 10.0, 0.0});
	const auto other = addBall(m_scene, "other", m_systemB, {0.0, 10.0, 0.0});
	m_scene.setActiveFrame(m_systemA.getUUID(), math::vec3d{0.0, 0.0, 0.0});
	PhysicCommand::init(m_scene);
	EXPECT_NE(probe.getComponent<component::PhysicBody>().body.bodyId, 0u);
	EXPECT_EQ(other.getComponent<component::PhysicBody>().body.bodyId, 0u);
	PhysicCommand::setVelocity3D(probe, {0.001f, 0.f, 0.f});
	run(60);
	const double seconds = 60.0 * m_scene.getSimulationClock().getStepSeconds();
	EXPECT_NEAR(probe.getComponent<component::WorldPosition>().position.x(), 0.001 * seconds, 1e-6);
	// The physics goes with the frame: its dynamic bodies are built again, the velocity kept.
	m_scene.setActiveFrame(m_systemB.getUUID(), math::vec3d{0.0, 0.0, 0.0});
	EXPECT_EQ(probe.getComponent<component::PhysicBody>().body.bodyId, 0u);
	EXPECT_NE(other.getComponent<component::PhysicBody>().body.bodyId, 0u);
	PhysicCommand::setVelocity3D(other, {0.f, 0.f, 0.002f});
	run(60);
	EXPECT_NEAR(other.getComponent<component::WorldPosition>().position.z(), 0.002 * seconds, 1e-6);
	EXPECT_NEAR(probe.getComponent<component::WorldPosition>().position.x(), 0.001 * seconds, 1e-6);
}

TEST_F(FrameTest, TheFramesAreSavedWithTheScene) {
	const auto scene = mkShared<Scene>();
	const auto frameA = addFrame(*scene, "A", {g_systemA, 0.0, 0.0});
	const auto frameB = addFrame(*scene, "B", {g_systemB, 3.0e15, 5.0e15});
	addBall(*scene, "probe", frameB, {4.5, 0.0, 0.0});
	scene->setActiveFrame(frameB.getUUID(), math::vec3d{1.0, 2.0, 3.0});
	const auto text = SceneSerializer(scene).serializeToString();
	const auto loaded = mkShared<Scene>();
	ASSERT_TRUE(
			SceneSerializer(loaded).deserializeFromBuffer(std::vector<uint8_t>(text.begin(), text.end())).has_value());
	const auto frames = loaded->view<component::Frame>();
	EXPECT_EQ(frames.size(), 2u);
	const auto worlds = loaded->view<component::WorldPosition>();
	ASSERT_EQ(worlds.size(), 1u);
	EXPECT_EQ(worlds.get<component::WorldPosition>(worlds.front()).frame, frameB.getUUID());
	EXPECT_EQ(worlds.get<component::WorldPosition>(worlds.front()).position.x(), 4.5);
	EXPECT_EQ(loaded->getActiveFrame(), frameB.getUUID());
	EXPECT_EQ(loaded->getFrameOrigin(frameB.getUUID()).x(), g_systemB);
	EXPECT_EQ(loaded->getFrameOrigin(frameA.getUUID()).x(), g_systemA);
}

TEST_F(FrameTest, LuaSwitchesTheFrameAndMovesAnEntityBetweenFrames) {
	const auto dir = std::filesystem::temp_directory_path() / "owl_frame_lua";
	std::filesystem::create_directories(dir);
	std::ofstream{dir / "probe.lua"} << R"(
function on_tick(dt)
	local a = gamestate.get('a')
	local b = gamestate.get('b')
	local rider = gamestate.get('rider')
	gamestate.set('set', scene.set_active_frame(a))
	gamestate.set('active', scene.get_active_frame() == a)
	gamestate.set('frame', transform.get_frame(rider) == a)
	gamestate.set('moved', transform.set_frame(rider, b))
	gamestate.set('now_b', transform.get_frame(rider) == b)
	local x = scene.convert_position(1, 2, 3, a, a)
	gamestate.set('same', x)
	gamestate.set('universe', scene.set_active_frame(nil))
	gamestate.set('none', scene.get_active_frame() == nil)
end
)";
	const auto rider = addBall(m_scene, "rider", m_systemA, {1.5, 0.0, 0.0});
	m_scene.createEntity("probe").addComponent<component::LuaScript>().scriptPath =
			(dir / "probe.lua").generic_string();
	m_scene.onStartRuntime();
	m_scene.getGameState().set("a", static_cast<int64_t>(script::getEntityHandle(m_scene, m_systemA)));
	m_scene.getGameState().set("b", static_cast<int64_t>(script::getEntityHandle(m_scene, m_systemB)));
	m_scene.getGameState().set("rider", static_cast<int64_t>(script::getEntityHandle(m_scene, rider)));
	core::Timestep ts;
	ts.forceUpdate(std::chrono::microseconds(16'667));
	m_scene.onUpdateRuntime(ts, false);
	const auto& state = m_scene.getGameState();
	for (const char* key: {"set", "active", "frame", "moved", "now_b", "universe", "none"})
		EXPECT_TRUE(std::get<bool>(state.get(key).value_or(false))) << key;
	EXPECT_EQ(rider.getComponent<component::WorldPosition>().frame, m_systemB.getUUID());
	// 1.5 m of A seen from B: the distance of the origins, to the double's precision there.
	EXPECT_NEAR(rider.getComponent<component::WorldPosition>().position.x(), g_systemA - g_systemB + 1.5, 8.0);
	m_scene.onEndRuntime();
	std::error_code error;
	std::filesystem::remove_all(dir, error);
}
