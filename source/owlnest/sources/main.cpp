/**
 * @file main.cpp
 * @author Silmaen
 * @date 24/11/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */
#include <owlgui.h>

#include "EditorLayer.h"
#include "EditorSettings.h"
#include "GamePackager.h"
#include "Project.h"
#include "ProjectTemplate.h"
#include "ProjectUpgrade.h"
#include "RunnerStore.h"
#include "SettingsImport.h"
#include "core/Log.h"
#include "mcp/McpHeadless.h"
#include "packaging/GameArchive.h"
#include <app/EntryPoint.h>
#include <core/Core.h>
#include <core/YamlNode.h>
#include <data/assets/AssetRegistry.h>
#include <data/assets/pack/ExportReport.h>
#include <data/assets/pack/GameExporter.h>
#include <gui/UiLayer.h>
#include <platform/AtomicFile.h>
#include <platform/FileUtils.h>
#include <platform/UserDirectory.h>

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <vector>

namespace owl {

namespace {

// Command line of a headless export: `OwlNest --export <project> <output> [options]`, options in the usage below.
struct ExportCommand {
	// Project folder or `owl_project.yml` file.
	std::filesystem::path project;
	// Parent folder of the exported game.
	std::filesystem::path output;
	// Cook cache folder, empty for the one of the project.
	std::filesystem::path cookCache;
	// Platform of the exported game.
	data::assets::pack::ExportTarget target = data::assets::pack::ExportTarget::Host;
	// Folder of the runner to bundle, empty for the one of the runner store (downloaded when missing).
	std::filesystem::path runner;
	// Game executable shipped in place of the runner, empty for the one of the project.
	std::filesystem::path gameExecutable;
	// Server the missing runner is downloaded from.
	std::string runnerServer{nest::RunnerStore::defaultServer};
	// Whether an Android export also writes the App Bundle for Google Play.
	bool bundle = false;
	// Whether a Linux export also writes its portable archive and its AppImage.
	bool archives = true;
};

// What `OwlNest --help` prints, and a command line that lacks the arguments of `--export`.
constexpr auto g_usage =
		"Usage:\n"
		"  OwlNest [--project <project dir or owl_project.yml>]       open the editor, on a project\n"
		"  OwlNest --export <project dir or owl_project.yml> <output dir> [options]\n"
		"                                                            export a game, headless\n"
		"  OwlNest --upgrade <project dir> [--no-backup]              migrate a project to this Owl version\n"
		"  OwlNest --mcp <project dir> [--scene <file>] [--port <n>] [--token-file <file>]\n"
		"                                                            serve the project to an agent, headless\n"
		"  OwlNest --help                                             print this text\n"
		"\n"
		"Options of --export:\n"
		"  --target <name>           linux-x64, linux-arm64, windows-x64, android or web (default: this computer)\n"
		"  --runner <dir>            folder of the runner to ship (default: the runner store of Owl Nest)\n"
		"  --runner-server <url>     server a missing runner is downloaded from\n"
		"  --game-executable <file>  ship this program in place of the runner (desktop targets)\n"
		"  --cook-cache <dir>        cook cache folder (default: the one of the project)\n"
		"  --no-archives             write the game folder only, without the .tar.gz and the AppImage\n"
		"  --aab                     with --target android, also write the App Bundle\n";

// Whether the command line asks for the usage.
auto wantsHelp(const int iArgc, char** iArgv) -> bool {
	const std::span args(iArgv, static_cast<size_t>(iArgc));
	return std::ranges::any_of(args.subspan(1), [](const char* iArg) -> bool {
		return std::string_view(iArg) == "--help" || std::string_view(iArg) == "-h";
	});
}

// The export target of a `--target` value.
auto parseTarget(const std::string_view iName) -> std::optional<data::assets::pack::ExportTarget> {
	using data::assets::pack::ExportTarget;
	for (const auto target: {ExportTarget::LinuxX64, ExportTarget::LinuxArm64, ExportTarget::WindowsX64,
							 ExportTarget::Android, ExportTarget::Web})
		if (iName == nest::RunnerStore::getTargetName(target))
			return target;
	if (iName == "android")
		return ExportTarget::Android;
	return std::nullopt;
}

auto parseExportCommand(const int iArgc, char** iArgv) -> std::optional<ExportCommand> {
	const std::span args(iArgv, static_cast<size_t>(iArgc));
	for (size_t i = 1; i < args.size(); ++i) {
		if (std::string_view(args[i]) != "--export")
			continue;
		if (i + 2 >= args.size()) {
			std::fputs(g_usage, stderr);
			return ExportCommand{};
		}
		ExportCommand command{.project = std::filesystem::absolute(args[i + 1]),
							  .output = std::filesystem::absolute(args[i + 2]),
							  .cookCache = {},
							  .target = data::assets::pack::ExportTarget::Host,
							  .runner = {},
							  .gameExecutable = {},
							  .runnerServer = std::string{nest::RunnerStore::defaultServer},
							  .bundle = std::ranges::any_of(
									  args, [](const char* iArg) -> bool { return std::string_view(iArg) == "--aab"; }),
							  .archives = std::ranges::none_of(args, [](const char* iArg) -> bool {
								  return std::string_view(iArg) == "--no-archives";
							  })};
		for (size_t j = 1; j + 1 < args.size(); ++j) {
			if (std::string_view(args[j]) == "--cook-cache")
				command.cookCache = std::filesystem::absolute(args[j + 1]);
			if (std::string_view(args[j]) == "--target") {
				if (const auto target = parseTarget(args[j + 1]); target)
					command.target = *target;
				else
					std::fputs("Unknown --target, exporting for this computer.\n", stderr);
			}
			if (std::string_view(args[j]) == "--runner-server")
				command.runnerServer = args[j + 1];
			if (std::string_view(args[j]) == "--game-executable")
				command.gameExecutable = std::filesystem::absolute(args[j + 1]);
			if (std::string_view(args[j]) == "--runner")
				command.runner = std::filesystem::absolute(args[j + 1]);
		}
		return command;
	}
	return std::nullopt;
}

// A headless project upgrade: `OwlNest --upgrade <project dir> [--no-backup]`, backed up unless told not to.
struct UpgradeCommand {
	std::filesystem::path project;
	bool backup = true;
};

auto parseUpgradeCommand(const int iArgc, char** iArgv) -> std::optional<UpgradeCommand> {
	const std::span args(iArgv, static_cast<size_t>(iArgc));
	std::optional<UpgradeCommand> command;
	for (size_t i = 1; i < args.size(); ++i) {
		if (std::string_view(args[i]) == "--upgrade" && i + 1 < args.size())
			command = UpgradeCommand{.project = std::filesystem::absolute(args[i + 1]), .backup = true};
	}
	if (command)
		for (size_t i = 1; i < args.size(); ++i)
			if (std::string_view(args[i]) == "--no-backup")
				command->backup = false;
	return command;
}

// A headless MCP server: `OwlNest --mcp <project dir> [--scene <file>] [--port <n>] [--token-file <file>]`.
auto parseMcpCommand(const int iArgc, char** iArgv) -> std::optional<nest::mcp::McpHeadlessOptions> {
	const std::span args(iArgv, static_cast<size_t>(iArgc));
	std::optional<nest::mcp::McpHeadlessOptions> options;
	for (size_t i = 1; i + 1 < args.size(); ++i)
		if (std::string_view(args[i]) == "--mcp")
			options = nest::mcp::McpHeadlessOptions{.project = std::filesystem::absolute(args[i + 1])};
	if (!options)
		return std::nullopt;
	for (size_t i = 1; i + 1 < args.size(); ++i) {
		const std::string_view arg{args[i]};
		const std::string_view value{args[i + 1]};
		if (arg == "--scene")
			options->scene = std::filesystem::path{value};
		if (arg == "--token-file")
			options->tokenFile = std::filesystem::absolute(value);
		if (uint16_t port = 0; arg == "--port") {
			if (const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), port);
				error != std::errc{} || end != value.data() + value.size() || port == 0)
				return std::nullopt;
			options->port = port;
		}
	}
	return options;
}

