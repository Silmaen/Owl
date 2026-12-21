/**
 * @file PersistentWorld_test.cpp
 * @author Silmaen
 * @date 20/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <app/EngineContext.h>
#include <core/Log.h>
#include <scene/Autosave.h>
#include <scene/GameState.h>
#include <scene/SaveManager.h>
#include <scene/Scene.h>
#include <script/ScriptInstance.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <string>
#include <tuple>
#include <variant>
#include <vector>

using namespace owl;
using namespace owl::scene;

namespace {

struct TempSaves {
	TempSaves() {
		core::Log::init(core::Log::Level::Off);
		SaveManager::setGameName("OwlPersistentWorld_" +
								 std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
	}

	~TempSaves() {
		if (const auto dir = SaveManager::getSaveDirectory(); exists(dir))
			std::filesystem::remove_all(dir.parent_path());
		core::Log::invalidate();
	}

	TempSaves(const TempSaves&) = delete;

	TempSaves(TempSaves&&) = delete;

	auto operator=(const TempSaves&) -> TempSaves& = delete;

	auto operator=(TempSaves&&) -> TempSaves& = delete;
};

auto runLua(Scene& iScene, const std::string& iSource) -> void {
	const script::ScriptInstance instance;
	instance.setScene(&iScene);
	const std::vector<uint8_t> data{iSource.begin(), iSource.end()};
	ASSERT_TRUE(instance.createFromBuffer(data, "persistent_world", 1));
	instance.onCreate();
}

}// namespace

TEST(PersistentWorld, ATableKeepsItsNestedValuesThroughASave) {
	const TempSaves guard;
	auto scn = mkShared<Scene>();
	runLua(*scn, "function on_create()\n"
				 "  gamestate.set('colony', {name = 'Alpha', pop = 12, ratio = 0.5, open = true,\n"
				 "    stock = {iron = 3, tags = {'a', 'b'}}, ids = {10, 20, 30}})\n"
				 "end\n");
	const auto* table = scn->getGameState().findTable("colony");
	ASSERT_NE(table, nullptr);
	EXPECT_EQ(table->fields.at("name").text, "Alpha");
	EXPECT_EQ(table->fields.at("ids").items.size(), 3u);
	EXPECT_EQ(table->fields.at("stock").fields.at("tags").items.size(), 2u);

	ASSERT_TRUE(SaveManager::save(1, scn, "scenes/x.owl"));
	auto loaded = mkShared<Scene>();
	ASSERT_TRUE(SaveManager::load(1, loaded).success);
	const auto* back = loaded->getGameState().findTable("colony");
	ASSERT_NE(back, nullptr);
	EXPECT_EQ(*back, *table);

	runLua(*loaded, "function on_create()\n"
					"  local c = gamestate.get('colony')\n"
					"  gamestate.set('check', c.stock.tags[2] .. c.ids[3] .. tostring(c.open) .. c.pop .. c.ratio)\n"
					"end\n");
	const auto check = loaded->getGameState().get("check");
	ASSERT_TRUE(check.has_value());
	EXPECT_EQ(std::get<std::string>(*check), "b30true120.5");
}

TEST(PersistentWorld, ASavedTableSurvivesLevelsAndAScalarReplacesIt) {
	const TempSaves guard;
	auto scn = mkShared<Scene>();
	runLua(*scn, "function on_create()\n  gamestate.set('t', {1, 2})\nend\n");
	ASSERT_NE(scn->getGameState().findTable("t"), nullptr);
	runLua(*scn, "function on_create()\n  gamestate.set('t', 5)\nend\n");
	EXPECT_EQ(scn->getGameState().findTable("t"), nullptr);
	EXPECT_EQ(std::get<int64_t>(*scn->getGameState().get("t")), 5);
	runLua(*scn, "function on_create()\n  gamestate.set('t', {x = 1})\n  gamestate.remove('t')\nend\n");
	EXPECT_EQ(scn->getGameState().findTable("t"), nullptr);
}

TEST(PersistentWorld, ATooDeepTableIsRefused) {
	const TempSaves guard;
	auto scn = mkShared<Scene>();
	runLua(*scn, "function on_create()\n"
				 "  local t = {}\n"
				 "  t.self = t\n"
				 "  local ok = pcall(gamestate.set, 'loop', t)\n"
				 "  gamestate.set('refused', not ok)\n"
				 "end\n");
	EXPECT_TRUE(std::get<bool>(*scn->getGameState().get("refused")));
	EXPECT_EQ(scn->getGameState().findTable("loop"), nullptr);
}

TEST(PersistentWorld, MigrationsRunOnAnOlderSaveInOrder) {
	const TempSaves guard;
	const auto dir = std::filesystem::temp_directory_path() / "owl_persistent_world_migration";
	std::filesystem::create_directories(dir);
	const auto scriptPath = dir / "director.lua";
	{
		std::ofstream file(scriptPath);
		file << "save.register_migration(1, function()\n"
				"  gamestate.set('gold', gamestate.get('old_gold', 0) * 2)\n"
				"  gamestate.remove('old_gold')\n"
				"end)\n"
				"save.register_migration(2, function()\n"
				"  gamestate.set('gold', gamestate.get('gold') + 1)\n"
				"  gamestate.set('log', 'v2')\n"
				"end)\n";
	}

	auto old = mkShared<Scene>();
	old->getGameState().set("old_gold", int64_t{5});
	ASSERT_TRUE(SaveManager::save(1, old, ""));

	auto loaded = mkShared<Scene>();
	ASSERT_TRUE(SaveManager::load(1, loaded).success);
	loaded->getSceneScript().scriptPath = scriptPath.string();
	EXPECT_TRUE(loaded->getGameState().isMigrationPending());
	loaded->onStartRuntime();
	EXPECT_FALSE(loaded->getGameState().isMigrationPending());
	EXPECT_EQ(loaded->getGameState().getDataVersion(), 2);
	EXPECT_EQ(std::get<int64_t>(*loaded->getGameState().get("gold")), 11);
	EXPECT_FALSE(loaded->getGameState().get("old_gold").has_value());
	loaded->onEndRuntime();

	ASSERT_TRUE(SaveManager::save(2, loaded, ""));
	auto again = mkShared<Scene>();
	ASSERT_TRUE(SaveManager::load(2, again).success);
	again->getSceneScript().scriptPath = scriptPath.string();
	EXPECT_EQ(again->getGameState().getDataVersion(), 2);
	again->onStartRuntime();
	EXPECT_EQ(std::get<int64_t>(*again->getGameState().get("gold")), 11);
	again->onEndRuntime();

	auto fresh = mkShared<Scene>();
	fresh->getSceneScript().scriptPath = scriptPath.string();
	fresh->getGameState().set("old_gold", int64_t{5});
	fresh->onStartRuntime();
	EXPECT_EQ(fresh->getGameState().getDataVersion(), 2);
	EXPECT_TRUE(fresh->getGameState().get("old_gold").has_value());
	fresh->onEndRuntime();
	std::filesystem::remove_all(dir);
}

TEST(PersistentWorld, TheAutosaverFollowsItsPolicy) {
	Autosaver saver;
	EXPECT_FALSE(saver.onUpdate({}, 100.0));
	const AutosaveSettings timed{.intervalSeconds = 10.f, .onSceneChange = false, .slot = 7};
	EXPECT_FALSE(saver.onUpdate(timed, 4.0));
	EXPECT_FALSE(saver.onUpdate(timed, 4.0));
	EXPECT_TRUE(saver.onUpdate(timed, 4.0));
	EXPECT_FALSE(saver.onUpdate(timed, 4.0));
	EXPECT_FALSE(saver.onSceneChange(timed));
	const AutosaveSettings onChange{.intervalSeconds = 0.f, .onSceneChange = true, .slot = 7};
	EXPECT_TRUE(onChange.isEnabled());
	EXPECT_FALSE(AutosaveSettings{}.isEnabled());
	int sceneA = 0;
	int sceneB = 0;
	Autosaver loop;
	EXPECT_TRUE(loop.onFrame(onChange, 0.016, &sceneA));
	EXPECT_FALSE(loop.onFrame(onChange, 0.016, &sceneA));
	EXPECT_TRUE(loop.onFrame(onChange, 0.016, &sceneB));
}

TEST(PersistentWorld, TheAutosavePolicyIsSetFromLua) {
	const TempSaves guard;
	app::EngineContext context;
	auto scn = mkShared<Scene>();
	scn->setEngineContext(&context);
	runLua(*scn, "function on_create()\n  save.set_autosave(30, true, 5)\nend\n");
	const auto& policy = context.getAutosaveSettings();
	EXPECT_FLOAT_EQ(policy.intervalSeconds, 30.f);
	EXPECT_TRUE(policy.onSceneChange);
	EXPECT_EQ(policy.slot, 5u);
	runLua(*scn, "function on_create()\n  local p = save.get_autosave()\n  gamestate.set('slot', p.slot)\nend\n");
	EXPECT_EQ(std::get<int64_t>(*scn->getGameState().get("slot")), 5);
}

TEST(PersistentWorld, ALargeSaveSizeAndLoadTime) {
	const TempSaves guard;
	auto scn = mkShared<Scene>();
	runLua(*scn, "function on_create()\n"
				 "  local records = {}\n"
				 "  for i = 1, 500 do\n"
				 "    records[i] = {id = i, name = 'colony_' .. i, pop = i * 3, happy = 0.25 * (i % 4),\n"
				 "      stock = {iron = i, water = 2 * i}, tags = {'a', 'b'}}\n"
				 "  end\n"
				 "  gamestate.set('records', records)\n"
				 "end\n");
	using Clock = std::chrono::steady_clock;
	const auto start = Clock::now();
	ASSERT_TRUE(SaveManager::save(3, scn, ""));
	const auto saved = Clock::now();
	auto loaded = mkShared<Scene>();
	ASSERT_TRUE(SaveManager::load(3, loaded).success);
	const auto done = Clock::now();
	const auto size = std::filesystem::file_size(SaveManager::getSaveDirectory() / "save_3.owl_save");
	std::fputs(std::format("500 records: save {:.1f} ms, load {:.1f} ms, file {} bytes\n",
						   std::chrono::duration<double, std::milli>(saved - start).count(),
						   std::chrono::duration<double, std::milli>(done - saved).count(), size)
					   .c_str(),
			   stdout);
	const auto* records = loaded->getGameState().findTable("records");
	ASSERT_NE(records, nullptr);
	EXPECT_EQ(records->items.size(), 500u);
	const auto totalMs = std::chrono::duration<double, std::milli>(done - start).count();
	EXPECT_LT(totalMs, 5000.0);
}
