/**
 * @file FrameBench_test.cpp
 * @author Silmaen
 * @date 05/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include "FrameBench.h"
#include "FrameBenchStats.h"

#include <core/YamlEmitter.h>
#include <scene/Replay.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

using namespace owl::nest::runner;

TEST(FrameBenchStats, PercentileInterpolates) {
	const std::vector sorted{1.0, 2.0, 3.0, 4.0, 5.0};
	EXPECT_DOUBLE_EQ(percentile(sorted, 0.0), 1.0);
	EXPECT_DOUBLE_EQ(percentile(sorted, 0.5), 3.0);
	EXPECT_DOUBLE_EQ(percentile(sorted, 1.0), 5.0);
	EXPECT_DOUBLE_EQ(percentile(sorted, 0.125), 1.5);
	EXPECT_DOUBLE_EQ(percentile({}, 0.5), 0.0);
}

TEST(FrameBenchStats, SummarizeUnsortedSeries) {
	const auto summary = summarize({5.0, 1.0, 4.0, 2.0, 3.0});
	EXPECT_EQ(summary.count, 5u);
	EXPECT_DOUBLE_EQ(summary.median, 3.0);
	EXPECT_DOUBLE_EQ(summary.iqr, 2.0);
	EXPECT_DOUBLE_EQ(summary.mean, 3.0);
	EXPECT_DOUBLE_EQ(summary.min, 1.0);
	EXPECT_DOUBLE_EQ(summary.max, 5.0);
	EXPECT_DOUBLE_EQ(summary.p95, 4.8);
	EXPECT_EQ(summarize({}).count, 0u);
}

TEST(FrameBenchStats, RankCostsAveragesOverFramesAndSortsByTime) {
	// Two frames: "scene" is absent from the second one, which counts as zero there.
	const std::vector<CostEntry> entries{
			{.name = "scene", .detail = {}, .ms = 2.0, .draws = 4.0},
			{.name = "gui", .detail = {}, .ms = 1.0, .draws = 1.0},
			{.name = "scene", .detail = {}, .ms = 4.0, .draws = 8.0},
			{.name = "game.lua", .detail = "on_update", .ms = 3.0, .draws = 0.0},
	};
	const auto lines = rankCosts(entries, 2, 20);
	ASSERT_EQ(lines.size(), 3u);
	EXPECT_EQ(lines[0].name, "scene");
	EXPECT_DOUBLE_EQ(lines[0].meanMs, 3.0);
	EXPECT_DOUBLE_EQ(lines[0].meanDraws, 6.0);
	EXPECT_EQ(lines[1].name, "game.lua");
	EXPECT_EQ(lines[1].detail, "on_update");
	EXPECT_DOUBLE_EQ(lines[1].meanMs, 1.5);
	EXPECT_EQ(lines[2].name, "gui");
	EXPECT_DOUBLE_EQ(lines[2].meanMs, 0.5);
	EXPECT_EQ(rankCosts(entries, 2, 1).size(), 1u);
	EXPECT_TRUE(rankCosts({}, 2, 20).empty());
}

TEST(FrameBenchOptions, ParseAndReject) {
	const auto scene = owl::test::getRootPath() / "engine_demo" / "scenes" / "main_menu.owl";
	const std::string sceneArg = scene.string();
	std::array<std::string, 12> storage{"OwlRunner", "--frame-bench", sceneArg, "--frames", "42",      "--warmup",
										"3",         "--backend",     "null",   "--size",   "640x480", "--vsync"};
	std::vector<char*> argv;
	for (auto& arg: storage) argv.push_back(arg.data());
	EXPECT_TRUE(hasFrameBenchFlag(static_cast<int>(argv.size()), argv.data()));
	const auto options = parseFrameBenchOptions(static_cast<int>(argv.size()), argv.data(), scene.parent_path());
	ASSERT_TRUE(options.has_value());
	EXPECT_EQ(options->frames, 42u);
	EXPECT_EQ(options->warmup, 3u);
	EXPECT_EQ(options->backend, owl::renderer::gpu::RenderAPI::Type::Null);
	EXPECT_EQ(options->size.x(), 640u);
	EXPECT_EQ(options->size.y(), 480u);
	EXPECT_TRUE(options->vSync);
	EXPECT_EQ(options->project, owl::test::getRootPath() / "engine_demo");

	storage[8] = "metal";
	EXPECT_FALSE(parseFrameBenchOptions(static_cast<int>(argv.size()), argv.data(), scene.parent_path()).has_value());
	storage[8] = "null";
	storage[2] = "missing_scene.owl";
	EXPECT_FALSE(parseFrameBenchOptions(static_cast<int>(argv.size()), argv.data(), scene.parent_path()).has_value());
	std::array<std::string, 5> withUser{"OwlRunner", "--frame-bench", sceneArg, "--user-dir", "bench_user"};
	std::vector<char*> userArgv;
	for (auto& arg: withUser) userArgv.push_back(arg.data());
	const auto withUserDir =
			parseFrameBenchOptions(static_cast<int>(userArgv.size()), userArgv.data(), scene.parent_path());
	ASSERT_TRUE(withUserDir.has_value());
	EXPECT_TRUE(withUserDir->userSettings);
	EXPECT_FALSE(options->userSettings);
	std::array<std::string, 5> capture{"OwlRunner", "--frame-bench", sceneArg, "--capture", "shots/frame.png"};
	std::vector<char*> captureArgv;
	for (auto& arg: capture) captureArgv.push_back(arg.data());
	const auto withCapture =
			parseFrameBenchOptions(static_cast<int>(captureArgv.size()), captureArgv.data(), scene.parent_path());
	ASSERT_TRUE(withCapture.has_value());
	EXPECT_EQ(withCapture->capture, scene.parent_path() / "shots" / "frame.png");
	EXPECT_TRUE(options->capture.empty());
	std::array<std::string, 5> extra{"OwlRunner", "--frame-bench", sceneArg, "--assets", "fixtures"};
	std::vector<char*> extraArgv;
	for (auto& arg: extra) extraArgv.push_back(arg.data());
	const auto withAssets =
			parseFrameBenchOptions(static_cast<int>(extraArgv.size()), extraArgv.data(), scene.parent_path());
	ASSERT_TRUE(withAssets.has_value());
	ASSERT_EQ(withAssets->assets.size(), 1u);
	EXPECT_EQ(withAssets->assets.front(), scene.parent_path() / "fixtures");
	EXPECT_TRUE(options->assets.empty());
	std::array<std::string, 1> plain{"OwlRunner"};
	std::vector<char*> plainArgv{plain[0].data()};
	EXPECT_FALSE(hasFrameBenchFlag(1, plainArgv.data()));
}

TEST(FrameBenchOptions, ParseReplay) {
	const auto scene = owl::test::getRootPath() / "engine_demo" / "scenes" / "main_menu.owl";
	const auto dir = std::filesystem::temp_directory_path() / "owl_frame_bench_replay_parse";
	std::filesystem::create_directories(dir);
	const auto replayFile = dir / "ascent.owlreplay";
	owl::scene::Replay replay;
	replay.scene = "scenes/main_menu.owl";
	replay.frames.resize(3);
	ASSERT_TRUE(replay.saveFile(replayFile));
	const std::string sceneArg = scene.string();
	const std::string replayArg = replayFile.string();
	std::array<std::string, 7> storage{"OwlRunner", "--frame-bench", sceneArg, "--replay", replayArg, "--frames", "5"};
	std::vector<char*> argv;
	for (auto& arg: storage) argv.push_back(arg.data());
	const auto withFrames = parseFrameBenchOptions(static_cast<int>(argv.size()), argv.data(), scene.parent_path());
	ASSERT_TRUE(withFrames.has_value());
	EXPECT_EQ(withFrames->replay, replayFile);
	EXPECT_EQ(withFrames->frames, 5u);

	std::array<std::string, 5> alone{"OwlRunner", "--frame-bench", sceneArg, "--replay", replayArg};
	std::vector<char*> aloneArgv;
	for (auto& arg: alone) aloneArgv.push_back(arg.data());
	const auto withoutFrames =
			parseFrameBenchOptions(static_cast<int>(aloneArgv.size()), aloneArgv.data(), scene.parent_path());
	ASSERT_TRUE(withoutFrames.has_value());
	EXPECT_EQ(withoutFrames->frames, 0u);

	std::array<std::string, 4> missingValue{"OwlRunner", "--frame-bench", sceneArg, "--replay"};
	std::vector<char*> missingArgv;
	for (auto& arg: missingValue) missingArgv.push_back(arg.data());
	EXPECT_FALSE(parseFrameBenchOptions(static_cast<int>(missingArgv.size()), missingArgv.data(), scene.parent_path())
						 .has_value());

	storage[4] = (dir / "no_such.owlreplay").string();
	argv[4] = storage[4].data();
	EXPECT_FALSE(parseFrameBenchOptions(static_cast<int>(argv.size()), argv.data(), scene.parent_path()).has_value());

	replay.scene = "/games/demo/scenes/main_menu.owl";
	const auto runnerFile = dir / "runner.owlreplay";
	ASSERT_TRUE(replay.saveFile(runnerFile));
	storage[4] = runnerFile.string();
	argv[4] = storage[4].data();
	EXPECT_TRUE(parseFrameBenchOptions(static_cast<int>(argv.size()), argv.data(), scene.parent_path()).has_value());

	replay.scene = "scenes/platformer_house.owl";
	const auto otherFile = dir / "other_scene.owlreplay";
	ASSERT_TRUE(replay.saveFile(otherFile));
	storage[4] = otherFile.string();
	argv[4] = storage[4].data();
	EXPECT_FALSE(parseFrameBenchOptions(static_cast<int>(argv.size()), argv.data(), scene.parent_path()).has_value());

	std::filesystem::remove_all(dir);
}

TEST(FrameBenchRun, NullBackendWritesReport) {
#ifndef OWL_RUNNER_EXECUTABLE
	GTEST_SKIP() << "OwlRunner is not built (OWL_BUILD_NEST=OFF).";
#else
	const auto scene = owl::test::getRootPath() / "engine_demo" / "scenes" / "platformer_house.owl";
	const auto out = std::filesystem::temp_directory_path() / "owl_frame_bench_test.json";
	std::filesystem::remove(out);
	auto command = std::format(R"("{}" --frame-bench "{}" --backend null --frames 8 --warmup 2 --out "{}")",
							   OWL_RUNNER_EXECUTABLE, scene.string(), out.string());
#ifdef OWL_PLATFORM_WINDOWS
	// cmd /c strips the first and last quote of a line that starts with one: wrap the whole line.
	command = std::format(R"("{}")", command);
#endif
	// NOLINTNEXTLINE(bugprone-command-processor) The bench is the runner process itself.
	ASSERT_EQ(std::system(command.c_str()), 0);
	ASSERT_TRUE(exists(out));
	const auto reportDocument = owl::core::YamlDocument::fromFile(out);
	const auto report = reportDocument->getRoot();
	EXPECT_EQ(report["backend"].as<std::string>(), "null");
	EXPECT_EQ(report["frames_measured"].as<uint32_t>(), 8u);
	EXPECT_FALSE(report["interrupted"].as<bool>());
	EXPECT_FALSE(report["gpu_timestamps"].as<bool>());
	const auto startup = report["startup_ms"];
	EXPECT_GT(startup["engine_ready"].as<double>(), 0.0);
	EXPECT_GE(startup["first_frame"].as<double>(), startup["engine_ready"].as<double>());
	const auto summary = report["summary"];
	EXPECT_EQ(summary["cpu_total_ms"]["count"].as<uint32_t>(), 8u);
	EXPECT_GT(summary["cpu_total_ms"]["median"].as<double>(), 0.0);
	EXPECT_EQ(summary["gpu_busy_ms"]["count"].as<uint32_t>(), 0u);
	EXPECT_EQ(summary["queue_wait_idle"]["max"].as<double>(), 0.0);
	EXPECT_GT(summary["draw_calls"]["median"].as<double>(), 0.0);
	EXPECT_DOUBLE_EQ(summary["render_scale"]["median"].as<double>(), 1.0);
	EXPECT_TRUE(report["passes"].isSequence());
	EXPECT_LE(report["passes"].size(), 20u);
	EXPECT_TRUE(report["script_callbacks"].isSequence());
	EXPECT_LE(report["script_callbacks"].size(), 20u);
	const auto samples = report["samples"];
	ASSERT_EQ(samples.size(), 8u);
	EXPECT_TRUE(samples[0]["gpu_busy_ms"].isNull());
	EXPECT_GE(samples[0]["cpu_total_ms"].as<double>(), samples[0]["cpu_render_prep_ms"].as<double>());
	std::filesystem::remove(out);
#endif
}

TEST(FrameBenchRun, NullBackendReplaysTheRecording) {
#ifndef OWL_RUNNER_EXECUTABLE
	GTEST_SKIP() << "OwlRunner is not built (OWL_BUILD_NEST=OFF).";
#else
	constexpr uint32_t replayFrames = 8;
	const auto scene = owl::test::getRootPath() / "engine_demo" / "scenes" / "platformer_house.owl";
	const auto dir = std::filesystem::temp_directory_path() / "owl_frame_bench_replay_run";
	std::filesystem::create_directories(dir);
	const auto replayFile = dir / "walk.owlreplay";
	const auto out = dir / "replay_report.json";
	owl::scene::Replay replay;
	replay.scene = "scenes/platformer_house.owl";
	replay.frames.assign(replayFrames,
						 owl::scene::ReplayFrame{.duration = std::chrono::duration_cast<owl::core::Timestep::duration>(
														 std::chrono::milliseconds{16}),
												 .input = {},
												 .cursorCaptured = false,
												 .pointer = std::nullopt});
	ASSERT_TRUE(replay.saveFile(replayFile));
	auto command = std::format(R"("{}" --frame-bench "{}" --backend null --warmup 2 --replay "{}" --out "{}")",
							   OWL_RUNNER_EXECUTABLE, scene.string(), replayFile.string(), out.string());
#ifdef OWL_PLATFORM_WINDOWS
	command = std::format(R"("{}")", command);
#endif
	// NOLINTNEXTLINE(bugprone-command-processor) The bench is the runner process itself.
	ASSERT_EQ(std::system(command.c_str()), 0);
	ASSERT_TRUE(exists(out));
	const auto reportDocument = owl::core::YamlDocument::fromFile(out);
	const auto report = reportDocument->getRoot();
	EXPECT_EQ(report["replay"].as<std::string>(), "walk.owlreplay");
	EXPECT_EQ(report["replay_ticks"].as<uint32_t>(), replayFrames);
	EXPECT_EQ(report["frames_requested"].as<uint32_t>(), 0u);
	// The replay starts with the second frame of the bench: one of its frames falls in the warm-up.
	EXPECT_EQ(report["frames_measured"].as<uint32_t>(), replayFrames - 1);
	std::filesystem::remove_all(dir);
#endif
}

TEST(FrameBenchOptions, ParsePickedPixels) {
	const auto scene = owl::test::getRootPath() / "engine_demo" / "scenes" / "main_menu.owl";
	const std::string sceneArg = scene.string();
	std::array<std::string, 7> storage{"OwlRunner", "--frame-bench", sceneArg, "--pick", "160,90", "--pick", "0,179"};
	std::vector<char*> argv;
	for (auto& arg: storage) argv.push_back(arg.data());
	const auto options = parseFrameBenchOptions(static_cast<int>(argv.size()), argv.data(), scene.parent_path());
	ASSERT_TRUE(options.has_value());
	ASSERT_EQ(options->picks.size(), 2u);
	EXPECT_EQ(options->picks[0], (owl::math::vec2ui{160, 90}));
	EXPECT_EQ(options->picks[1], (owl::math::vec2ui{0, 179}));
	storage[6] = "12";
	EXPECT_FALSE(parseFrameBenchOptions(static_cast<int>(argv.size()), argv.data(), scene.parent_path()).has_value());
	storage[6] = "a,b";
	EXPECT_FALSE(parseFrameBenchOptions(static_cast<int>(argv.size()), argv.data(), scene.parent_path()).has_value());
}

TEST(FrameBenchOptions, ParseMods) {
	const auto root = owl::test::getRootPath();
	const auto scene = root / "engine_demo" / "scenes" / "main_menu.owl";
	const std::string sceneArg = scene.string();
	std::array<std::string, 5> storage{"OwlRunner", "--frame-bench", sceneArg, "--mods", "../extensions"};
	std::vector<char*> argv;
	for (auto& arg: storage) argv.push_back(arg.data());
	const auto options = parseFrameBenchOptions(static_cast<int>(argv.size()), argv.data(), scene.parent_path());
	ASSERT_TRUE(options.has_value());
	ASSERT_EQ(options->mods.size(), 1u);
	EXPECT_EQ(options->mods.front(), root / "engine_demo" / "extensions");
	storage[4] = "no_such_mods";
	EXPECT_FALSE(parseFrameBenchOptions(static_cast<int>(argv.size()), argv.data(), scene.parent_path()).has_value());
}

TEST(FrameBenchProject, ListsTheEnabledExtensions) {
	const auto demo = owl::test::getRootPath() / "engine_demo";
	EXPECT_EQ(getProjectExtensions(demo).size(), 6u);
	EXPECT_TRUE(getProjectExtensions({}).empty());

	const auto project = std::filesystem::temp_directory_path() / "owl_frame_bench_extensions";
	std::filesystem::remove_all(project);
	EXPECT_TRUE(getProjectExtensions(project).empty());
	for (const std::string_view id: {std::string_view{"demo.bounty"}, std::string_view{"demo.recolour"}}) {
		std::filesystem::create_directories(project / "extensions" / id);
		std::filesystem::copy_file(demo / "extensions" / id / "extension.yml",
								   project / "extensions" / id / "extension.yml");
	}
	{
		std::ofstream file(project / "owl_project.yml");
		file << "OwlProject:\n  name: Bench\n  disabledExtensions: [demo.bounty]\n";
	}
	const auto packs = getProjectExtensions(project);
	ASSERT_EQ(packs.size(), 1u);
	EXPECT_EQ(packs.front().filename(), "demo.recolour");
	std::filesystem::remove_all(project);
}

TEST(FrameBenchRun, MountsTheProjectPacksAndTheMods) {
#ifndef OWL_RUNNER_EXECUTABLE
	GTEST_SKIP() << "OwlRunner is not built (OWL_BUILD_NEST=OFF).";
#else
	const auto demo = owl::test::getRootPath() / "engine_demo";
	const auto scene = demo / "scenes" / "platformer_house.owl";
	const auto log = std::filesystem::temp_directory_path() / "owl_frame_bench_packs.txt";
	const auto readLog = [&log]() -> std::string {
		std::ifstream file(log);
		return {std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
	};
	const auto run = [&log](const std::string& iArgs) -> int {
		auto command = std::format(R"("{}" --frame-bench {} --backend null --frames 2 --warmup 1 > "{}" 2>&1)",
								   OWL_RUNNER_EXECUTABLE, iArgs, log.string());
#ifdef OWL_PLATFORM_WINDOWS
		command = std::format(R"("{}")", command);
#endif
		// NOLINTNEXTLINE(bugprone-command-processor) The bench is the runner process itself.
		return std::system(command.c_str());
	};
	ASSERT_EQ(run(std::format(R"("{}")", scene.string())), 0) << readLog();
	EXPECT_NE(readLog().find("Extensions: 6 pack(s) mounted"), std::string::npos) << readLog();

	const auto project = std::filesystem::temp_directory_path() / "owl_frame_bench_mods";
	std::filesystem::create_directories(project);
	{
		std::ofstream file(project / "owl_project.yml");
		file << "OwlProject:\n  name: Mods\n";
	}
	ASSERT_EQ(run(std::format(R"("{}" --project "{}" --assets "{}" --mods "{}")", scene.string(), project.string(),
							  demo.string(), (demo / "extensions" / "demo.recolour").string())),
			  0)
			<< readLog();
	EXPECT_NE(readLog().find("Extensions: 1 pack(s) mounted (demo.recolour)"), std::string::npos) << readLog();
	std::filesystem::remove_all(project);
	std::filesystem::remove(log);
#endif
}
