/**
* @file main.cpp
 * @author Silmaen
 * @date 24/11/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */
#include <owl.h>

#include "RunnerLayer.h"
#include "SmokeTest.h"
#include <app/EntryPoint.h>
#include <core/YamlEmitter.h>
#include <platform/UserDirectory.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>


namespace owl {

namespace {
// Early configuration read from runner.yml before Application creation.
struct EarlyConfig {
	// Pack file path.
	std::string packFile;
	// Game display name for the window title.
	std::string gameName{"Owl Runner"};
	// Icon file path.
	std::string icon{"icons/logo_owl_icon.png"};
	// Window width.
	uint32_t width{1280};
	// Window height.
	uint32_t height{720};
	// Whether the game draws an ImGui overlay; without the key, a development runner keeps it.
	bool imGui{true};
	// Renderer families of the game; without the key, all of them.
	renderer::RendererSet renderers;
};

auto readEarlyConfig(const std::filesystem::path& iWorkDir) -> EarlyConfig {
	EarlyConfig cfg;
	const auto config = iWorkDir / "runner.yml";
	if (!std::filesystem::exists(config))
		return cfg;
	try {
		const auto dataDocument = core::YamlDocument::fromFile(config);
		const auto data = dataDocument->getRoot();
		if (const auto rc = data["RunnerConfig"]; rc) {
			if (const auto pf = rc["PackFile"]; pf)
				cfg.packFile = pf.as<std::string>();
			if (const auto gn = rc["GameName"]; gn)
				cfg.gameName = gn.as<std::string>();
			if (const auto ic = rc["Icon"]; ic) {
				// Only use the icon if the file exists on disk (not just in the pack).
				if (const auto iconPath = ic.as<std::string>(); std::filesystem::exists(iWorkDir / iconPath))
					cfg.icon = iconPath;
			}
			if (const auto w = rc["WindowWidth"]; w)
				cfg.width = w.as<uint32_t>();
			if (const auto h = rc["WindowHeight"]; h)
				cfg.height = h.as<uint32_t>();
			if (const auto gui = rc["ImGui"]; gui)
				cfg.imGui = gui.as<bool>();
			if (const auto renderers = rc["Renderers"]; renderers)
				cfg.renderers = renderer::RendererSet::fromNames(renderers.as<std::vector<std::string>>());
		}
	} catch (const std::exception& iEx) {
		std::fputs("Warning: failed to parse runner.yml: ", stderr);
		std::fputs(iEx.what(), stderr);
		std::fputc('\n', stderr);
	}
	return cfg;
}

// Command-line options of the runner.
struct RunnerOptions {
	// Run without window, GPU nor audio (Null backends).
	bool headless{false};
	// Do not watch the asset directories (hot reload is on by default when no pack is configured).
	bool noHotReload{false};
	// Smoke-test options (inactive when frames is 0).
	nest::runner::SmokeTest smokeTest;
	// Session of the first scene recorded or replayed.
	nest::runner::ReplayOptions replay;
};

// `--record <file>` and `--replay <file>`, relative to the caller's folder.
auto parseReplayOptions(const int iArgc, char** iArgv, const std::filesystem::path& iCallerDir)
		-> nest::runner::ReplayOptions {
	nest::runner::ReplayOptions options;
	const std::span args(iArgv, static_cast<size_t>(iArgc));
	for (size_t i = 1; i + 1 < args.size(); ++i) {
		const std::string_view arg(args[i]);
		if (arg == "--record")
			options.record = iCallerDir / args[++i];
		else if (arg == "--replay")
			options.replay = iCallerDir / args[++i];
	}
	return options;
}

auto parseOptions(const int iArgc, char** iArgv, const std::filesystem::path& iCallerDir) -> RunnerOptions {
	RunnerOptions options;
	options.replay = parseReplayOptions(iArgc, iArgv, iCallerDir);
	const std::span args(iArgv, static_cast<size_t>(iArgc));
	for (size_t i = 1; i < args.size(); ++i) {
		const std::string_view arg(args[i]);
		if (arg == "--headless") {
			options.headless = true;
		} else if (arg == "--no-hot-reload") {
			options.noHotReload = true;
		}
	}
	auto smokeTest = nest::runner::parseSmokeTestOptions(iArgc, iArgv);
	if (!smokeTest.has_value()) {
		std::fputs("OwlRunner: ", stderr);
		std::fputs(smokeTest.error().c_str(), stderr);
		std::fputs(".\nUsage: OwlRunner [--headless] [--no-hot-reload] [--smoke-test [N] [--timestep-ms T]] "
				   "[--record <file> | --replay <file>] [--user-dir <dir>]\n",
				   stderr);
		std::exit(2);
	}
	options.smokeTest = *smokeTest;
	return options;
}

}// namespace

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wweak-vtables")
class OwlNest final : public app::Application {
public:
	OwlNest() = delete;
	OwlNest(const app::AppParams& iParam, const nest::runner::SmokeTest& iSmokeTest,
			const nest::runner::ReplayOptions& iReplay)
		: Application(iParam) {
		if (getState() == State::Running)
			pushRunner(mkShared<nest::runner::RunnerLayer>(iSmokeTest), iReplay);
	}

