/**
 * @file RunnerLayer.cpp
 * @author Silmaen
 * @date 21/12/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "RunnerLayer.h"
#include "AppContext.h"
#include "ScenarioWatchdog.h"
#include "core/Log.h"

#include <app/EngineContext.h>
#include <core/YamlEmitter.h>
#include <data/assets/pack/ExtensionManifest.h>
#include <data/assets/pack/ExtensionRegistry.h>
#include <data/localisation/Localisation.h>
#include <debug/LogSink.h>
#include <input/ActionMap.h>
#include <input/Input.h>
#include <input/KeyCodes.h>
#include <input/MouseCode.h>
#include <physics/PhysicCommand.h>
#include <platform/FileWatcher.h>
#include <platform/UserDirectory.h>
#include <renderer/TextureDecoder.h>
#include <renderer/gpu/Framebuffer.h>
#include <renderer/gpu/RenderAPI.h>
#include <scene/Accessibility.h>
#include <scene/LevelTransition.h>
#include <scene/SaveManager.h>
#include <scene/ScenePreload.h>
#include <scene/SceneSerializer.h>
#include <scene/ScreenTransition.h>
#include <scene/Screenshot.h>
#include <scene/ScriptedComponents.h>
#include <scene/SettingsManager.h>
#include <scene/UiInputSystem.h>
#include <scene/component/components.h>
#include <window/Window.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>


namespace owl::nest::runner {

namespace {

// Binds the capture target for the scope of a frame (no-op without one).
struct ScopedCaptureTarget {
	explicit ScopedCaptureTarget(shared<renderer::gpu::Framebuffer> iTarget) : target{std::move(iTarget)} {
		if (target)
			target->bind();
	}

	~ScopedCaptureTarget() {
		if (target)
			target->unbind();
	}

	ScopedCaptureTarget(const ScopedCaptureTarget&) = delete;

	ScopedCaptureTarget(ScopedCaptureTarget&&) = delete;

	auto operator=(const ScopedCaptureTarget&) -> ScopedCaptureTarget& = delete;

	auto operator=(ScopedCaptureTarget&&) -> ScopedCaptureTarget& = delete;

	// Framebuffer bound for the scope.
	shared<renderer::gpu::Framebuffer> target;
};

auto isSubdir(const std::filesystem::path& iFile, const std::filesystem::path& iDir)
		-> std::optional<std::filesystem::path> {
	if (!is_directory(iDir))
		return std::nullopt;
	if (iFile.string().find(iDir.string()) != std::string::npos) {
		return relative(iFile, iDir);
	}
	return std::nullopt;
}

// Framebuffer a capture is drawn into: colour, picking ids and depth of the viewport.
auto makeCaptureTarget(const math::vec2ui& iSize) -> shared<renderer::gpu::Framebuffer> {
	using Format = renderer::gpu::AttachmentSpecification::Format;
	using Tiling = renderer::gpu::AttachmentSpecification::Tiling;
	return renderer::gpu::Framebuffer::create(appRenderer().getDevice(),
											  {.size = iSize,
											   .attachments = {{Format::Surface, Tiling::Optimal},
															   {Format::RedInteger, Tiling::Optimal},
															   {Format::Depth32F, Tiling::Optimal}},
											   .samples = 1,
											   .swapChainTarget = false,
											   .debugName = "capture"});
}

// Reads a capture target back and writes its colour as an opaque PNG; false when the read or the write fails.
auto writeCapturePng(renderer::gpu::Framebuffer& ioTarget, const std::filesystem::path& iPath) -> bool {
	auto pixels = ioTarget.readColorAttachment(0);
	if (pixels.empty()) {
		OWL_ERROR("Capture: Cannot read the target back for '{}'.", iPath.string())
		return false;
	}
	// The window shows colours only: make the capture opaque so it reads the same in any viewer.
	for (size_t i = 3; i < pixels.size(); i += 4) pixels[i] = 255;
	if (!iPath.parent_path().empty())
		std::filesystem::create_directories(iPath.parent_path());
	return renderer::writeImagePng(iPath, ioTarget.getSpecification().size, pixels);
}

void updateCursorCapture(window::CursorCapture& ioCapture, const bool iAllowed, const bool iHidden) {
	auto& window = app::Application::get().getWindow();
	const auto current = window.getCursorMode();
	const auto next = ioCapture.next(current, iAllowed, appInput().isMouseButtonPressed(input::mouse::ButtonLeft),
									 appInput().isKeyPressed(input::key::Escape), iHidden);
	if (next != current)
		window.setCursorMode(next);
}

// Hands the simulation, script, network, HUD and extension settings of the config to the engine.
void applyGameConfig(const RunnerConfig& iConfig) {
	auto& app = app::Application::get();
	app.getEngineContext().setSimulationSettings(iConfig.simulation);
	script::ScriptEngine::setGcSettings(iConfig.scriptGc);
	app.getEngineContext().setNetworkRules(iConfig.network);
	app.getEngineContext().setNetworkGame(iConfig.gameName, network::getVersionNumber(iConfig.version));
	app.getEngineContext().setDefaultHud(iConfig.defaultHud);
	app.getEngineContext().setDefaultHudTheme(iConfig.defaultHudTheme);
	app.getEngineContext().setModScreen(iConfig.modScreen);
	app.getExtensions().setRefusedPermissions(iConfig.refusedModPermissions);
	app.getExtensions().setNativePluginsAllowed(iConfig.allowNativePlugins);
}
}// namespace

void RunnerConfig::loadYaml(const std::filesystem::path& iPath) {
	const auto dataDocument = core::YamlDocument::fromFile(iPath);
	const auto data = dataDocument->getRoot();
	const auto& app = app::Application::get();
	firstScene.clear();
	packFile.clear();
	rendererStack = renderer::RendererStackConfig{};
	network = {};
	if (const auto appConfig = data["RunnerConfig"]; appConfig) {
		get(appConfig, "PackFile", packFile);
		get(appConfig, "ModsDirectory", modsDirectory);
		get(appConfig, "GameName", gameName);
		get(appConfig, "Version", version);
		get(appConfig, "Author", author);
		get(appConfig, "Icon", icon);
		get(appConfig, "GamepadMappings", gamepadMappings);
		get(appConfig, "DefaultHud", defaultHud);
		get(appConfig, "DefaultHudTheme", defaultHudTheme);
		get(appConfig, "ModScreen", modScreen);
		if (const auto refused = appConfig["RefusedModPermissions"]; refused && refused.isSequence())
			refusedModPermissions = data::assets::pack::PermissionSet::fromNames(refused.as<std::vector<std::string>>(),
																				 iPath.string());
		get(appConfig, "AllowNativePlugins", allowNativePlugins);
		get(appConfig, "WindowWidth", windowWidth);
		get(appConfig, "WindowHeight", windowHeight);
		get(appConfig, "Fullscreen", fullscreen);
		get(appConfig, "Resizable", resizable);
		get(appConfig, "TickRate", simulation.tickRate);
		get(appConfig, "MaxTicksPerFrame", simulation.maxTicksPerFrame);
		simulation = simulation.clamped();
		get(appConfig, "GcGoal", scriptGc.goal);
		get(appConfig, "GcStepSize", scriptGc.stepSizeKb);
		scriptGc = scriptGc.clamped();
		get(appConfig, "AutosaveInterval", autosave.intervalSeconds);
		get(appConfig, "AutosaveOnSceneChange", autosave.onSceneChange);
		get(appConfig, "AutosaveSlot", autosave.slot);
		std::string sceneName;
		get(appConfig, "FirstScene", sceneName);
		OWL_CORE_DEBUG("Runner: First scene '{}'.", sceneName)
		// Try to resolve to a filesystem path.
		for (const auto& [title, assetsPath]: app.getAssetDirectories()) {
			OWL_CORE_DEBUG("Runner: Looking for the first scene at '{}'.", (assetsPath / sceneName).string())
			if (exists(assetsPath / sceneName)) {
				firstScene = (assetsPath / sceneName).string();
				break;
			}
		}
		// If not found on disk (e.g. pack-only), keep the raw name for pack lookup.
		if (firstScene.empty())
			firstScene = sceneName;
		if (const auto stack = appConfig["RendererStack"]; stack)
			rendererStack = renderer::RendererStackConfig::fromYaml(stack.emit());
		if (const auto rules = appConfig["Network"]; rules)
			network = network::MatchRules::fromYaml(rules.emit());
	}
}

void RunnerConfig::saveYaml(const std::filesystem::path& iPath) const {
	core::YamlEmitter out;
	out << core::yaml::BeginMap;
	out << core::yaml::Key << "RunnerConfig" << core::yaml::Value << core::yaml::BeginMap;

	const auto& app = app::Application::get();
	for (const auto& [title, assetsPath]: app.getAssetDirectories()) {
		if (const auto dir = isSubdir(firstScene, assetsPath); dir.has_value()) {
			out << core::yaml::Key << "FirstScene" << core::yaml::Value << dir.value().string();
			break;
		}
	}
	if (!packFile.empty())
		out << core::yaml::Key << "PackFile" << core::yaml::Value << packFile;
	if (!modsDirectory.empty())
		out << core::yaml::Key << "ModsDirectory" << core::yaml::Value << modsDirectory;
	if (!gameName.empty())
		out << core::yaml::Key << "GameName" << core::yaml::Value << gameName;
	if (!version.empty())
		out << core::yaml::Key << "Version" << core::yaml::Value << version;
	if (!author.empty())
		out << core::yaml::Key << "Author" << core::yaml::Value << author;
	if (!icon.empty())
		out << core::yaml::Key << "Icon" << core::yaml::Value << icon;
	if (!gamepadMappings.empty())
		out << core::yaml::Key << "GamepadMappings" << core::yaml::Value << gamepadMappings;
	if (!defaultHud.empty())
		out << core::yaml::Key << "DefaultHud" << core::yaml::Value << defaultHud;
	if (!defaultHudTheme.empty())
		out << core::yaml::Key << "DefaultHudTheme" << core::yaml::Value << defaultHudTheme;
	if (!modScreen.empty())
		out << core::yaml::Key << "ModScreen" << core::yaml::Value << modScreen;
	if (!refusedModPermissions.isEmpty())
		out << core::yaml::Key << "RefusedModPermissions" << core::yaml::Value << core::yaml::Flow
			<< refusedModPermissions.getNames();
	if (allowNativePlugins)
		out << core::yaml::Key << "AllowNativePlugins" << core::yaml::Value << true;
	out << core::yaml::Key << "WindowWidth" << core::yaml::Value << windowWidth;
	out << core::yaml::Key << "WindowHeight" << core::yaml::Value << windowHeight;
	out << core::yaml::Key << "Fullscreen" << core::yaml::Value << fullscreen;
	out << core::yaml::Key << "Resizable" << core::yaml::Value << resizable;
	out << core::yaml::Key << "TickRate" << core::yaml::Value << simulation.tickRate;
	out << core::yaml::Key << "MaxTicksPerFrame" << core::yaml::Value << simulation.maxTicksPerFrame;
	out << core::yaml::Key << "GcGoal" << core::yaml::Value << scriptGc.goal;
	out << core::yaml::Key << "GcStepSize" << core::yaml::Value << scriptGc.stepSizeKb;
	if (!rendererStack.isEmpty())
		out << core::yaml::Key << "RendererStack" << core::yaml::Value
			<< core::YamlDocument{rendererStack.toYaml()}.getRoot();
	if (network != network::MatchRules{})
		out << core::yaml::Key << "Network" << core::yaml::Value << core::YamlDocument{network.toYaml()}.getRoot();
	out << core::yaml::EndMap;
	out << core::yaml::EndMap;
	std::ofstream fileOut(iPath);
	fileOut << out.str();
	fileOut.close();
}

void RunnerLayer::mountMods(const std::vector<std::filesystem::path>& iPaths) {
	auto& app = app::Application::get();
	std::vector<std::filesystem::path> packs;
	for (const auto& path: iPaths) {
		std::error_code error;
		if (path.extension() == data::assets::pack::g_extensionPackExtension ||
			std::filesystem::is_regular_file(path / data::assets::pack::g_extensionManifestEntry, error))
			packs.push_back(path);
		else if (!app.getModManager().isConfigured())
			// A folder of packs is the mods folder of the game: the player chooses among its mods.
			app.getModManager().configure(path, {});
		else
			std::ranges::copy(data::assets::pack::ExtensionRegistry::listSources(path), std::back_inserter(packs));
	}
	if (app.getModManager().isConfigured())
		std::ignore = app.applyMods();
	if (!packs.empty())
		std::ignore = app.getExtensions().mount(packs);
	std::ignore = scene::ScriptedComponents::sync(app.getExtensions());
}

RunnerLayer::RunnerLayer(const SmokeTest& iSmokeTest) : Layer("RunnerLayer"), m_smokeTest{iSmokeTest} {
	if (m_smokeTest.timeStepMs > 0.0)
		m_smokeStep.forceUpdate(std::chrono::duration_cast<core::Timestep::duration>(
				std::chrono::duration<double, std::milli>{m_smokeTest.timeStepMs}));
}

RunnerLayer::RunnerLayer(const FrameBenchOptions& iBench)
	: Layer("RunnerLayer"), m_frameBench{mkUniq<FrameBench>(iBench)} {}

RunnerLayer::RunnerLayer(ScenarioTest iScenario)
	: Layer("RunnerLayer"), m_scenario{mkUniq<ScenarioTest>(std::move(iScenario))} {}

void RunnerLayer::onAttach() {
	OWL_PROFILE_FUNCTION()

	m_hotReloadListener = app::Application::get().getHotReload().addListener(
			[this](const std::filesystem::path& iFile) -> void { onAssetFileChanged(iFile); });

	if (m_frameBench) {
		attachFrameBench();
		return;
	}
	if (m_scenario) {
		ScenarioWatchdog::start(m_scenario->getSteps().size());
		for (const auto& assets: m_scenario->getAssets())
			app::Application::get().addAssetDirectory({"Scenario assets", assets});
		mountMods(m_scenario->getMods());
		m_scenario->loadPlugins();
		if (attachSourceScene(m_scenario->getProject(), m_scenario->getScene(), "Scenario"))
			OWL_INFO("Scenario: {} step(s) on '{}'.", m_scenario->getSteps().size(),
					 m_scenario->getScene().filename().string())
		// The Null renderer has no picture: its captures are skipped, so no target is made.
		const bool hasCapture = std::ranges::any_of(
				m_scenario->getSteps(), [](const ScenarioStep& iStep) -> bool { return !iStep.capture.empty(); });
		const bool nullRenderer = appRenderer().getDevice().getApi() == renderer::gpu::RenderAPI::Type::Null;
		if (hasCapture && m_activeScene && !nullRenderer)
			m_captureTarget = makeCaptureTarget(m_viewportSize);
		return;
	}
	// Load the config file
	auto& app = app::Application::get();
	{
		const auto config = app.getWorkingDirectory() / "runner.yml";
		if (!exists(config)) {
			OWL_CORE_ERROR("Runner: Config '{}' not found.", config.string())
			app.setExitCode(1);
			app.close();
			return;
		}
		m_config.loadYaml(config);
	}
	applyGameConfig(m_config);
	app::Application::get().getEngineContext().setAutosaveSettings(m_config.autosave);

	// Initialize settings system.
	if (!m_config.gameName.empty()) {
		app::Application::get().getEngineContext().getSettings().setGameName(m_config.gameName);

		scene::SaveManager::setGameName(m_config.gameName);
	}
	if (!m_config.modsDirectory.empty()) {
		auto modsFolder = std::filesystem::path{m_config.modsDirectory};
		if (modsFolder.is_relative())
			modsFolder = app.getWorkingDirectory() / modsFolder;
		// The choices of the player live beside the settings of the game; a game without a name keeps none.
		app.getModManager().configure(modsFolder,
									  m_config.gameName.empty()
											  ? std::filesystem::path{}
											  : app.getEngineContext().getSettings().getUserDirectory() / "mods.yml");
		std::ignore = app.applyMods();
	}

	// Populate defaults from runner config.
	app::Application::get().getEngineContext().getSettings().setDefault(scene::SettingsManager::KeyResolutionWidth,
																		static_cast<int64_t>(m_config.windowWidth));

	app::Application::get().getEngineContext().getSettings().setDefault(scene::SettingsManager::KeyResolutionHeight,
																		static_cast<int64_t>(m_config.windowHeight));

	app::Application::get().getEngineContext().getSettings().setDefault(scene::SettingsManager::KeyFullscreen,
																		m_config.fullscreen);

	app::Application::get().getEngineContext().getSettings().setDefault(scene::SettingsManager::KeyResizable,
																		m_config.resizable);

	app::Application::get().getEngineContext().getSettings().setDefault(scene::SettingsManager::KeyVolumeMaster, 1.0f);

	app::Application::get().getEngineContext().getSettings().setDefault(scene::SettingsManager::KeyVolumeMusic, 1.0f);

	app::Application::get().getEngineContext().getSettings().setDefault(scene::SettingsManager::KeyVolumeSfx, 1.0f);

	scene::Accessibility::setDefaults(app::Application::get().getEngineContext().getSettings());
	// Load game defaults from assets (game_settings.yml).
	{
		bool loaded = false;
		for (const auto& [title, assetsPath]: app.getAssetDirectories()) {
			if (const auto gameSettingsPath = assetsPath / "game_settings.yml"; exists(gameSettingsPath)) {
				app::Application::get().getEngineContext().getSettings().loadDefaults(gameSettingsPath);
				loaded = true;
				break;
			}
		}
		// Fallback: try loading from pack.
		if (!loaded && app.hasOpenPack()) {
			if (auto data = app.loadFromPack("game_settings.yml"); data) {
				const std::string content(data->begin(), data->end());

				app::Application::get().getEngineContext().getSettings().loadDefaultsFromString(content);
			}
		}
	}

	loadGamepadMappings();
	loadActionMap();
	if (!m_config.gameName.empty())
		app::Application::get().getEngineContext().setUserBindingsFile(platform::getGameDirectory(m_config.gameName) /
																	   input::ActionMap::fileName);
	loadLocalisation();

	// Load user overrides.
	app::Application::get().getEngineContext().getSettings().loadUserSettings();

	// Apply window settings (from settings, with runner config as fallback).
	auto& window = app.getWindow();
	if (!m_config.gameName.empty())
		window.setTitle(m_config.gameName);

	app::Application::get().getEngineContext().getSettings().setWindowOwned(true);
	app::Application::get().getEngineContext().getSettings().applyBuiltins();

	m_viewportSize = window.getSize();
	if (!loadScene(m_config.firstScene)) {
		app.setExitCode(1);
		app.close();
		return;
	}
	if (m_smokeTest.frames > 0)
		initSmokeTest();
}

void RunnerLayer::loadGamepadMappings() const {
	if (m_config.gamepadMappings.empty())
		return;
	const auto& app = app::Application::get();
	for (const auto& [title, assetsPath]: app.getAssetDirectories()) {
		if (const auto file = assetsPath / m_config.gamepadMappings; exists(file)) {
			appInput().loadGamepadMappings(file);
			return;
		}
	}
	if (app.hasOpenPack()) {
		if (const auto data = app.loadFromPack(m_config.gamepadMappings); data) {
			const std::string text(data->begin(), data->end());
			appInput().addGamepadMappings(text);
			return;
		}
	}
	OWL_CORE_WARN("Runner: Gamepad mapping file '{}' not found.", m_config.gamepadMappings)
}

void RunnerLayer::loadActionMap() const {
	auto& app = app::Application::get();
	auto& context = app.getEngineContext();
	for (const auto& [title, assetsPath]: app.getAssetDirectories()) {
		if (exists(assetsPath / input::ActionMap::fileName)) {
			context.loadActionMap(assetsPath);
			return;
		}
	}
	if (app.hasOpenPack()) {
		if (const auto data = app.loadFromPack(std::string{input::ActionMap::fileName}); data) {
			context.loadActionMapFromText(std::string_view{reinterpret_cast<const char*>(data->data()), data->size()});
			return;
		}
	}
	OWL_CORE_DEBUG("Runner: No '{}' found, the built-in actions are used.", input::ActionMap::fileName)
}

void RunnerLayer::loadLocalisation() const {
	auto& app = app::Application::get();
	for (const auto& [title, assetsPath]: app.getAssetDirectories())
		if (exists(assetsPath / data::localisation::Localisation::fileName)) {
			std::ignore = app.getEngineContext().loadLocalisation(assetsPath);
			return;
		}
	if (!app.getEngineContext().loadLocalisation({}))
		OWL_CORE_DEBUG("Runner: No '{}' found, the texts are shown as written.",
					   data::localisation::Localisation::fileName)
}

auto RunnerLayer::loadScene(const std::string& iSceneName) -> bool {
	const auto& app = app::Application::get();
	auto newScene = mkShared<scene::Scene>();
	if (app.hasOpenPack()) {
		std::string packName = iSceneName;
		if (std::filesystem::path(packName).is_absolute()) {
			for (const auto& [title, assetsPath]: app.getAssetDirectories()) {
				if (packName.starts_with(assetsPath.string())) {
					packName = relative(std::filesystem::path(packName), assetsPath).generic_string();
					break;
				}
			}
		}
		if (auto data = app.loadFromPack(packName); data) {
			if (const scene::SceneSerializer sc(newScene); !sc.deserializeFromBuffer(*data, packName)) {
				OWL_CORE_ERROR("Runner: Cannot load scene '{}' from the pack (cause above)."
							   " Fix: correct the scene in Owl Nest and pack the game again.",
							   packName)
				return false;
			}
			m_activeScene = newScene;
			installRenderStack();
			return true;
		}
	}
	if (!std::filesystem::exists(iSceneName)) {
		OWL_CORE_ERROR("Runner: Scene '{}' not found."
					   " Fix: check 'FirstScene' in 'runner.yml', or pack the game again so that the scene is in it.",
					   iSceneName)
		return false;
	}
	if (const scene::SceneSerializer sc(newScene); !sc.deserialize(iSceneName)) {
		OWL_CORE_ERROR("Runner: Cannot load scene '{}' (cause above). Fix: correct the scene in Owl Nest.", iSceneName)
		return false;
	}
	m_activeScene = newScene;
	m_scenePath = iSceneName;
	installRenderStack();
	return true;
}

void RunnerLayer::onAssetFileChanged(const std::filesystem::path& iFile) {
	if (!m_activeScene || m_levelLoader.isLoading())
		return;
	if (iFile.extension() != ".owl") {
		static_cast<void>(m_activeScene->onAssetFileChanged(iFile));
		return;
	}
	if (m_scenePath.empty() || !platform::isSameFile(m_scenePath, iFile))
		return;
	const auto previous = m_activeScene;
	if (!loadScene(m_scenePath.string())) {
		OWL_CORE_WARN("HotReload: Scene '{}' failed to load, the running one is kept.", m_scenePath.string())
		m_activeScene = previous;
		return;
	}
	if (previous->status != scene::Scene::Status::Editing)
		previous->onEndRuntime();
	OWL_CORE_INFO("HotReload: Scene '{}' reloaded.", m_scenePath.string())
}

void RunnerLayer::initSmokeTest() {
	const auto& app = app::Application::get();
	m_smokeScenes = {m_config.firstScene};
	if (app.hasOpenPack()) {
		const auto firstName = std::filesystem::path(m_config.firstScene).filename();
		auto packScenes = app.getPackReader().listEntries(data::assets::pack::AssetType::Scene);
		std::ranges::sort(packScenes);
		for (auto& name: packScenes) {
			if (std::filesystem::path(name).filename() != firstName)
				m_smokeScenes.push_back(std::move(name));
		}
	}
	m_smokeIndex = 0;
	m_smokeFrame = 0;
	if (m_smokeTest.timeStepMs > 0.0)
		OWL_CORE_INFO("Runner: Smoke test of {} scene(s), {} frame(s) each, fixed step of {} ms.", m_smokeScenes.size(),
					  m_smokeTest.frames, m_smokeTest.timeStepMs)
	else
		OWL_CORE_INFO("Runner: Smoke test of {} scene(s), {} frame(s) each.", m_smokeScenes.size(), m_smokeTest.frames)
}

auto RunnerLayer::stepSmokeTest() -> bool {
	if (m_levelLoader.isLoading() || ++m_smokeFrame <= m_smokeTest.frames)
		return false;
	if (m_activeScene && m_activeScene->status != scene::Scene::Status::Editing)
		m_activeScene->onEndRuntime();
	m_smokeFrame = 0;
	while (++m_smokeIndex < m_smokeScenes.size()) {
		OWL_CORE_INFO("Runner: Smoke test playing '{}' ({}/{}).", m_smokeScenes[m_smokeIndex], m_smokeIndex + 1,
					  m_smokeScenes.size())
		if (loadScene(m_smokeScenes[m_smokeIndex]))
			return false;
		++m_smokeFailures;
	}
	auto& app = app::Application::get();
	if (const auto errors = core::Log::getLogBuffer().getErrorCount(); errors > 0 || m_smokeFailures > 0) {
		OWL_CORE_ERROR("Runner: Smoke test failed, {} error log(s), {} scene(s) not loaded.", errors, m_smokeFailures)
		app.setExitCode(1);
	} else {
		OWL_CORE_INFO("Runner: Smoke test passed on {} scene(s).", m_smokeScenes.size())
	}
	m_activeScene.reset();
	app.close();
	return true;
}

auto RunnerLayer::attachSourceScene(const std::filesystem::path& iProject, const std::filesystem::path& iScene,
									const std::string_view iMode) -> bool {
	auto& app = app::Application::get();
	m_config.gameName = std::format("Owl{}", iMode);
	if (!iProject.empty()) {
		app.addAssetDirectory({std::format("{} project", iMode), iProject});
		try {
			const auto projectDocument = core::YamlDocument::fromFile(iProject / "owl_project.yml");
			const auto project = projectDocument->getRoot()["OwlProject"];
			if (project) {
				get(project, "name", m_config.gameName);
				if (const auto stack = project["RendererStack"]; stack)
					m_config.rendererStack = renderer::RendererStackConfig::fromYaml(stack.emit());
				if (const auto rules = project["network"]; rules)
					m_config.network = network::MatchRules::fromYaml(rules.emit());
				get(project, "version", m_config.version);
				if (const auto simulation = project["simulation"]; simulation) {
					get(simulation, "tickRate", m_config.simulation.tickRate);
					get(simulation, "maxTicksPerFrame", m_config.simulation.maxTicksPerFrame);
				}
				if (const auto scripting = project["scripting"]; scripting) {
					get(scripting, "gcGoal", m_config.scriptGc.goal);
					get(scripting, "gcStepSize", m_config.scriptGc.stepSizeKb);
				}
				if (const auto autosave = project["autosave"]; autosave) {
					get(autosave, "interval", m_config.autosave.intervalSeconds);
					get(autosave, "onSceneChange", m_config.autosave.onSceneChange);
					get(autosave, "slot", m_config.autosave.slot);
				}
				get(project, "gamepadMappings", m_config.gamepadMappings);
				get(project, "DefaultHud", m_config.defaultHud);
				get(project, "DefaultHudTheme", m_config.defaultHudTheme);
				get(project, "ModScreen", m_config.modScreen);
				if (const auto refused = project["RefusedModPermissions"]; refused && refused.isSequence())
					m_config.refusedModPermissions = data::assets::pack::PermissionSet::fromNames(
							refused.as<std::vector<std::string>>(), "owl_project.yml");
				get(project, "AllowNativePlugins", m_config.allowNativePlugins);
			}
		} catch (const std::exception& iEx) {
			OWL_WARN("{}: Cannot read '{}/owl_project.yml' ({}).", iMode, iProject.string(), iEx.what())
		}
		if (const auto gameSettings = iProject / "game_settings.yml"; exists(gameSettings))
			app::Application::get().getEngineContext().getSettings().loadDefaults(gameSettings);
		if (!m_config.gamepadMappings.empty())
			appInput().loadGamepadMappings(iProject / m_config.gamepadMappings);
		app::Application::get().getEngineContext().loadActionMap(iProject);
		if (exists(iProject / data::localisation::Localisation::fileName))
			std::ignore = app::Application::get().getEngineContext().loadLocalisation(iProject);
	}
	app::Application::get().getEngineContext().getSettings().setGameName(m_config.gameName);
	applyGameConfig(m_config);
	std::ignore = app.syncPlugins();
	m_viewportSize = app.getWindow().getSize();
	m_activeScene = mkShared<scene::Scene>();
	if (const scene::SceneSerializer sc(m_activeScene); !sc.deserialize(iScene)) {
		OWL_ERROR("{}: Cannot load scene '{}'.", iMode, iScene.string())
		m_activeScene.reset();
		app.setExitCode(2);
		app.close();
		return false;
	}
	installRenderStack();
	return true;
}

void RunnerLayer::attachFrameBench() {
	m_frameBench->onEngineReady();
	const auto& options = m_frameBench->getOptions();
	// Before the scene loads (its textures resolve at load); the project's own directory ends up in front of them.
	for (const auto& assets: options.assets) app::Application::get().addAssetDirectory({"FrameBench assets", assets});
	auto mods = getProjectExtensions(options.project);
	mods.insert(mods.end(), options.mods.begin(), options.mods.end());
	mountMods(mods);
	if (!attachSourceScene(options.project, options.scene, "FrameBench")) {
		m_frameBench.reset();
		return;
	}
	// Captures and frame benches measure the engine, not the player's interface size.
	app::Application::get().getEngineContext().getSettings().set("ui_scale", 1.f);
	if (!options.capture.empty())
		m_captureTarget = makeCaptureTarget(m_viewportSize);
	m_activeScene->setRuntimeTimingsEnabled(true);
	m_frameBench->start();
}

void RunnerLayer::samplePicks() {
	if (!m_frameBench || !m_captureTarget)
		return;
	const auto& picks = m_frameBench->getOptions().picks;
	if (picks.empty())
		return;
	// A pick answers a frame or two late, one request per frame: each pixel is read on a few frames in a row.
	constexpr uint32_t framesPerPick = 4;
	m_pickedIds.resize(picks.size(), -1);
	const size_t index = (m_pickFrame++ / framesPerPick) % picks.size();
	const bool isOpenGl = appRenderer().getDevice().getApi() == renderer::gpu::RenderAPI::Type::OpenGL;
	const auto height = static_cast<int>(m_captureTarget->getSpecification().size.y());
	const auto x = static_cast<int>(picks[index].x());
	const auto y = static_cast<int>(picks[index].y());
	const int picked = m_captureTarget->readPixel(1, x, isOpenGl ? height - 1 - y : y);
	if (m_pickFrame % framesPerPick == 0)
		m_pickedIds[index] = picked;
}

auto RunnerLayer::writeCapture() const -> bool {
	const auto& path = m_frameBench->getOptions().capture;
	if (!m_captureTarget) {
		OWL_ERROR("FrameBench: No capture target for '{}'.", path.string())
		return false;
	}
	const auto& picks = m_frameBench->getOptions().picks;
	for (size_t index = 0; index < picks.size() && index < m_pickedIds.size(); ++index) {
		const auto handle = static_cast<entt::entity>(m_pickedIds[index]);
		const bool found = m_pickedIds[index] >= 0 && m_activeScene && m_activeScene->isValid(handle);
		OWL_INFO("FrameBench: Pick {},{} -> {}.", picks[index].x(), picks[index].y(),
				 found ? scene::Entity{handle, m_activeScene.get()}.getName() : std::string{"none"})
	}
	if (!writeCapturePng(*m_captureTarget, path))
		return false;
	OWL_INFO("FrameBench: Capture written to '{}'.", path.string())
	return true;
}

auto RunnerLayer::captureScenarioFrame(const std::filesystem::path& iFile) const -> std::string {
	if (appRenderer().getDevice().getApi() == renderer::gpu::RenderAPI::Type::Null) {
		OWL_INFO("Scenario: Null renderer, no picture: capture '{}' skipped.", iFile.string())
		return "";
	}
	if (!m_captureTarget)
		return std::format("no capture target for '{}'", iFile.string());
	if (!writeCapturePng(*m_captureTarget, iFile))
		return std::format("cannot write the capture '{}'", iFile.string());
	OWL_INFO("Scenario: Capture written to '{}'.", iFile.string())
	return "";
}

void RunnerLayer::finishFrameBench(const bool iInterrupted) {
	if (!m_frameBench || m_frameBench->isFinished())
		return;
	auto& app = app::Application::get();
	app.setExitCode(m_frameBench->finish(iInterrupted));
	app.close();
}

auto RunnerLayer::stepScenario() -> bool {
	if (!m_scenario || !m_activeScene)
		return true;
	if (auto* watchdog = ScenarioWatchdog::get(); watchdog != nullptr)
		watchdog->onFrame(m_scenario->getStepIndex());
	// Frames count, not seconds: finish the async work (scene transitions, texture decodes) before each one.
	app::Application::get().getTaskScheduler().waitEmptyQueue();
	const ScenarioTest::CaptureSink capture = [this](const std::filesystem::path& iFile) -> std::string {
		return captureScenarioFrame(iFile);
	};
	if (!m_scenario->beginFrame(m_activeScene, capture))
		return true;
	auto& app = app::Application::get();
	const auto errors = core::Log::getLogBuffer().getErrorCount();
	if (m_scenario->getFailureCount() > 0 || errors > 0) {
		OWL_ERROR("Scenario: Failed, {}/{} expectation(s) failed, {} error log(s).", m_scenario->getFailureCount(),
				  m_scenario->getCheckCount(), errors)
		app.setExitCode(1);
	} else {
		OWL_INFO("Scenario: Passed, {} expectation(s).", m_scenario->getCheckCount())
	}
	saveRecording();
	if (m_activeScene->status != scene::Scene::Status::Editing)
		m_activeScene->onEndRuntime();
	m_scenario.reset();
	m_activeScene.reset();
	if (auto* watchdog = ScenarioWatchdog::get(); watchdog != nullptr)
		watchdog->onShutdown(app.getExitCode());
	app.close();
	return false;
}

auto RunnerLayer::stepFrameBench() -> bool {
	if (!m_frameBench)
		return true;
	if (m_replayArmed && m_activeScene && m_replayScene.lock() == m_activeScene)
		m_replayTicks = m_activeScene->getReplayProgress().frame;
	m_frameBench->onFrameStart(isReplayOver(), m_replayTicks);
	if (m_frameBench->isDone()) {
		const bool captured = m_frameBench->getOptions().capture.empty() || writeCapture();
		finishFrameBench(/*iInterrupted=*/false);
		if (!captured)
			app::Application::get().setExitCode(6);
		return false;
	}
	if (m_activeScene)
		m_activeScene->setRuntimeTimingsEnabled(true);
	// A capture must not depend on how fast the async texture decodes run: finish them before every frame.
	if (m_captureTarget)
		app::Application::get().getTaskScheduler().waitEmptyQueue();
	return true;
}

