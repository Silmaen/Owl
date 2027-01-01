/**
 * @file KeptScenes_test.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "DummyApp.h"
#include "LuaSceneKit.h"
#include "testHelper.h"

#include <app/Application.h>
#include <app/EngineContext.h>
#include <network/GameSession.h>
#include <scene/Entity.h>
#include <scene/KeptScenes.h>
#include <scene/LevelLoader.h>
#include <scene/Scene.h>
#include <scene/SceneSerializer.h>
#include <scene/ScreenTransition.h>
#include <scene/component/components.h>
#include <script/ScriptInstance.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <tuple>

using namespace owl;
using owl::test::lua::getInt;
using owl::test::lua::makeStep;
using owl::test::lua::writeScript;
using namespace owl::scene;

namespace {

constexpr auto g_counter = R"(
ticks = 0
suspends = 0
resumes = 0
function on_update(dt) ticks = ticks + 1 end
function on_scene_suspend() suspends = suspends + 1 end
function on_scene_resume() resumes = resumes + 1 end
)";

// Levels `base`, `flight` and `moon`; `base` holds a script counting its frames and a falling box.
class KeptScenesTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		m_dir = std::filesystem::temp_directory_path() / "owl_kept_scenes";
		std::filesystem::remove_all(m_dir);
		std::filesystem::create_directories(m_dir / "scenes");
		mp_app = test::makeDummyApp("keptScenes");
		mp_app->addAssetDirectory({.title = "levels", .assetsPath = m_dir});
		std::ignore = writeScript(m_dir, "counter.lua", g_counter);
		const auto base = mkShared<Scene>();
		base->createEntity("Counter").addComponent<component::LuaScript>().scriptPath = "counter.lua";
		auto box = base->createEntity("Box");
		box.addComponent<component::PhysicBody>().body.type = SceneBody::BodyType::Dynamic;
		ASSERT_TRUE(SceneSerializer(base).serialize(m_dir / "scenes" / "base.owl"));
		for (const auto* name: {"flight.owl", "moon.owl"}) {
			const auto level = mkShared<Scene>();
			level->createEntity("Arrival");
			ASSERT_TRUE(SceneSerializer(level).serialize(m_dir / "scenes" / name));
		}
		m_scene = mkShared<Scene>();
		ASSERT_TRUE(SceneSerializer(m_scene).deserialize(m_dir / "scenes" / "base.owl"));
		m_scene->onStartRuntime();
		play(5);
	}

	void TearDown() override {
		if (m_scene)
			m_scene->onEndRuntime();
		m_scene.reset();
		app::Application::invalidate();
		mp_app.reset();
		std::filesystem::remove_all(m_dir);
		core::Log::invalidate();
	}

	void play(const int iFrames) const {
		for (int frame = 0; frame < iFrames; ++frame) m_scene->onUpdateRuntime(makeStep(16), false);
	}

	// Leave the running scene for a level, as a host does.
	void goTo(const std::string& iLevel, const bool iKeep) {
		m_scene->teleportRequest.pending = true;
		m_scene->teleportRequest.levelName = iLevel;
		m_scene->teleportRequest.keepCurrent = iKeep;
		LevelLoader loader;
		ASSERT_TRUE(loader.start(*m_scene));
		mp_app->getTaskScheduler().waitEmptyQueue();
		const auto result = loader.poll(*m_scene);
		ASSERT_TRUE(result.has_value());
		ASSERT_NE(result->scene, nullptr);
		LevelLoader::leave(m_scene, *result);
		m_scene = result->scene;
		if (m_scene->isSuspended())
			m_scene->onResumeRuntime();
		else
			m_scene->onStartRuntime();
	}

	static auto find(const Scene& iScene, const std::string& iName) -> Entity {
		for (const auto& entity: iScene.getAllEntities())
			if (entity.getName() == iName)
				return entity;
		return {};
	}

	// A global of the counter script.
	static auto counter(const Scene& iScene, const std::string& iName) -> int64_t {
		const auto& instance = find(iScene, "Counter").getComponent<component::LuaScript>().instance;
		return instance ? instance->getPropertyInt(iName).value_or(-1) : -1;
	}

	static auto boxHeight(const Scene& iScene) -> float {
		return find(iScene, "Box").getComponent<component::Transform>().transform.translation().y();
	}

	std::filesystem::path m_dir;
	shared<app::Application> mp_app;
	shared<Scene> m_scene;
};

}// namespace

TEST_F(KeptScenesTest, AKeptSceneComesBackAsItWasLeft) {
	OWL_REQUIRE_MODULE(SCRIPT);
	const auto base = m_scene;
	goTo("flight", true);
	EXPECT_TRUE(base->isSuspended());
	EXPECT_TRUE(m_scene->getKeptScenes()->isKept("scenes/base.owl"));
	EXPECT_TRUE(m_scene->getKeptScenes()->isKept("base"));
	EXPECT_EQ(counter(*base, "suspends"), 1);
	m_scene->getGameState().set("coins", int64_t{3});
	base->onUpdateRuntime(makeStep(16), false);
	EXPECT_EQ(counter(*base, "ticks"), 5);

	goTo("base", false);
	EXPECT_EQ(m_scene, base);
	EXPECT_FALSE(m_scene->isSuspended());
	EXPECT_EQ(m_scene->getKeptScenes()->getCount(), 0u);
	EXPECT_EQ(counter(*m_scene, "resumes"), 1);
	EXPECT_EQ(getInt(*m_scene, "coins"), 3);
	play(1);
	EXPECT_EQ(counter(*m_scene, "ticks"), 6);
}

TEST_F(KeptScenesTest, APersistentEntityReplacesTheOneOfTheKeptScene) {
	OWL_REQUIRE_MODULE(SCRIPT);
	auto hero = m_scene->createEntity("Hero");
	hero.addComponent<component::Persistent>();
	hero.addComponent<component::LuaScript>().scriptPath = "counter.lua";
	const auto uuid = hero.getUUID();
	goTo("flight", true);
	auto carried = m_scene->findEntityByUUID(uuid);
	ASSERT_TRUE(carried);
	carried.getComponent<component::Transform>().transform.translation().x() = 7.f;
	goTo("base", false);
	play(2);
	int heroes = 0;
	for (const auto& entity: m_scene->getAllEntities()) heroes += entity.getName() == "Hero" ? 1 : 0;
	EXPECT_EQ(heroes, 1);
	const auto back = m_scene->findEntityByUUID(uuid);
	ASSERT_TRUE(back);
	EXPECT_FLOAT_EQ(back.getComponent<component::Transform>().transform.translation().x(), 7.f);
	EXPECT_NE(back.getComponent<component::LuaScript>().instance, nullptr);
}

TEST_F(KeptScenesTest, ThePhysicsAndTheClockStopWhileSuspended) {
	OWL_REQUIRE_MODULE(PHYSICS);
	const auto height = boxHeight(*m_scene);
	const auto ticks = m_scene->getSimulationClock().getTotalTickCount();
	EXPECT_LT(height, 0.f);
	m_scene->onSuspendRuntime();
	play(20);
	EXPECT_FLOAT_EQ(boxHeight(*m_scene), height);
	m_scene->onResumeRuntime();
	EXPECT_EQ(m_scene->getSimulationClock().getTotalTickCount(), ticks);
	play(5);
	EXPECT_LT(boxHeight(*m_scene), height);
}

TEST_F(KeptScenesTest, WithoutTheOptionTheSceneEndsAndIsLoadedAgain) {
	const auto base = m_scene;
	goTo("flight", false);
	EXPECT_EQ(base->status, Scene::Status::Editing);
	EXPECT_EQ(m_scene->getKeptScenes()->getCount(), 0u);
	goTo("base", false);
	EXPECT_NE(m_scene, base);
}

TEST_F(KeptScenesTest, TheOldestEndsOverTheLimit) {
	const auto base = m_scene;
	goTo("flight", true);
	goTo("moon", true);
	EXPECT_EQ(base->status, Scene::Status::Editing);
	EXPECT_FALSE(m_scene->getKeptScenes()->isKept("base"));
	EXPECT_TRUE(m_scene->getKeptScenes()->isKept("flight"));

	m_scene->getKeptScenes()->setLimit(2);
	goTo("base", true);
	EXPECT_EQ(m_scene->getKeptScenes()->getCount(), 2u);
	m_scene->getKeptScenes()->setLimit(0);
	EXPECT_EQ(m_scene->getKeptScenes()->getCount(), 0u);
}

TEST_F(KeptScenesTest, DroppingAndStoppingEndTheKeptScene) {
	const auto base = m_scene;
	goTo("flight", true);
	EXPECT_TRUE(m_scene->getKeptScenes()->drop("base.owl"));
	EXPECT_FALSE(m_scene->getKeptScenes()->drop("base.owl"));
	EXPECT_EQ(base->status, Scene::Status::Editing);
	EXPECT_FALSE(base->isSuspended());

	const auto flight = m_scene;
	goTo("moon", true);
	m_scene->onEndRuntime();
	EXPECT_EQ(flight->status, Scene::Status::Editing);
}

TEST_F(KeptScenesTest, ANetworkedSceneIsNotKept) {
	auto& session = mp_app->getEngineContext().getNetworkSession();
	session.setTransportType(network::Transport::Type::Loopback);
	ASSERT_TRUE(session.host(0).has_value());
	const auto base = m_scene;
	goTo("flight", true);
	EXPECT_EQ(base->status, Scene::Status::Editing);
	EXPECT_EQ(m_scene->getKeptScenes()->getCount(), 0u);
}

TEST_F(KeptScenesTest, ASceneWithoutALevelIsNotKept) {
	m_scene->setLevelName({});
	goTo("flight", true);
	EXPECT_EQ(m_scene->getKeptScenes()->getCount(), 0u);
}

TEST_F(KeptScenesTest, ScriptsDriveTheKeptScenes) {
	OWL_REQUIRE_MODULE(SCRIPT);
	goTo("flight", true);
	const std::string code = "function on_create()\n"
							 "  gamestate.set('kept', scene.is_kept('base') and 1 or 0)\n"
							 "  gamestate.set('dropped', scene.drop_kept('base') and 1 or 0)\n"
							 "  gamestate.set('after', scene.is_kept('base') and 1 or 0)\n"
							 "  scene.set_kept_limit(3)\n"
							 "  scene.load_scene('moon', true)\n"
							 "  scene.transition_to('moon', {keep = true})\n"
							 "end\n";
	const script::ScriptInstance instance;
	instance.setScene(m_scene.get());
	ASSERT_TRUE(instance.createFromBuffer({code.begin(), code.end()}, "kept_test", 1));
	instance.onCreate();
	EXPECT_EQ(getInt(*m_scene, "kept"), 1);
	EXPECT_EQ(getInt(*m_scene, "dropped"), 1);
	EXPECT_EQ(getInt(*m_scene, "after"), 0);
	EXPECT_EQ(m_scene->getKeptScenes()->getLimit(), 3u);
	EXPECT_TRUE(m_scene->teleportRequest.keepCurrent);
	EXPECT_TRUE(mp_app->getEngineContext().getScreenTransition().isKeepingScene());
}
