/**
 * @file LuaEvents_test.cpp
 * @author Silmaen
 * @date 22/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <core/Timestep.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/component/LuaScript.h>
#include <script/EventBus.h>
#include <script/ScriptEngine.h>
#include <script/ScriptInstance.h>

#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <tuple>
#include <vector>

using namespace owl;
using namespace owl::scene;
using script::EventBus;
using script::EventValue;

namespace {

class LuaEvents : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		m_dir = std::filesystem::temp_directory_path() /
				("owl_lua_events_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
		std::filesystem::create_directories(m_dir);
	}

	void TearDown() override {
		script::ScriptEngine::setDefaultQuotas({});
		std::error_code error;
		std::filesystem::remove_all(m_dir, error);
		core::Log::invalidate();
	}

	// An entity running a script written to the test folder.
	auto addScript(Scene& ioScene, const std::string& iName, const std::string& iSource) const -> Entity {
		const auto path = m_dir / (iName + ".lua");
		std::ofstream{path} << iSource;
		auto entity = ioScene.createEntity(iName);
		entity.addComponent<component::LuaScript>().scriptPath = path.string();
		return entity;
	}

	static void step(Scene& ioScene) {
		core::Timestep timestep;
		timestep.forceUpdate(std::chrono::milliseconds{16});
		ioScene.onUpdateRuntime(timestep, false);
	}

	static auto instanceOf(const Entity& iEntity) -> const script::ScriptInstance& {
		return *iEntity.getComponent<component::LuaScript>().instance;
	}

	std::filesystem::path m_dir;
};

}// namespace

TEST(EventBus, deliversInRegistrationOrderAndQueuesNestedMessages) {
	EventBus bus;
	std::vector<std::string> seen;
	const auto first = bus.on("ping", [&](uint64_t, const std::string& iName, const EventValue&) -> void {
		seen.push_back("first " + iName);
		EXPECT_TRUE(bus.isDelivering());
		EXPECT_TRUE(bus.emit("pong", {}));
		seen.emplace_back("first done");
	});
	bus.on("ping",
		   [&](uint64_t, const std::string& iName, const EventValue&) -> void { seen.push_back("second " + iName); });
	bus.on("pong", [&](uint64_t, const std::string& iName, const EventValue&) -> void { seen.push_back(iName); });
	EXPECT_NE(first, 0u);
	EXPECT_EQ(bus.getHandlerCount("ping"), 2u);
	EXPECT_EQ(bus.getHandlerCount(), 3u);
	EXPECT_EQ(bus.getName(first), "ping");
	EXPECT_TRUE(bus.emit("ping", EventValue::makeTable()));
	EXPECT_EQ(seen, (std::vector<std::string>{"first ping", "first done", "second ping", "pong"}));
	EXPECT_FALSE(bus.isDelivering());
	EXPECT_TRUE(bus.off(first));
	EXPECT_FALSE(bus.off(first));
	EXPECT_TRUE(bus.getName(first).empty());
	EXPECT_EQ(bus.getHandlerCount("ping"), 1u);
}

TEST(EventBus, removedHandlersAreNotCalledAndLoopsAreCut) {
	EventBus bus;
	int calls = 0;
	uint64_t second = 0;
	const int owner = 0;
	bus.on("tick", [&](uint64_t, const std::string&, const EventValue&) -> void { bus.off(second); }, &owner);
	second = bus.on("tick", [&](uint64_t, const std::string&, const EventValue&) -> void { ++calls; }, &owner);
	EXPECT_TRUE(bus.emit("tick", {}));
	EXPECT_EQ(calls, 0);
	EXPECT_EQ(bus.getTokens(&owner, "tick").size(), 1u);
	EXPECT_EQ(bus.offOwner(&owner), 1u);
	EXPECT_EQ(bus.offOwner(nullptr), 0u);

	size_t echoes = 0;
	bus.on("echo", [&](uint64_t, const std::string& iName, const EventValue& iPayload) -> void {
		++echoes;
		std::ignore = bus.emit(iName, iPayload);
	});
	EXPECT_TRUE(bus.emit("echo", EventValue::makeNumber(1.0)));
	EXPECT_EQ(echoes, EventBus::maxMessagesPerEmit);
	bus.clear();
	EXPECT_EQ(bus.getHandlerCount(), 0u);
}

TEST(EventBus, payloadValues) {
	auto payload = EventValue::makeTable();
	payload.set("gold", EventValue::makeNumber(10.0));
	payload.set("who", EventValue::makeString("knight"));
	payload.set("gold", EventValue::makeNumber(12.0));
	payload.set("done", EventValue::makeBoolean(true));
	ASSERT_NE(payload.find("gold"), nullptr);
	EXPECT_DOUBLE_EQ(payload.find("gold")->number, 12.0);
	EXPECT_EQ(payload.find("who")->text, "knight");
	EXPECT_TRUE(payload.find("done")->boolean);
	EXPECT_EQ(payload.find("absent"), nullptr);
	EXPECT_EQ(payload.find("gold")->find("x"), nullptr);
	EXPECT_EQ(payload.count(), 7u);
	auto plain = EventValue::makeNumber(1.0);
	plain.set("a", {});
	EXPECT_EQ(plain.kind, EventValue::Kind::Table);

	EventBus bus;
	auto big = EventValue::makeTable();
	for (size_t index = 0; index < EventBus::maxPayloadValues; ++index)
		big.set(std::to_string(index), EventValue::makeBoolean(true));
	EXPECT_FALSE(bus.emit("big", big));
}

TEST_F(LuaEvents, messagesGoFromOneScriptToTheOthersAsCopies) {
	auto scene = mkShared<Scene>();
	const auto listener = addScript(*scene, "listener", R"(
got = 0
where = ""
name_seen = ""
flag = false
items = 0
function on_create()
	token = events.on("hit", function(payload, name)
		got = got + payload.amount
		where = payload.info.where
		name_seen = name
		flag = payload.flag
		items = #payload.list
		payload.info.where = "changed"
	end)
end
)");
	const auto sender = addScript(*scene, "sender", R"(
sent = false
kept = ""
refused = true
counted = 0
function on_update(dt)
	if sent then return end
	local message = { amount = 3, flag = true, list = { 1, 2, 3 }, info = { where = "gate" } }
	sent = events.emit("hit", message)
	kept = message.info.where
	refused = events.emit("hit", { callback = function() end })
	cyclic = {}
	cyclic.self = cyclic
	cycle_refused = events.emit("hit", cyclic)
	counted = events.count("hit")
end
)");
	scene->onStartRuntime();
	step(*scene);
	const auto& heard = instanceOf(listener);
	const auto& told = instanceOf(sender);
	EXPECT_EQ(told.getPropertyBool("sent"), true);
	EXPECT_EQ(told.getPropertyBool("refused"), false);
	EXPECT_EQ(told.getPropertyBool("cycle_refused"), false);
	EXPECT_EQ(told.getPropertyString("kept"), "gate");
	EXPECT_EQ(told.getPropertyInt("counted"), 1);
	EXPECT_EQ(heard.getPropertyInt("got"), 3);
	EXPECT_EQ(heard.getPropertyString("where"), "gate");
	EXPECT_EQ(heard.getPropertyString("name_seen"), "hit");
	EXPECT_EQ(heard.getPropertyBool("flag"), true);
	EXPECT_EQ(heard.getPropertyInt("items"), 3);
	EXPECT_EQ(scene->getEvents()->getHandlerCount("hit"), 1u);

	// C++ sends to the scripts too.
	auto payload = EventValue::makeTable();
	payload.set("amount", EventValue::makeNumber(4.0));
	payload.set("info", EventValue::makeTable());
	EXPECT_TRUE(scene->getEvents()->emit("hit", payload));
	EXPECT_EQ(heard.getPropertyInt("got"), 7);

	scene->onEndRuntime();
	EXPECT_EQ(scene->getEvents()->getHandlerCount(), 0u);
}

TEST_F(LuaEvents, handlersAreRemovedByFunctionOrTokenAndNestedEmitsAreQueued) {
	auto scene = mkShared<Scene>();
	const auto first = addScript(*scene, "first", R"(
log = ""
function on_create()
	local function record(payload, name) log = log .. name .. ";" end
	events.on("ping", function(payload, name)
		log = log .. "ping;"
		events.emit("pong", {})
		log = log .. "after;"
	end)
	events.on("pong", record)
	events.on("pong", record)
	t = events.on("other", record)
	removed_by_token = events.off("other", t)
	removed_twice = events.off("other", t)
	removed_wrong_name = events.off("pong", t)
	events.on("gone", record)
	removed_by_function = events.off("gone", record)
	not_mine = events.off("pong", function() end)
	count_pong = events.count("pong")
end
function on_update(dt)
	if started then return end
	started = true
	events.emit("ping")
end
)");
	scene->onStartRuntime();
	step(*scene);
	const auto& script = instanceOf(first);
	EXPECT_EQ(script.getPropertyString("log"), "ping;after;pong;pong;");
	EXPECT_EQ(script.getPropertyBool("removed_by_token"), true);
	EXPECT_EQ(script.getPropertyBool("removed_twice"), false);
	EXPECT_EQ(script.getPropertyBool("removed_wrong_name"), false);
	EXPECT_EQ(script.getPropertyBool("removed_by_function"), true);
	EXPECT_EQ(script.getPropertyBool("not_mine"), false);
	EXPECT_EQ(script.getPropertyInt("count_pong"), 2);
	EXPECT_EQ(scene->getEvents()->getHandlerCount("gone"), 0u);
	scene->onEndRuntime();
}

TEST_F(LuaEvents, aDestroyedScriptLeavesTheBus) {
	auto scene = mkShared<Scene>();
	auto doomed = addScript(*scene, "doomed", R"(
function on_create()
	events.on("hit", function() end)
end
)");
	addScript(*scene, "survivor", R"(
function on_create()
	events.on("hit", function() end)
end
)");
	scene->onStartRuntime();
	EXPECT_EQ(scene->getEvents()->getHandlerCount("hit"), 2u);
	scene->destroyEntityDeferred(doomed);
	step(*scene);
	EXPECT_EQ(scene->getEvents()->getHandlerCount("hit"), 1u);
	EXPECT_TRUE(scene->getEvents()->emit("hit", {}));
	scene->onEndRuntime();
}

TEST_F(LuaEvents, aHandlerOverItsQuotaDisablesItsScript) {
	script::ScriptEngine::setDefaultQuotas({.memoryBytes = size_t{64} * 1024 * 1024, .timePerCallMs = 30});
	auto scene = mkShared<Scene>();
	const auto stuck = addScript(*scene, "stuck", R"(
function on_create()
	events.on("hit", function() while true do end end)
	events.on("other", function() end)
end
)");
	const auto sender = addScript(*scene, "sender", R"(
function on_update(dt)
	if done then return end
	done = events.emit("hit", { a = 1 })
end
)");
	scene->onStartRuntime();
	step(*scene);
	EXPECT_TRUE(instanceOf(stuck).isDisabled());
	EXPECT_FALSE(instanceOf(sender).isDisabled());
	EXPECT_EQ(instanceOf(sender).getPropertyBool("done"), true);
	EXPECT_EQ(scene->getEvents()->getHandlerCount(), 0u);
	scene->onEndRuntime();
}

TEST_F(LuaEvents, aScriptWithoutSceneHasItsOwnBus) {
	const script::ScriptInstance instance;
	const std::string source = R"(
heard = 0
events.on("self", function(payload) heard = payload end)
sent = events.emit("self", 5)
)";
	ASSERT_TRUE(instance.createFromBuffer({source.begin(), source.end()}, "standalone", 0));
	EXPECT_EQ(instance.getPropertyBool("sent"), true);
	EXPECT_EQ(instance.getPropertyInt("heard"), 5);
}