void RunnerLayer::updateSceneRuntime(const core::Timestep& iTimeStep) {
	if (!m_frameBench && !m_scenario)
		updateCursorCapture(m_cursorCapture, m_activeScene->wantsCursorCapture(), m_activeScene->wantsCursorHidden());
	m_activeScene->onUpdateRuntime(iTimeStep);
	if (m_frameBench)
		m_frameBench->onSceneUpdated(m_activeScene->getLastRuntimeTimings(),
									 m_activeScene->getLastScriptCallbackTimes());
	else if (!m_scenario && m_activeScene->getActions().isJustPressed(scene::g_screenshotAction))
		std::ignore =
				scene::captureScreenshot(*m_activeScene, m_viewportSize,
										 scene::nextScreenshotPath(scene::getScreenshotDirectory(m_config.gameName),
																   std::chrono::system_clock::now()));
}

void RunnerLayer::installRenderStack() {
	if (!m_activeScene)
		return;
	const auto makeStack =
			[stack = m_config.rendererStack](const renderer::EnabledRenderersConfig& iScene) -> renderer::RenderStack {
		return app::Application::get().getExtensions().buildRenderStack(stack, iScene);
	};
	appRenderer().setRenderStack(makeStack(m_activeScene->getEnabledRenderers()));
	app::Application::get().getEngineContext().getScenePreload().setWarmUp(makeStack);
}

