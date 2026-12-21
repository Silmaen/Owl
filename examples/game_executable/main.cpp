/**
 * @file main.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "GameLayer.h"

#include <app/EntryPoint.h>
#include <core/YamlNode.h>
#include <script/ScriptEngine.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <variant>

namespace {

// The game's own C++ function, given to Lua as `game.greet{name = "..."}`.
auto greet(const std::map<std::string, owl::script::HostValue>& iArgs) -> owl::script::HostResult {
	std::string name{"world"};
	if (const auto found = iArgs.find("name"); found != iArgs.end())
		if (const auto* text = std::get_if<std::string>(&found->second))
			name = *text;
	return {.ok = true, .error = {}, .fields = {{"text", "Hello, " + name + "!"}}};
}

// What the game takes from `runner.yml` (written next to the executable by the export) and from its command line.
struct GameConfig {
	std::string packFile;
	std::string gameName{"Example Game"};
	std::string firstScene{"scenes/main.owl"};
	std::filesystem::path assets;
	uint32_t maxFrames{0};
	bool headless{false};
};

void readRunnerConfig(GameConfig& oConfig) {
	if (!std::filesystem::exists("runner.yml"))
		return;
	try {
		const auto document = owl::core::YamlDocument::fromFile("runner.yml");
		if (const auto config = document->getRoot()["RunnerConfig"]; config) {
			if (const auto node = config["PackFile"]; node)
				oConfig.packFile = node.as<std::string>();
			if (const auto node = config["GameName"]; node)
				oConfig.gameName = node.as<std::string>();
			if (const auto node = config["FirstScene"]; node)
				oConfig.firstScene = node.as<std::string>();
		}
	} catch (const std::exception& iError) {
		std::fputs(iError.what(), stderr);
		std::fputc('\n', stderr);
	}
}

void readArguments(const int iArgc, char** iArgv, GameConfig& oConfig) {
	const std::span args(iArgv, static_cast<size_t>(iArgc));
	for (size_t i = 1; i < args.size(); ++i) {
		const std::string_view arg(args[i]);
		if (arg == "--headless")
			oConfig.headless = true;
		else if (arg == "--expect-quit" && i + 1 < args.size())
			oConfig.maxFrames = static_cast<uint32_t>(std::stoul(args[++i]));
		else if (arg == "--assets" && i + 1 < args.size())
			oConfig.assets = std::filesystem::absolute(args[++i]);
	}
}

class ExampleGame final : public owl::app::Application {
public:
	ExampleGame(const owl::app::AppParams& iParams, const GameConfig& iConfig) : Application(iParams) {
		if (getState() != State::Running)
			return;
		if (!iConfig.assets.empty())
			addAssetDirectory({"Game", iConfig.assets});
		pushLayer(owl::mkShared<example::GameLayer>(iConfig.firstScene, iConfig.maxFrames));
	}

	~ExampleGame() override = default;
};

}// namespace

auto owl::app::createApplication(const int iArgc, char** iArgv) -> shared<Application> {
	GameConfig config;
	readArguments(iArgc, iArgv, config);
	if (iArgc > 0 && iArgv[0] != nullptr)
		if (const auto exeDir = std::filesystem::absolute(iArgv[0]).parent_path(); std::filesystem::exists(exeDir))
			std::filesystem::current_path(exeDir);
	readRunnerConfig(config);
	script::ScriptEngine::registerHostFunction("game.greet", greet);

	AppParams params{.args = iArgv,
					 .name = config.gameName,
					 .argCount = iArgc,
					 .packFile = config.packFile,
					 .gameName = config.gameName,
					 .useConfigFile = false};
	if (config.headless) {
		params.renderer = renderer::gpu::RenderAPI::Type::Null;
		params.sound = sound::SoundAPI::Type::Null;
		params.hasGui = false;
		params.isDummy = true;
	}
	return mkShared<ExampleGame>(params, config);
}
