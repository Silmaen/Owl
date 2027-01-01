/**
 * @file CallbackTime_test.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/component/LuaScript.h>
#include <script/ScriptInstance.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

using namespace owl;
using namespace owl::script;

namespace {

constexpr std::string_view g_source = R"(
count = 0
function on_update(dt)
	count = count + 1
end
function on_tick(dt)
	count = count + 1
end
)";

// Loads the source under its own name, without a scene.
void load(ScriptInstance& ioScript, const std::string& iName) {
	const std::string text{g_source};
	const std::vector<uint8_t> data(text.begin(), text.end());
	ASSERT_TRUE(ioScript.createFromBuffer(data, iName, 0));
}

}// namespace

TEST(ScriptCallbackSink, DisabledSinkRecordsNothing) {
	core::Log::init(core::Log::Level::Off);
	const auto sink = mkShared<ScriptCallbackSink>();
	ScriptInstance script;
	script.setCallbackSink(sink);
	load(script, "disabled.lua");
	EXPECT_TRUE(script.callFunction("on_update"));
	EXPECT_TRUE(sink->calls.empty());
	core::Log::invalidate();
}

TEST(ScriptCallbackSink, TimesEachCallbackByName) {
	core::Log::init(core::Log::Level::Off);
	const auto sink = mkShared<ScriptCallbackSink>();
	sink->enabled = true;
	ScriptInstance script;
	script.setCallbackSink(sink);
	load(script, "timed.lua");
	EXPECT_TRUE(script.callFunction("on_update"));
	EXPECT_TRUE(script.callFunction("on_update"));
	EXPECT_TRUE(script.callFunction("on_tick"));
	EXPECT_TRUE(sink->calls.contains("on_update"));
	EXPECT_TRUE(sink->calls.contains("on_tick"));
	EXPECT_GE(sink->calls.at("on_update").nanoseconds, 0);
	core::Log::invalidate();
}

TEST(SceneScriptCallbackTimes, OnlyTheTimedFramesFillTheList) {
	core::Log::init(core::Log::Level::Off);
	const auto dir = std::filesystem::temp_directory_path() / "owl_callback_time_test";
	std::filesystem::create_directories(dir);
	const auto file = dir / "ticker.lua";
	{
		std::ofstream out(file);
		out << g_source;
	}
	const auto sc = mkShared<scene::Scene>();
	auto host = sc->createEntity("Ticker");
	host.addComponent<scene::component::LuaScript>().scriptPath = file.string();
	sc->onStartRuntime();
	core::Timestep step;
	step.forceUpdate(std::chrono::milliseconds{16});
	sc->onUpdateRuntime(step, false);
	EXPECT_TRUE(sc->getLastScriptCallbackTimes().empty());
	sc->setRuntimeTimingsEnabled(true);
	sc->onUpdateRuntime(step, false);
	const auto& times = sc->getLastScriptCallbackTimes();
	EXPECT_TRUE(std::ranges::any_of(times, [&file](const scene::ScriptCallbackTime& iTime) -> bool {
		return iTime.script == file.string() && iTime.callback == "on_update";
	}));
	sc->setRuntimeTimingsEnabled(false);
	sc->onUpdateRuntime(step, false);
	EXPECT_TRUE(sc->getLastScriptCallbackTimes().empty());
	sc->onEndRuntime();
	std::filesystem::remove_all(dir);
	core::Log::invalidate();
}