auto RunnerLayer::setReplayOptions(const ReplayOptions& iOptions) -> bool {
	m_recordFile = iOptions.record;
	if (iOptions.replay.empty())
		return true;
	auto replay = scene::Replay::loadFile(iOptions.replay);
	if (!replay) {
		OWL_ERROR("Runner: Cannot replay {}.", replay.error())
		return false;
	}
	mp_replay = mkShared<const scene::Replay>(std::move(*replay));
	return true;
}

void RunnerLayer::armReplay() {
	if (m_replayArmed)
		return;
	m_replayArmed = true;
	if (m_scenario && m_scenario->getReplay())
		mp_replay = m_scenario->getReplay();
	if (mp_replay) {
		m_replayScene = m_activeScene;
		std::ignore = m_activeScene->setPlaybackReplay(mp_replay);
		OWL_INFO("Runner: Replaying {} frames ({:.1f} s) of '{}'.", mp_replay->frames.size(), mp_replay->getSeconds(),
				 mp_replay->scene)
	}
	if (!m_recordFile.empty())
		std::ignore = m_activeScene->setRecordingReplay(true);
}

auto RunnerLayer::isReplayOver() const -> bool {
	if (!mp_replay || !m_replayArmed)
		return false;
	if (!m_activeScene || m_replayScene.lock() != m_activeScene)
		return true;
	return m_activeScene->getReplayProgress().finished;
}

