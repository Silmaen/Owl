/**
 * @file profiler_test.cpp
 * @author Silmaen
 * @date 03/08/2023
 * Copyright (c) 2023 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <debug/Profiler.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>

using namespace owl::debug;

TEST(profiler, creation) {
	auto& prof = Profiler::get();
	prof.beginSession("bob", "");
	prof.endSession();
	owl::core::Log::init(owl::core::Log::Level::Off);
	prof.beginSession("bob", "");
	prof.endSession();
	const std::filesystem::path file("test_profile.json");
	prof.beginSession("bob2", file.string());
	const std::filesystem::path file2("test_profile2.json");
	prof.beginSession("bob2", file.string());
	prof.endSession();
	EXPECT_TRUE(exists(file));
	EXPECT_FALSE(exists(file2));
	remove(file);
	remove(file2);
	owl::core::Log::invalidate();
}

TEST(profiler, timer) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	// Without a profiler backend a timer has nothing to report: it only has to be safe to scope and stop.
	EXPECT_NO_THROW({ const ProfileTimer timer("toto"); });
	EXPECT_NO_THROW({
		ProfileTimer timer("toto2");
		timer.stop();
	});
	owl::core::Log::invalidate();
}

TEST(profiler, theTimersOfEveryThreadReachTheFile) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	auto& prof = Profiler::get();
	const std::filesystem::path file("test_profile_threads.json");
	{ const ProfileTimer before("before the session"); }
	prof.beginSession("threads", file.string());
	{ const ProfileTimer main("main scope"); }
	std::thread worker([] -> void { const ProfileTimer timer("worker scope"); });
	worker.join();
	prof.endSession();
	{ const ProfileTimer after("after the session"); }
	std::stringstream text;
	text << std::ifstream(file).rdbuf();
	const std::string json = text.str();
	EXPECT_NE(json.find(R"("name":"main scope")"), std::string::npos);
	EXPECT_NE(json.find(R"("name":"worker scope")"), std::string::npos);
	EXPECT_EQ(json.find("before the session"), std::string::npos);
	EXPECT_EQ(json.find("after the session"), std::string::npos);
	EXPECT_TRUE(json.ends_with("]}"));
	remove(file);
	owl::core::Log::invalidate();
}

TEST(profiler, backendMatchesTheBuild) {
#if defined(OWL_PROFILER_TRACY)
	EXPECT_EQ(getProfilerBackend(), ProfilerBackend::Tracy);
#elif defined(OWL_PROFILER_CHROME)
	EXPECT_EQ(getProfilerBackend(), ProfilerBackend::Chrome);
#else
	EXPECT_EQ(getProfilerBackend(), ProfilerBackend::None);
#endif
}

TEST(profiler, facadeWithoutConnectedProfiler) {
	EXPECT_FALSE(isProfilerConnected());
	setProfilerThreadName("Test thread");
	static constexpr ProfileSourceLocation location{.name = "zone",
													.function = "facadeWithoutConnectedProfiler",
													.file = __FILE__,
													.line = __LINE__,
													.color = 0};
	{ const ProfileZone zone{&location}; }
	markProfilerFrame();
}

namespace {
void profiledFunction() {
	OWL_PROFILE_FUNCTION()

	OWL_PROFILE_SCOPE("Macro scope")
	OWL_PROFILE_FRAME_MARK()
}
}// namespace

TEST(profiler, macrosCompileInEveryBackend) {
	OWL_PROFILE_THREAD_NAME("Macro thread")
	profiledFunction();
	SUCCEED();
}
