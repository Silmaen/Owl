/**
 * @file ModSandbox_test.cpp
 * @author Silmaen
 * @date 22/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <data/assets/pack/ExtensionPermission.h>
#include <scene/Scene.h>
#include <script/LuaBindings.h>
#include <script/ScriptEngine.h>
#include <script/ScriptInstance.h>

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

using namespace owl;
using namespace owl::script;
using data::assets::pack::ExtensionPermission;
using data::assets::pack::PermissionSet;

namespace {

class ModSandboxTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		ScriptEngine::clearHostFunctions();
		ScriptEngine::registerHostFunction("game.reward", [](const std::map<std::string, HostValue>&) -> HostResult {
			return {.ok = true, .error = {}, .fields = {{"gold", int64_t{9}}}};
		});
		m_scene = mkShared<scene::Scene>();
	}

	void TearDown() override {
		ScriptEngine::clearHostFunctions();
		core::Log::invalidate();
	}

	// Runs `call` in a protected call: `ok` and `message` globals tell how it went.
	[[nodiscard]] auto probe(const std::string& iCall, const std::optional<PermissionSet>& iGranted) const
			-> shared<ScriptInstance> {
		auto instance = mkShared<ScriptInstance>();
		instance->setScene(m_scene.get());
		if (iGranted)
			instance->setModAccess("test.mod", *iGranted);
		const std::string source = "ok = false\nmessage = ''\n"
								   "function on_create()\n"
								   "  local done, err = pcall(function() " +
								   iCall +
								   " end)\n"
								   "  ok = done\n"
								   "  message = done and '' or tostring(err)\n"
								   "end\n";
		const std::vector<uint8_t> data{source.begin(), source.end()};
		EXPECT_TRUE(instance->createFromBuffer(data, "mod_test", 1));
		instance->onCreate();
		return instance;
	}

	[[nodiscard]] auto isDenied(const std::string& iCall, const PermissionSet iGranted = {}) const -> bool {
		const auto instance = probe(iCall, iGranted);
		return !instance->getPropertyBool("ok").value_or(true) &&
			   instance->getPropertyString("message").value_or("").find("permission") != std::string::npos;
	}

	shared<scene::Scene> m_scene;
};

auto grant(const ExtensionPermission iPermission) -> PermissionSet {
	PermissionSet set;
	set.add(iPermission);
	return set;
}

}// namespace

TEST_F(ModSandboxTest, everyTableIsAudited) {
	for (const auto& table: getLuaTables()) {
		const auto& rules = getLuaAccessRules();
		EXPECT_TRUE(std::ranges::any_of(rules, [&table](const LuaAccessRule& iRule) -> bool {
			return iRule.table == table.name && iRule.name == "*";
		})) << table.name;
	}
	for (const auto& rule: getLuaAccessRules()) {
		EXPECT_FALSE(rule.reason.empty()) << rule.table << "." << rule.name;
		if (rule.name == "*")
			continue;
		EXPECT_TRUE(std::ranges::any_of(getLuaBindings(),
										[&rule](const LuaBinding& iBinding) -> bool {
											return iBinding.table == rule.table && iBinding.name == rule.name;
										}))
				<< "rule of an unknown binding " << rule.table << "." << rule.name;
	}
	EXPECT_EQ(getBindingPermission("net", "host"), ExtensionPermission::Network);
	EXPECT_EQ(getBindingPermission("save", "save_game"), ExtensionPermission::UserFiles);
	EXPECT_FALSE(getBindingPermission("settings", "get").has_value());
	EXPECT_EQ(getBindingPermission("settings", "set"), ExtensionPermission::UserFiles);
	EXPECT_EQ(getBindingPermission("store", "unlock_achievement"), ExtensionPermission::Store);
	EXPECT_FALSE(getBindingPermission("store", "is_available").has_value());
	EXPECT_FALSE(getBindingPermission("entity", "get_name").has_value());
	EXPECT_FALSE(getBindingPermission("nothing", "here").has_value());
}

TEST_F(ModSandboxTest, networkIsDeniedWithoutItsPermission) {
	EXPECT_TRUE(isDenied("net.get_role()"));
	EXPECT_TRUE(isDenied("net.host(7777)"));
	EXPECT_FALSE(isDenied("net.get_role()", grant(ExtensionPermission::Network)));
	const auto instance = probe("net.get_role()", PermissionSet{});
	const auto message = instance->getPropertyString("message").value_or("");
	EXPECT_NE(message.find("net.get_role"), std::string::npos);
	EXPECT_NE(message.find("test.mod"), std::string::npos);
	EXPECT_NE(message.find("'network'"), std::string::npos);
}

TEST_F(ModSandboxTest, userFilesAreDeniedWithoutTheirPermission) {
	EXPECT_TRUE(isDenied("save.list_saves()"));
	EXPECT_TRUE(isDenied("save.write_prefab('x', 0)"));
	EXPECT_TRUE(isDenied("settings.set('volume', 1)"));
	EXPECT_TRUE(isDenied("settings.save()"));
	EXPECT_TRUE(isDenied("locale.set_language('fr')"));
	EXPECT_TRUE(isDenied("mods.apply()"));
	EXPECT_TRUE(isDenied("scene.spawn_prefab('user://prefabs/house')"));
	EXPECT_FALSE(isDenied("settings.get('volume')"));
	EXPECT_FALSE(isDenied("scene.spawn_prefab('prefabs/none.owlprefab')"));
	EXPECT_FALSE(isDenied("save.list_saves()", grant(ExtensionPermission::UserFiles)));
	EXPECT_FALSE(isDenied("scene.spawn_prefab('user://prefabs/house')", grant(ExtensionPermission::UserFiles)));
}

TEST_F(ModSandboxTest, storeIsDeniedWithoutItsPermission) {
	EXPECT_TRUE(isDenied("store.unlock_achievement('win')"));
	EXPECT_TRUE(isDenied("store.write_cloud('a', 'b')"));
	EXPECT_FALSE(isDenied("store.is_available()"));
	EXPECT_FALSE(isDenied("store.unlock_achievement('win')", grant(ExtensionPermission::Store)));
}

TEST_F(ModSandboxTest, hostFunctionsAreDeniedWithoutTheirPermission) {
	EXPECT_TRUE(isDenied("game.reward{}"));
	const auto granted = probe("gold = game.reward{}.gold", grant(ExtensionPermission::HostFunctions));
	EXPECT_TRUE(granted->getPropertyBool("ok").value_or(false));
	EXPECT_EQ(granted->getPropertyInt("gold").value_or(0), 9);
}

TEST_F(ModSandboxTest, gameScriptsAndGamePlayFunctionsStayOpen) {
	const auto game = probe("gold = game.reward{}.gold; net.get_role(); settings.get('volume')", std::nullopt);
	EXPECT_TRUE(game->getPropertyBool("ok").value_or(false)) << game->getPropertyString("message").value_or("");
	EXPECT_FALSE(game->getModPack().has_value());
	const auto mod = probe("gamestate.set('k', 1); log.info('hi'); entity.get_name(0); time.delta()", PermissionSet{});
	EXPECT_TRUE(mod->getPropertyBool("ok").value_or(false)) << mod->getPropertyString("message").value_or("");
	EXPECT_EQ(mod->getModPack().value_or(""), "test.mod");
	EXPECT_FALSE(isDenied("net.get_role()", PermissionSet::all()));
	EXPECT_FALSE(isDenied("game.reward{}", PermissionSet::all()));
}