// Project to open at start-up: `OwlNest --project <project dir or owl_project.yml>`.
auto parseProjectArgument(const int iArgc, char** iArgv) -> std::optional<std::filesystem::path> {
	const std::span args(iArgv, static_cast<size_t>(iArgc));
	for (size_t i = 1; i + 1 < args.size(); ++i) {
		if (std::string_view(args[i]) == "--project")
			return std::filesystem::absolute(args[i + 1]);
	}
	return std::nullopt;
}

}// namespace

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wweak-vtables")
class OwlNest final : public app::Application {
public:
	OwlNest() = delete;
	explicit OwlNest(const app::AppParams& iParam) : Application(iParam) {
		if (getState() != State::Running)
			return;
		auto editor = mkShared<nest::EditorLayer>();
		if (const auto project = parseProjectArgument(iParam.argCount, iParam.args); project.has_value())
			editor->setStartupProject(*project);
		pushLayer(editor);
	}
};

// Headless Owl Nest: exports a project as a standalone game, then stops.
class OwlNestExport final : public app::Application {
public:
	OwlNestExport() = delete;
	OwlNestExport(const app::AppParams& iParam, const ExportCommand& iCommand, const std::filesystem::path& iRunnerDir)
		: Application(iParam) {
		setExitCode(exportProject(iCommand, iRunnerDir));
		close();
	}

private:
	auto exportProject(const ExportCommand& iCommand, const std::filesystem::path& iRunnerDir) -> int {
		if (getState() != State::Running)
			return 1;
		if (iCommand.project.empty() || iCommand.output.empty())
			return 2;
		auto projectFile = iCommand.project;
		if (is_directory(projectFile))
			projectFile /= "owl_project.yml";
		if (!exists(projectFile)) {
			OWL_ERROR("Export: Project file '{}' not found.", projectFile.string())
			return 1;
		}
		nest::Project project;
		if (!project.loadFromFile(projectFile)) {
			OWL_ERROR("Export: Cannot load project '{}'.", projectFile.string())
			return 1;
		}
		addAssetDirectory({"Project: " + project.name, project.projectDirectory});
		auto gameExecutable =
				iCommand.gameExecutable.empty() ? project.getGameExecutable(iCommand.target) : iCommand.gameExecutable;
		auto runnerDir = iCommand.runner;
		if (runnerDir.empty() && !gameExecutable.empty()) {
			runnerDir = nest::RunnerStore{iRunnerDir, platform::getUserDirectory() / "runners"}.getRunnerDirectory(
					iCommand.target);
		} else if (runnerDir.empty()) {
			nest::RunnerStore runners{iRunnerDir, platform::getUserDirectory() / "runners"};
			if (!runners.isInstalled(iCommand.target)) {
				if (const auto downloaded = runners.download(iCommand.target, iCommand.runnerServer, {}); !downloaded) {
					OWL_ERROR("Export: No {} runner, {}.", nest::RunnerStore::getTargetName(iCommand.target),
							  nest::RunnerStore::getErrorMessage(downloaded.error()))
					return 1;
				}
			}
			runnerDir = runners.getRunnerDirectory(iCommand.target);
		}
		auto settings = project.makeExportSettings(iCommand.output, runnerDir);
		settings.cookCacheDirectory = iCommand.cookCache;
		settings.target = iCommand.target;
		settings.gameExecutable = gameExecutable;
		std::vector<data::assets::pack::AssetReference> assets;
		const auto warnings = data::assets::pack::GameExporter::validate(settings, assets);
		for (const auto& warning: warnings) OWL_WARN("Export: {}.", warning)
		auto result = data::assets::pack::GameExporter::exportGame(settings, assets);
		if (!result) {
			OWL_ERROR("Export: Failed, {}.", data::assets::pack::GameExporter::getErrorMessage(result.error()))
			return 1;
		}
		if (!warnings.empty()) {
			result->addWarnings(warnings);
			std::ignore = result->write();
		}
		std::fputs((result->getSummary() + "\n").c_str(), stdout);
		OWL_INFO("Export: Game written to '{}', report in '{}'.", result->gameDirectory.string(),
				 data::assets::pack::g_exportReportFile)
		if (iCommand.target == data::assets::pack::ExportTarget::Android) {
			const auto apk = nest::GamePackager::writeAndroidApk(project, result->gameDirectory, runnerDir, {});
			if (!apk) {
				OWL_ERROR("Export: No APK, {}.", nest::android::getErrorMessage(apk.error()))
				return 1;
			}
			OWL_INFO("Export: APK written to '{}'.", apk->string())
			if (iCommand.bundle) {
				const auto bundle =
						nest::GamePackager::writeAndroidBundle(project, result->gameDirectory, runnerDir, {});
				if (!bundle) {
					OWL_ERROR("Export: No App Bundle, {}.", nest::android::getErrorMessage(bundle.error()))
					return 1;
				}
				OWL_INFO("Export: App Bundle written to '{}'.", bundle->string())
			}
		}
		if (!iCommand.archives)
			return 0;
		const auto archives = nest::packaging::archiveExportedGame(iCommand.target, result->gameDirectory, runnerDir);
		for (const auto& file: archives.files) OWL_INFO("Export: Distributable file written to '{}'.", file.string())
		for (const auto& warning: archives.warnings) OWL_WARN("Export: {}.", warning)
		return 0;
	}
};

