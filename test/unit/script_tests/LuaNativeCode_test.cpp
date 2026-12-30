/**
 * @file LuaNativeCode_test.cpp
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <core/external/lua.h>
#include <script/LuaEngine.h>
#include <script/ScriptEngine.h>

#include <cstdint>
#include <string>
#include <vector>

using namespace owl;
using namespace owl::script;

namespace {
auto toBuffer(const std::string& iText) -> std::vector<uint8_t> { return {iText.begin(), iText.end()}; }
}// namespace

TEST(LuaNativeCode, OnlyChunksMarkedNativeAreCompiled) {
	core::Log::init(core::Log::Level::Off);
	const LuaEngine plain;
	ASSERT_TRUE(plain.loadBuffer(toBuffer("function sum(n) local s = 0 for i = 1, n do s = s + i end return s end\n"),
								 "plain"));
	EXPECT_EQ(plain.getNativeFunctionCount(), 0u);
	const LuaEngine native;
	ASSERT_TRUE(native.loadBuffer(
			toBuffer("--!native\nfunction sum(n) local s = 0 for i = 1, n do s = s + i end return s end\n"), "native"));
#if defined(OWL_PLATFORM_WEB)
	EXPECT_FALSE(ScriptEngine::isNativeCodeSupported());
#endif
	if (ScriptEngine::isNativeCodeSupported())
		EXPECT_GT(native.getNativeFunctionCount(), 0u);
	else
		EXPECT_EQ(native.getNativeFunctionCount(), 0u);
	// A native function gives the same result as the interpreter.
	lua_getglobal(native.getState(), "sum");
	lua_pushnumber(native.getState(), 100);
	ASSERT_EQ(lua_pcall(native.getState(), 1, 1, 0), LUA_OK);
	EXPECT_EQ(lua_tonumber(native.getState(), -1), 5050.0);
	lua_pop(native.getState(), 1);
	core::Log::invalidate();
}

TEST(LuaNativeCode, TheGarbageCollectorTakesTheProjectTuning) {
	const auto before = ScriptEngine::getGcSettings();
	EXPECT_EQ(before, ScriptGcSettings{});
	ScriptEngine::setGcSettings({.goal = 50, .stepSizeKb = 4096});
	EXPECT_EQ(ScriptEngine::getGcSettings().goal, ScriptGcSettings::minGoal);
	EXPECT_EQ(ScriptEngine::getGcSettings().stepSizeKb, ScriptGcSettings::maxStepSizeKb);
	ScriptEngine::setGcSettings({.goal = 300, .stepSizeKb = 8});
	const LuaEngine engine;
	// Setting a value hands back the one in force.
	EXPECT_EQ(lua_gc(engine.getState(), LUA_GCSETGOAL, 200), 300);
	EXPECT_EQ(lua_gc(engine.getState(), LUA_GCSETSTEPSIZE, 1), 8);
	ScriptEngine::setGcSettings(before);
}
