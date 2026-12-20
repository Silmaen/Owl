/**
 * @file HostFunctions_test.cpp
 * @author Silmaen
 * @date 20/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <scene/Scene.h>
#include <script/ScriptEngine.h>
#include <script/ScriptInstance.h>

#include <cstdint>
#include <map>
#include <string>
#include <variant>
#include <vector>

using namespace owl;
using namespace owl::script;

namespace {

class HostFunctionsTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		ScriptEngine::clearHostFunctions();
		m_scene = mkShared<scene::Scene>();
	}

	void TearDown() override {
		ScriptEngine::clearHostFunctions();
		core::Log::invalidate();
	}

	[[nodiscard]] auto run(const std::string& iSource) const -> shared<ScriptInstance> {
		auto instance = mkShared<ScriptInstance>();
		instance->setScene(m_scene.get());
		const std::vector<uint8_t> data{iSource.begin(), iSource.end()};
		EXPECT_TRUE(instance->createFromBuffer(data, "host_test", 1));
		instance->onCreate();
		return instance;
	}

	shared<scene::Scene> m_scene;
};

}// namespace

TEST_F(HostFunctionsTest, ARegisteredFunctionIsCallableFromAScript) {
	ScriptEngine::registerHostFunction("game_price", [](const std::map<std::string, HostValue>& iArgs) -> HostResult {
		const auto count = std::get<int64_t>(iArgs.at("count"));
		return {.ok = true, .error = {}, .fields = {{"total", count * 3}, {"label", std::string{"gold"}}}};
	});
	const auto instance = run("function on_create()\n"
							  "  local r = game_price{count = 4}\n"
							  "  total = r.total\n"
							  "  label = r.label\n"
							  "end\n");
	EXPECT_EQ(instance->getPropertyInt("total").value_or(0), 12);
	EXPECT_EQ(instance->getPropertyString("label").value_or(""), "gold");
}

TEST_F(HostFunctionsTest, ADottedPathCreatesNestedTables) {
	ScriptEngine::registerHostFunction("game.economy.price", [](const std::map<std::string, HostValue>&) -> HostResult {
		return {.ok = true, .error = {}, .fields = {{"value", 7.5}}};
	});
	ScriptEngine::registerHostFunction("game.economy.rate", [](const std::map<std::string, HostValue>&) -> HostResult {
		return {.ok = true, .error = {}, .fields = {{"value", true}}};
	});
	const auto instance = run("function on_create()\n"
							  "  value = game.economy.price{}.value\n"
							  "  flag = game.economy.rate{}.value\n"
							  "end\n");
	EXPECT_NEAR(instance->getPropertyFloat("value").value_or(0.f), 7.5f, 1e-4f);
	EXPECT_TRUE(instance->getPropertyBool("flag").value_or(false));
}

TEST_F(HostFunctionsTest, TheFunctionSurvivesANewState) {
	ScriptEngine::registerHostFunction("ping", [](const std::map<std::string, HostValue>&) -> HostResult {
		return {.ok = true, .error = {}, .fields = {{"n", int64_t{1}}}};
	});
	for (int reload = 0; reload < 2; ++reload) {
		const auto instance = run("function on_create()\n  n = ping{}.n\nend\n");
		EXPECT_EQ(instance->getPropertyInt("n").value_or(0), 1);
	}
}

TEST_F(HostFunctionsTest, AFailureBecomesALuaError) {
	ScriptEngine::registerHostFunction("fail", [](const std::map<std::string, HostValue>&) -> HostResult {
		return {.ok = false, .error = "nope", .fields = {}};
	});
	const auto instance = run("function on_create()\n"
							  "  local ok = pcall(fail, {})\n"
							  "  caught = not ok\n"
							  "end\n");
	EXPECT_TRUE(instance->getPropertyBool("caught").value_or(false));
}

TEST_F(HostFunctionsTest, ARegisteredPathReplacesTheFunction) {
	ScriptEngine::registerHostFunction("v", [](const std::map<std::string, HostValue>&) -> HostResult {
		return {.ok = true, .error = {}, .fields = {{"n", int64_t{1}}}};
	});
	ScriptEngine::registerHostFunction("v", [](const std::map<std::string, HostValue>&) -> HostResult {
		return {.ok = true, .error = {}, .fields = {{"n", int64_t{2}}}};
	});
	const auto instance = run("function on_create()\n  n = v{}.n\nend\n");
	EXPECT_EQ(instance->getPropertyInt("n").value_or(0), 2);
}