// Headless Owl Nest: a project served to an agent through MCP, until the process is stopped.
class OwlNestMcp final : public app::Application {
public:
	OwlNestMcp() = delete;
	OwlNestMcp(const app::AppParams& iParam, const nest::mcp::McpHeadlessOptions& iOptions) : Application(iParam) {
		if (getState() != State::Running)
			return;
		const auto layer = mkShared<nest::mcp::McpHeadlessLayer>(iOptions);
		layer->getSession().setProjectCreator(&nest::createProject);
		pushLayer(layer);
		if (!layer->getError().empty()) {
			OWL_ERROR("Mcp: {}.", layer->getError())
			setExitCode(1);
			close();
		}
	}
};

// Headless Owl Nest: migrates the documents of a project, gives its assets sidecars and GUID references, then stops.
class OwlNestUpgrade final : public app::Application {
public:
	OwlNestUpgrade() = delete;
	OwlNestUpgrade(const app::AppParams& iParam, const UpgradeCommand& iCommand) : Application(iParam) {
		setExitCode(upgrade(iCommand));
		close();
	}

private:
	auto upgrade(const UpgradeCommand& iCommand) -> int {
		if (getState() != State::Running)
			return 1;
		const auto& project = iCommand.project;
		if (!is_directory(project)) {
			OWL_ERROR("Upgrade: Project folder '{}' not found.", project.string())
			return 1;
		}
		const auto file = project / nest::project_upgrade::g_projectFile;
		std::string recorded;
		try {
			const core::YamlDocument document{platform::fileToString(file), file.string()};
			recorded = document.getRoot()["OwlProject"]["engineVersion"].as<std::string>(std::string{});
		} catch (const std::exception& iEx) {
			OWL_ERROR("Upgrade: Cannot read '{}': {}.", file.string(), iEx.what())
			return 1;
		}
		if (const auto report =
					nest::project_upgrade::apply(nest::project_upgrade::scan(project, recorded), iCommand.backup);
			!report) {
			OWL_ERROR("Upgrade: '{}' not upgraded: {}.", project.string(),
					  nest::project_upgrade::describe(report.error()))
			return 1;
		}
		addAssetDirectory({"Project", project}, true);
		const auto& registry = getAssetRegistry();
		int failed = 0;
		size_t files = 0;
		for (const auto& entry: registry.getEntries()) {
			if (entry.meta.importer != data::assets::Importer::Document)
				continue;
			const auto path = entry.root / entry.path;
			const auto text = platform::fileToString(path);
			const auto rewritten = registry.rewriteReferences(text);
			if (rewritten == text)
				continue;
			if (const auto written = platform::writeFileAtomic(path, rewritten); !written) {
				OWL_ERROR("Upgrade: Cannot write '{}': {}.", path.string(), platform::describe(written.error()))
				++failed;
				continue;
			}
			++files;
		}
		OWL_INFO("Upgrade: {} asset(s) with a GUID, {} document(s) rewritten.", registry.size(), files)
		return failed == 0 ? 0 : 1;
	}
};
OWL_DIAG_POP

