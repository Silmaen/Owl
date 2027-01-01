/**
 * @file LuaJobs_test.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Core.h>
#include <core/Log.h>
#include <core/Timestep.h>
#include <core/task/Scheduler.h>
#include <scene/Scene.h>
#include <script/LuaBindings.h>
#include <script/LuaEngine.h>
#include <script/ScriptEngine.h>

#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <thread>
#include <vector>

using namespace owl;
using namespace owl::script;

namespace {

auto toBuffer(const std::string& iText) -> std::vector<uint8_t> { return {iText.begin(), iText.end()}; }

auto modules() -> const std::map<std::string, std::string>& {
	static const std::map<std::string, std::string> s_modules{
			{"jobs/sum.lua",
			 "local tools = require('jobs.tools')\n"
			 "return function(args)\n"
			 "	local total = 0\n"
			 "	for _, value in ipairs(args.values) do total = total + tools.double(value) end\n"
			 "	return { total = total, name = args.name, nested = { args.flag, tools.double(0.25) } }\n"
			 "end\n"},
			{"jobs/tools.lua", "return { double = function(x) return 2 * x end }"},
			{"jobs/bytes.lua", "return function(data)\n"
							   "	buffer.writeu8(data, 0, buffer.readu8(data, 0) + 1)\n"
							   "	return data\n"
							   "end\n"},
			{"jobs/draw.lua", "return function(args) return math.random(1000000000) end"},
			{"jobs/fail.lua", "return function(args) error('no way to ' .. args) end"},
			{"jobs/reach.lua", "return function(args) return scene.find_entity('Player') end"},
			{"jobs/log_reach.lua", "return function(args) return log.nothing end"},
			{"jobs/closure.lua", "return function(args) return { f = function() end } end"},
			{"jobs/table.lua", "return {}"},
			{"jobs/endless.lua", "return function(args) while true do pcall(function() while true do end end) end end"},
			{"jobs/greedy.lua", "return function(args)\n"
								"	local kept = {}\n"
								"	for i = 1, 1e9 do kept[i] = string.rep('x', 1024) .. i end\n"
								"end\n"},
	};
	return s_modules;
}

class LuaJobsTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		m_saved = ScriptEngine::getDefaultQuotas();
		mp_scheduler = mkUniq<core::task::Scheduler>();
		mp_scene = mkUniq<scene::Scene>();
		mp_scene->setTaskScheduler(mp_scheduler.get());
		mp_engine = makeEngine(mp_scene.get());
	}

	void TearDown() override {
		mp_engine.reset();
		mp_scene.reset();
		mp_scheduler.reset();
		ScriptEngine::setDefaultQuotas(m_saved);
		core::Log::invalidate();
	}

	static auto makeEngine(scene::Scene* iScene) -> uniq<LuaEngine> {
		auto engine = mkUniq<LuaEngine>();
		// The quotas under test are those of the jobs.
		engine->setQuotas({.memoryBytes = size_t{64} * 1024 * 1024, .timePerCallMs = 0});
		registerBindings(engine->getState());
		setBoundScene(engine->getState(), iScene);
		engine->setModuleReader([](const std::string& iPath) -> std::optional<std::vector<uint8_t>> {
			const auto found = modules().find(iPath);
			return found != modules().end() ? std::optional{toBuffer(found->second)} : std::nullopt;
		});
		return engine;
	}

	[[nodiscard]] auto run(const std::string& iSource) const -> bool {
		return mp_engine->loadBuffer(toBuffer(iSource), "test");
	}

	[[nodiscard]] auto text(const std::string& iName) const -> std::string {
		return mp_engine->getGlobalString(iName).value_or("?");
	}

	[[nodiscard]] auto flag(const std::string& iName) const -> bool {
		return mp_engine->getGlobalBool(iName).value_or(false);
	}

	// Seconds the running jobs take to end.
	[[nodiscard]] auto drainSeconds() const -> double {
		const auto start = std::chrono::steady_clock::now();
		mp_scheduler->waitEmptyQueue();
		return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
	}

	// Starts the endless job and leaves it the time to enter its loop.
	void startEndless() const {
		ASSERT_TRUE(run("id = jobs.start('jobs.endless')"));
		mp_scheduler->frame(core::Timestep{});
		std::this_thread::sleep_for(std::chrono::milliseconds{50});
		ASSERT_TRUE(run("state = jobs.poll(id)"));
		EXPECT_EQ(text("state"), "running");
	}

	// Far below the time quota of a job, one minute.
	static constexpr double g_PromptSeconds = 20.0;

	ScriptQuotas m_saved;
	uniq<core::task::Scheduler> mp_scheduler;
	uniq<scene::Scene> mp_scene;
	uniq<LuaEngine> mp_engine;
};

}// namespace

TEST_F(LuaJobsTest, AJobGivesWhatTheFunctionCalledDirectlyGives) {
	ASSERT_TRUE(run("args = { values = { 1, 2, 3.5 }, name = 'plan', flag = true }\n"
					"id = jobs.start('jobs.sum', args)\n"
					"before = jobs.poll(id)\n"));
	EXPECT_EQ(text("before"), "running");
	mp_scheduler->waitEmptyQueue();
	ASSERT_TRUE(run("local here = require('jobs.sum')(args)\n"
					"state, result = jobs.poll(id)\n"
					"same = result.total == here.total and result.name == here.name\n"
					"    and result.nested[1] == true and result.nested[2] == here.nested[2]\n"
					"after = jobs.poll(id)\n"));
	EXPECT_EQ(text("state"), "done");
	EXPECT_TRUE(flag("same"));
	EXPECT_EQ(text("after"), "unknown");
}

TEST_F(LuaJobsTest, ABufferIsCopiedBothWays) {
	ASSERT_TRUE(run("data = buffer.create(3)\n"
					"buffer.writeu8(data, 0, 41)\n"
					"id = jobs.start('jobs.bytes', data)\n"));
	mp_scheduler->waitEmptyQueue();
	ASSERT_TRUE(
			run("local _, result = jobs.poll(id)\n"
				"ok = buffer.len(result) == 3 and buffer.readu8(result, 0) == 42 and buffer.readu8(data, 0) == 41\n"));
	EXPECT_TRUE(flag("ok"));
}

TEST_F(LuaJobsTest, TwoJobsRunAndTheRandomDependsOnTheArgumentsOnly) {
	ASSERT_TRUE(
			run("local one = { a = 1, b = 2 }\n"
				"local two = { b = 2 }\n"
				"two.a = 1\n"
				"ids = { jobs.start('jobs.draw', one), jobs.start('jobs.draw', two), jobs.start('jobs.draw', 3) }\n"));
	mp_scheduler->waitEmptyQueue();
	ASSERT_TRUE(run("local r = {}\n"
					"for i, id in ipairs(ids) do r[i] = select(2, jobs.poll(id)) end\n"
					"ok = r[1] == r[2] and r[1] ~= r[3] and r[3] ~= nil\n"));
	EXPECT_TRUE(flag("ok"));
}

TEST_F(LuaJobsTest, AFailedJobGivesItsError) {
	ASSERT_TRUE(run("ids = {}\n"
					"for i, name in ipairs({ 'fail', 'reach', 'log_reach', 'closure', 'table' }) do\n"
					"	ids[i] = jobs.start('jobs.' .. name, 'win')\n"
					"end\n"));
	mp_scheduler->waitEmptyQueue();
	ASSERT_TRUE(run("local wanted = { 'no way to win', \"'scene' does not exist in a job\",\n"
					"	\"'log.nothing' does not exist in a job\", \"field 'f': a function cannot\",\n"
					"	'returns the function to run' }\n"
					"missed = ''\n"
					"for i, id in ipairs(ids) do\n"
					"	local state, message = jobs.poll(id)\n"
					"	if state ~= 'error' or not message:find(wanted[i], 1, true) then\n"
					"		missed = missed .. i .. ': ' .. state .. ' ' .. tostring(message) .. '\\n'\n"
					"	end\n"
					"end\n"));
	EXPECT_EQ(text("missed"), "");
}

TEST_F(LuaJobsTest, WhatIsNotPlainDataIsRefused) {
	ASSERT_TRUE(run("local cycle = {}\n"
					"cycle.me = cycle\n"
					"local cases = {\n"
					"	{ 'jobs.sum', function() end, 'a function cannot' },\n"
					"	{ 'jobs.sum', { values = { print } }, \"field 'values': a function cannot\" },\n"
					"	{ 'jobs.sum', cycle, 'a table holds itself' },\n"
					"	{ 'jobs.sum', setmetatable({}, {}), 'metatable' },\n"
					"	{ 'jobs.sum', { [{}] = 1 }, 'a table key cannot' },\n"
					"	{ 'jobs.sum', buffer.create(17 * 1024 * 1024), 'more than 16 MiB' },\n"
					"	{ 'jobs.absent', nil, \"no module 'jobs.absent'\" },\n"
					"	{ '../sum', nil, 'is not a module name' },\n"
					"}\n"
					"missed = ''\n"
					"for i, case in ipairs(cases) do\n"
					"	local ok, message = pcall(jobs.start, case[1], case[2])\n"
					"	if ok or not message:find(case[3], 1, true) then missed = missed .. i .. ': ' .. "
					"tostring(message) end\n"
					"end\n"));
	EXPECT_EQ(text("missed"), "");
}

TEST_F(LuaJobsTest, AScriptKeepsABoundedNumberOfJobs) {
	ASSERT_TRUE(
			run("local started = 0\n"
				"while started < 100 and pcall(jobs.start, 'jobs.draw') do started = started + 1 end\n"
				"ok = started == 64 and jobs.cancel(1) and not jobs.cancel(1) and pcall(jobs.start, 'jobs.draw')\n"));
	EXPECT_TRUE(flag("ok"));
}

TEST_F(LuaJobsTest, ACancelledEndlessJobStops) {
	startEndless();
	ASSERT_TRUE(run("cancelled = jobs.cancel(id)\nstate = jobs.poll(id)"));
	EXPECT_TRUE(flag("cancelled"));
	EXPECT_EQ(text("state"), "unknown");
	EXPECT_LT(drainSeconds(), g_PromptSeconds);
}

TEST_F(LuaJobsTest, TheEndOfTheScriptStopsItsJobs) {
	startEndless();
	mp_engine.reset();
	mp_scene.reset();
	EXPECT_LT(drainSeconds(), g_PromptSeconds);
}

TEST_F(LuaJobsTest, TheEndOfTheSchedulerStopsTheJobs) {
	startEndless();
	mp_scene->setTaskScheduler(nullptr);
	const auto start = std::chrono::steady_clock::now();
	mp_scheduler.reset();
	EXPECT_LT(std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(), g_PromptSeconds);
	// The place the job held is free again.
	mp_scheduler = mkUniq<core::task::Scheduler>();
	mp_scene->setTaskScheduler(mp_scheduler.get());
	ASSERT_TRUE(run("id = jobs.start('jobs.draw')"));
	mp_scheduler->waitEmptyQueue();
	ASSERT_TRUE(run("state = jobs.poll(id)"));
	EXPECT_EQ(text("state"), "done");
}

TEST_F(LuaJobsTest, AGreedyJobMeetsItsMemoryLimit) {
	ScriptEngine::setDefaultQuotas({.memoryBytes = size_t{4} * 1024 * 1024, .timePerCallMs = 0});
	ASSERT_TRUE(run("id = jobs.start('jobs.greedy')"));
	mp_scheduler->waitEmptyQueue();
	ASSERT_TRUE(run("state, message = jobs.poll(id)"));
	EXPECT_EQ(text("state"), "error");
	EXPECT_NE(text("message").find("memory"), std::string::npos) << text("message");
}

TEST_F(LuaJobsTest, ALongJobMeetsItsTimeLimit) {
	// A job has 240 times the time of a call.
	ScriptEngine::setDefaultQuotas({.memoryBytes = size_t{64} * 1024 * 1024, .timePerCallMs = 1});
	ASSERT_TRUE(run("id = jobs.start('jobs.endless')"));
	mp_scheduler->waitEmptyQueue();
	ASSERT_TRUE(run("state, message = jobs.poll(id)"));
	EXPECT_EQ(text("state"), "error");
	EXPECT_NE(text("message").find("time budget"), std::string::npos) << text("message");
}

TEST_F(LuaJobsTest, WithoutASchedulerTheJobRunsAtOnce) {
	mp_engine = makeEngine(nullptr);
	ASSERT_TRUE(run("state, result = jobs.poll(jobs.start('jobs.sum', { values = { 4 } }))\nok = result.total == 8"));
	EXPECT_EQ(text("state"), "done");
	EXPECT_TRUE(flag("ok"));
}