	OwlNest(const app::AppParams& iParam, nest::runner::ScenarioTest iScenario,
			const nest::runner::ReplayOptions& iReplay)
		: Application(iParam) {
		if (getState() == State::Running)
			pushRunner(mkShared<nest::runner::RunnerLayer>(std::move(iScenario)), iReplay);
		else
			setExitCode(4);
	}

	OwlNest(const app::AppParams& iParam, const nest::runner::FrameBenchOptions& iBench) : Application(iParam) {
		if (getState() != State::Running) {
			setExitCode(4);
			return;
		}
		nest::runner::ReplayOptions replay;
		replay.replay = iBench.replay;
		pushRunner(mkShared<nest::runner::RunnerLayer>(iBench), replay);
	}

private:
	void pushRunner(const shared<nest::runner::RunnerLayer>& iRunner, const nest::runner::ReplayOptions& iReplay) {
		if (!iRunner->setReplayOptions(iReplay)) {
			setExitCode(2);
			close();
			return;
		}
		pushLayer(iRunner);
	}
};

namespace {
auto createFrameBenchApplication(const int iArgc, char** iArgv, const std::filesystem::path& iCallerDir,
								 const core::Timestep::time_point iProcessStart) -> shared<app::Application> {
	auto options = nest::runner::parseFrameBenchOptions(iArgc, iArgv, iCallerDir);
	if (!options.has_value()) {
		std::fputs("OwlRunner --frame-bench: ", stderr);
		std::fputs(options.error().c_str(), stderr);
		std::fputs(
				".\nUsage: OwlRunner --frame-bench <scene.owl> [--frames N] [--warmup M] "
				"[--backend vulkan|opengl|null] [--out results.json] [--project <dir>] [--assets <dir>] [--mods <dir>] "
				"[--size WxH] "
				"[--timestep-ms T] [--vsync] [--validation] [--hot-reload] [--capture frame.png [--pick X,Y]...] "
				"[--replay <file>] [--user-dir <dir>]\n",
				stderr);
		std::exit(2);
	}
	options->processStart = iProcessStart;
	const bool headless = options->backend == renderer::gpu::RenderAPI::Type::Null;
	return mkShared<OwlNest>(
			app::AppParams{
					.args = iArgv,
					.name = "Owl Frame Bench",
#ifdef OWL_ASSETS_LOCATION
					.assetsPattern = OWL_ASSETS_LOCATION,
#endif
					.width = options->size.x(),
					.height = options->size.y(),
					.argCount = iArgc,
					.renderer = options->backend,
					.sound = sound::SoundAPI::Type::Null,
					.hasGui = !headless,
					.useDebugging = options->validation,
					.isDummy = headless,
					.useConfigFile = false,
					.vSync = options->vSync,
					.hotReload = options->hotReload,
			},
			*options);
}

auto findScenarioFlag(const int iArgc, char** iArgv) -> std::optional<std::string> {
	const std::span args(iArgv, static_cast<size_t>(iArgc));
	for (size_t i = 1; i + 1 < args.size(); ++i)
		if (std::string_view(args[i]) == "--scenario")
			return std::string{args[i + 1]};
	return std::nullopt;
}

auto createScenarioApplication(const int iArgc, char** iArgv, const std::filesystem::path& iCallerDir,
							   const std::string& iFile) -> shared<app::Application> {
	auto scenario = nest::runner::ScenarioTest::load(iCallerDir / iFile, iCallerDir);
	if (!scenario.has_value()) {
		std::fputs("OwlRunner --scenario ", stderr);
		std::fputs(iFile.c_str(), stderr);
		std::fputs(": ", stderr);
		std::fputs(scenario.error().c_str(), stderr);
		std::fputs(".\n", stderr);
		std::exit(2);
	}
	const auto backend = nest::runner::ScenarioTest::parseScenarioBackend(iArgc, iArgv);
	if (!backend.has_value()) {
		std::fputs("OwlRunner --scenario: ", stderr);
		std::fputs(backend.error().c_str(), stderr);
		std::fputs(".\n", stderr);
		std::exit(2);
	}
	const bool headless = *backend == renderer::gpu::RenderAPI::Type::Null;
	return mkShared<OwlNest>(app::AppParams{.args = iArgv,
											.name = "Owl Scenario",
#ifdef OWL_ASSETS_LOCATION
											.assetsPattern = OWL_ASSETS_LOCATION,
#endif
											.argCount = iArgc,
											.renderer = *backend,
											.sound = sound::SoundAPI::Type::Null,
											.hasGui = !headless,
											.isDummy = headless,
											.useConfigFile = false,
											.vSync = false},
							 std::move(*scenario), parseReplayOptions(iArgc, iArgv, iCallerDir));
}
}// namespace
OWL_DIAG_POP

auto app::createApplication(int iArgc, char** iArgv) -> shared<Application> {
	const auto processStart = core::Timestep::clock::now();
	const auto callerDir = std::filesystem::current_path();
	if (iArgc > 0 && iArgv[0] != nullptr) {
		if (const auto exeDir = std::filesystem::absolute(std::filesystem::path(iArgv[0])).parent_path();
			std::filesystem::exists(exeDir)) {
			std::filesystem::current_path(exeDir);
		}
	}

	// Saves, settings and logs of a headless run in a folder of its own, not beside the runner.
	const std::span args(iArgv, static_cast<size_t>(std::max(iArgc, 0)));
	for (size_t i = 1; i + 1 < args.size(); ++i)
		if (std::string_view{args[i]} == "--user-dir")
			platform::setUserDirectory(callerDir / args[i + 1]);

	const bool headlessRun =
			nest::runner::hasFrameBenchFlag(iArgc, iArgv) || findScenarioFlag(iArgc, iArgv).has_value() ||
			std::ranges::any_of(args, [](const char* iArg) -> bool {
				return iArg != nullptr &&
					   (std::string_view{iArg} == "--headless" || std::string_view{iArg} == "--smoke-test");
			});
	if (headlessRun) {
		// Lua `print` writes to stdout: line buffered, a run killed by a timeout keeps every line.
		std::setvbuf(stdout, nullptr, _IOLBF, BUFSIZ);
		core::Log::setFlushEveryLine(true);
	}

	if (nest::runner::hasFrameBenchFlag(iArgc, iArgv))
		return createFrameBenchApplication(iArgc, iArgv, callerDir, processStart);
	if (const auto scenario = findScenarioFlag(iArgc, iArgv))
		return createScenarioApplication(iArgc, iArgv, callerDir, *scenario);

	const auto workDir = std::filesystem::current_path();
	const auto [packFile, gameName, icon, width, height, imGui, renderers] = readEarlyConfig(workDir);
	const auto options = parseOptions(iArgc, iArgv, callerDir);

	AppParams params{
			.args = iArgv,
			.name = gameName,
#ifdef OWL_ASSETS_LOCATION
			.assetsPattern = OWL_ASSETS_LOCATION,
#endif
			.icon = icon,
			.width = width,
			.height = height,
			.argCount = iArgc,
			.hasGui = imGui,
			.renderers = renderers,
			.packFile = packFile,
			.hotReload = packFile.empty() && !options.noHotReload,
	};
	if (options.headless) {
		params.renderer = renderer::gpu::RenderAPI::Type::Null;
		params.sound = sound::SoundAPI::Type::Null;
		params.hasGui = false;
		params.isDummy = true;
	}
	return mkShared<OwlNest>(params, options.smokeTest, options.replay);
}

}// namespace owl