auto app::createApplication(int iArgc, char** iArgv) -> shared<Application> {
	if (wantsHelp(iArgc, iArgv)) {
		std::fputs(g_usage, stdout);
		std::exit(0);
	}
	if (const auto project = parseUpgradeCommand(iArgc, iArgv); project) {
		std::filesystem::current_path(platform::getExecutableDirectory());
		return mkShared<OwlNestUpgrade>(
				AppParams{
						.args = iArgv,
						.name = "Owl Nest - Upgrade",
#ifdef OWL_ASSETS_LOCATION
						.assetsPattern = OWL_ASSETS_LOCATION,
#endif
						.argCount = iArgc,
						.renderer = renderer::gpu::RenderAPI::Type::Null,
						.sound = sound::SoundAPI::Type::Null,
						.hasGui = false,
						.isDummy = true,
				},
				*project);
	}
	if (const auto options = parseMcpCommand(iArgc, iArgv); options) {
		std::filesystem::current_path(platform::getExecutableDirectory());
		return mkShared<OwlNestMcp>(
				AppParams{
						.args = iArgv,
						.name = "Owl Nest - MCP",
#ifdef OWL_ASSETS_LOCATION
						.assetsPattern = OWL_ASSETS_LOCATION,
#endif
						.argCount = iArgc,
						.renderer = renderer::gpu::RenderAPI::Type::Null,
						.sound = sound::SoundAPI::Type::Null,
						.hasGui = false,
						.isDummy = true,
				},
				*options);
	}
	if (const auto command = parseExportCommand(iArgc, iArgv); command) {
		// Engine and editor assets are searched from the working directory: start from the executable's.
		const auto exeDir = platform::getExecutableDirectory();
		std::filesystem::current_path(exeDir);
		return mkShared<OwlNestExport>(
				AppParams{
						.args = iArgv,
						.name = "Owl Nest - Export",
#ifdef OWL_ASSETS_LOCATION
						.assetsPattern = OWL_ASSETS_LOCATION,
#endif
						.argCount = iArgc,
						.renderer = renderer::gpu::RenderAPI::Type::Null,
						.sound = sound::SoundAPI::Type::Null,
						.hasGui = false,
						.isDummy = true,
				},
				*command, exeDir);
	}
	nest::settings_import::importLegacyUserDirectory(platform::getExecutableDirectory(), platform::getUserDirectory());
	nest::settings_import::applyPendingImport(platform::getUserDirectory());
	nest::EditorSettings preSettings;
	if (const auto settingsFile = platform::getUserDirectory() / "OwlNest_settings.yml"; exists(settingsFile))
		preSettings.loadFromFile(settingsFile);
	gui::UiLayer::setUiFontSize(static_cast<float>(preSettings.uiFontSize));
	gui::UiLayer::setCodeFontSize(static_cast<float>(preSettings.codeEditorFontSize));
	return mkShared<OwlNest>(AppParams{
			.args = iArgv,
			.name = "Owl Nest " + getVersionString() + " - Owl Engine Editor",
#ifdef OWL_ASSETS_LOCATION
			.assetsPattern = OWL_ASSETS_LOCATION,
#endif
			.icon = "icons/logo_owl_icon.png",
			.argCount = iArgc,
			// Fixed: the title carries the version, and a desktop names its icon after the identifier.
			.appId = "owl-nest-owl-engine-editor",
			.hotReload = true,
	});
}

}// namespace owl