void RunnerLayer::saveRecording() {
	if (m_recordFile.empty() || !m_activeScene)
		return;
	const auto file = std::exchange(m_recordFile, {});
	auto replay = m_activeScene->takeRecordedReplay();
	if (!replay)
		return;
	replay->scene = m_scenario ? relative(m_scenario->getScene(), m_scenario->getProject()).generic_string()
							   : m_scenePath.generic_string();
	if (replay->saveFile(file))
		OWL_INFO("Runner: Session of {} frames recorded to {}.", replay->frames.size(), file.string())
}

void RunnerLayer::onDetach() {
	OWL_PROFILE_FUNCTION()

	app::Application::get().getHotReload().removeListener(m_hotReloadListener);
	finishFrameBench(/*iInterrupted=*/true);
	saveRecording();
	// The writes under way end before the game does.
	scene::SaveManager::waitAllWrites();
	m_captureTarget.reset();
	// unload the active scene.
	m_activeScene.reset();

	OWL_DEBUG("Runner: Active scene released.")
}

void RunnerLayer::applyPendingTeleport() {
	if (!m_pendingTeleportVelocity)
		return;
	m_pendingTeleportVelocity = false;
	scene::LevelTransition::placeArrival(*m_activeScene, m_teleportTargetName, m_teleportVelocity);
}

void RunnerLayer::onUpdate(const core::Timestep& iTimeStep) {
	OWL_PROFILE_FUNCTION()

	if (!stepFrameBench() || !stepScenario())
		return;
	if (m_smokeTest.frames > 0 && m_activeScene != nullptr && stepSmokeTest())
		return;
	const auto fixedStep = [this, &iTimeStep]() -> const core::Timestep& {
		if (m_frameBench)
			return m_frameBench->getTimeStep();
		if (m_smokeTest.frames > 0 && m_smokeTest.timeStepMs > 0.0)
			return m_smokeStep;
		return m_scenario ? m_scenario->getTimeStep() : iTimeStep;
	};
	const core::Timestep& timeStep = fixedStep();
	const ScopedCaptureTarget captureScope{m_captureTarget};
	if (m_activeScene != nullptr)
		updateActiveScene(timeStep);
	else
		// check for finish.
		app::Application::get().close();
}

void RunnerLayer::updateActiveScene(const core::Timestep& iTimeStep) {
	OWL_PROFILE_SCOPE("Render Preparation")
	appRenderer().getDevice().setClearColor({0.1f, 0.1f, 0.1f, 1});

	appRenderer().getDevice().clear();
	if (m_captureTarget && m_frameBench && !m_frameBench->getOptions().picks.empty())
		m_captureTarget->clearAttachment(1, -1);
	m_activeScene->onViewportResize(m_viewportSize);
	if (m_activeScene->status == scene::Scene::Status::Editing) {
		armReplay();
		m_activeScene->onStartRuntime();
		applyPendingTeleport();
		return;
	}
	if (m_activeScene->isSuspended()) {
		m_activeScene->onResumeRuntime();
		applyPendingTeleport();
	}
	updateStartedScene(iTimeStep);
}

void RunnerLayer::updateStartedScene(const core::Timestep& iTimeStep) {
	auto& transition = app::Application::get().getEngineContext().getScreenTransition();
	// The next level is drawn off screen once the frame of the current one is.
	const auto warmUp = [this]() -> void {
		app::Application::get().getEngineContext().getScenePreload().stepWarmUp(appRenderer(), m_viewportSize);
	};
	if (!m_levelLoader.isLoading()) {
		updateGameFrame(iTimeStep);
		warmUp();
		m_loadingScreen.update(transition, iTimeStep, m_viewportSize);
		return;
	}
	transition.update(iTimeStep.getSeconds());
	m_loadingScreen.update(transition, iTimeStep, m_viewportSize);
	transition.render(appRenderer(), static_cast<float>(m_viewportSize.x()), static_cast<float>(m_viewportSize.y()));
	warmUp();
	handleTeleportRequest();
}

void RunnerLayer::updateGameFrame(const core::Timestep& iTimeStep) {
	// The HUD and the window mouse are both Y-down pixels from the top left.
	scene::UiInputSystem::update(m_activeScene.get(), m_viewportSize, appInput().getMousePos(),
								 appInput().isMouseButtonPressed(input::mouse::ButtonLeft), iTimeStep.getSeconds(),
								 appInput().readState().wheel);
	updateSceneRuntime(iTimeStep);
	samplePicks();
	// Handle quit request from Lua (scene.quit()).
	if (m_activeScene->quitRequested) {
		saveRecording();
		m_activeScene->onEndRuntime();
		if (m_smokeTest.frames > 0) {
			m_activeScene->quitRequested = false;
			m_smokeFrame = m_smokeTest.frames;
			return;
		}
		app::Application::get().close();
		return;
	}
	if (auto& transition = app::Application::get().getEngineContext().getScreenTransition();
		const auto pending = transition.pendingLoadPath()) {
		m_activeScene->teleportRequest.pending = true;
		m_activeScene->teleportRequest.levelName = *pending;
		m_activeScene->teleportRequest.targetName.clear();
		m_activeScene->teleportRequest.initialVelocity = {0.f, 0.f};
		m_activeScene->teleportRequest.rotationDelta = 0.f;
		m_activeScene->teleportRequest.keepCurrent = transition.isKeepingScene();
	}
	handleTeleportRequest();
	if (const auto& autosave = app::Application::get().getEngineContext().getAutosaveSettings();
		m_activeScene && !m_activeScene->saveLoadRequest.pending &&
		m_autosaver.onFrame(autosave, static_cast<double>(iTimeStep.getSeconds()), m_activeScene.get()))
		m_activeScene->saveLoadRequest = {.pending = true, .isLoad = false, .slot = autosave.slot, .async = true};
	if (m_activeScene && m_activeScene->saveLoadRequest.pending) {
		const auto slr = m_activeScene->saveLoadRequest;
		m_activeScene->saveLoadRequest.pending = false;
		if (!slr.isLoad && slr.async)
			std::ignore = scene::SaveManager::saveAsync(slr.slot, m_activeScene, "",
														&app::Application::get().getTaskScheduler());
		else if (!slr.isLoad)
			std::ignore = scene::SaveManager::save(slr.slot, m_activeScene, "");
		else if (auto loaded = scene::LevelTransition::loadSavedGame(slr.slot, *m_activeScene, m_viewportSize))
			m_activeScene = std::move(loaded);
	}
}

void RunnerLayer::handleTeleportRequest() {
	auto& transition = app::Application::get().getEngineContext().getScreenTransition();
	if (!m_levelLoader.isLoading() && !m_levelLoader.start(*m_activeScene, m_scenePath.generic_string()))
		return;
	transition.setLoadPending(true);
	if (auto result = m_levelLoader.poll(*m_activeScene); result) {
		transition.setLoadPending(false);
		finishTransition(*result);
	}
}

void RunnerLayer::finishTransition(const scene::LevelLoader::Result& iResult) {
	if (!iResult.scene)
		return;
	// The old level stops only once the new one loaded, so a failed teleport resumes the current level.
	saveRecording();
	scene::LevelLoader::leave(m_activeScene, iResult);
	iResult.scene->onViewportResize(m_viewportSize);

	m_pendingTeleportVelocity = true;
	m_teleportVelocity = iResult.velocity;
	m_teleportTargetName = iResult.targetName;

	m_activeScene = iResult.scene;
	m_scenePath = std::filesystem::path(iResult.sourceName);

	installRenderStack();

	{
		size_t pending = 0;
		const auto countOne = [&pending](const auto& iTex) -> void {
			if (iTex && iTex->getLoadState() == renderer::gpu::LoadState::Pending)
				++pending;
		};
		m_activeScene->view<scene::component::SpriteRenderer>().each(
				[&](const auto&, const scene::component::SpriteRenderer& iSr) -> void { countOne(iSr.texture); });
		m_activeScene->view<scene::component::AnimatedSpriteRenderer>().each(
				[&](const auto&, const scene::component::AnimatedSpriteRenderer& iAr) -> void {
					countOne(iAr.texture);
				});
		m_activeScene->view<scene::component::BackgroundTexture>().each(
				[&](const auto&, const scene::component::BackgroundTexture& iBt) -> void { countOne(iBt.texture); });
		m_activeScene->view<scene::component::UiImage>().each(
				[&](const auto&, const scene::component::UiImage& iUi) -> void { countOne(iUi.texture); });
		OWL_CORE_DEBUG("LevelTransition: Finished, {} texture(s) still decoding on workers.", pending)
	}
}

void RunnerLayer::onEvent(event::Event& ioEvent) {
	event::EventDispatcher dispatcher(ioEvent);
	dispatcher.dispatch<event::KeyPressedEvent>(
			[]<typename T0>(T0&& ioPh1) -> bool { return onKeyPressed(std::forward<T0>(ioPh1)); });
	dispatcher.dispatch<event::MouseButtonPressedEvent>(
			[]<typename T0>(T0&& ioPh1) -> bool { return onMouseButtonPressed(std::forward<T0>(ioPh1)); });
}

void RunnerLayer::onImGuiRender(const core::Timestep&) {
	OWL_PROFILE_FUNCTION()

	//=============================================================
	m_viewportSize = app::Application::get().getWindow().getSize();
	//=============================================================
}

auto RunnerLayer::onKeyPressed(const event::KeyPressedEvent& ioEvent) -> bool {
	// Shortcuts
	if (static_cast<int>(ioEvent.getRepeatCount()) > 0)
		return false;
	return false;
}

auto RunnerLayer::onMouseButtonPressed([[maybe_unused]] const event::MouseButtonPressedEvent& ioEvent) -> bool {
	// noting yet
	return false;
}

}// namespace owl::nest::runner
