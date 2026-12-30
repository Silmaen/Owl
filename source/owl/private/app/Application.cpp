/**
 * @file Application.cpp
 * @author Silmaen
 * @date 04/12/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "app/Application.h"

#include "core/Core.h"
#include "core/Environment.h"
#include "core/YamlEmitter.h"
#include "core/utils/StringUtils.h"
#include "core/utils/Utf8.h"
#include "data/assets/AssetSearchPaths.h"
#include "data/assets/pack/PackReader.h"
#include "debug/CrashReporter.h"
#include "event/GamepadEvent.h"
#include "event/KeyEvent.h"
#include "event/MouseEvent.h"
#include "input/Input.h"
#include "platform/UserDirectory.h"
#include "renderer/Renderer.h"
#include "renderer/RendererVoxel.h"
#include "renderer/gpu/RenderDevice.h"
#include "scene/HudLibrary.h"
#include "scene/ScriptedComponents.h"
#include "sound/SoundSystem.h"
#if OWL_WITH_GUI
#include "gui/UiLayer.h"

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wreserved-identifier")
#include <imgui.h>
OWL_DIAG_POP

#endif
#if defined(OWL_PLATFORM_WEB)
#include <emscripten/emscripten.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <tuple>
#include <utility>

#if defined(OWL_PLATFORM_WEB)
// Module.owlFiles ([path, bytes] pairs the page fetched) written one folder at a time; EM_JS declares extern variables.

// clang-format off
OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wmissing-variable-declarations")
EM_JS(void, owlWritePageFiles, (), {
	const files = Module["owlFiles"] || [];
	const made = new Set();
	for (const [path, bytes] of files) {
		let folder = "";
		for (const part of path.split("/").slice(0, -1)) {
			folder += "/" + part;
			if (!made.has(folder)) {
				try {
					FS.mkdir(folder);
				} catch (error) {
				}
				made.add(folder);
			}
		}
		FS.writeFile("/" + path, bytes);
	}
	Module["owlFiles"] = [];
});
OWL_DIAG_POP
// clang-format on

#endif

namespace owl::app {

Application* Application::s_instance = nullptr;

namespace {
std::atomic_bool g_StopRequested{false};

void onStopSignal(const int iSignal) {
	if (g_StopRequested.exchange(true)) {
		// Second signal: the main loop is stuck, fall back to the default (terminating) handler.
		std::signal(iSignal, SIG_DFL);
		std::raise(iSignal);
	}
}

auto requestedWindowPlatform(const window::Platform iConfigured) -> window::Platform {
	const auto envValue = core::getEnv(std::string{window::g_PlatformEnvVar});
	if (envValue.empty() && core::getEnv("OWL_FORCE_X11") == "1") {
		OWL_CORE_WARN("Application: OWL_FORCE_X11 is deprecated, use {}=x11.", window::g_PlatformEnvVar)
		return window::Platform::X11;
	}
	return window::resolvePlatform(iConfigured,
								   envValue.empty() ? std::nullopt : std::optional<std::string_view>{envValue});
}

void installCrashReporting(const std::string& iApplication) {
	const auto reports = platform::getUserDirectory() / "crash_reports";
	debug::installCrashReporter(reports, platform::getUserDirectory() / "logs" / "Owl.log");
	debug::setCrashDetail("application", iApplication);
	if (const auto pending = debug::pendingCrashReports(reports); !pending.empty())
		OWL_CORE_WARN("Application: {} crash report(s) of an earlier run, the last in '{}' ({}).", pending.size(),
					  pending.front().folder.string(), pending.front().reason)
}
}// namespace

Application::Application(AppParams iAppParams)// NOLINT(readability-function-cognitive-complexity)
	: m_initParams{std::move(iAppParams)} {

	OWL_PROFILE_FUNCTION()

	OWL_CORE_ASSERT(!s_instance, "Application already exists!")
	s_instance = this;
	g_StopRequested.store(false);
	if (!m_initParams.isDummy) {
		std::signal(SIGINT, onStopSignal);
		std::signal(SIGTERM, onStopSignal);
	}

	// Look for things on the storages
	{
		m_workingDirectory = absolute(std::filesystem::current_path());

		OWL_CORE_INFO("Application: {} on Owl Engine {}.", m_initParams.name, getVersionFullString())
		OWL_CORE_DEBUG("Application: Working directory '{}'.", m_workingDirectory.string())
		OWL_CORE_INFO("Application: User directory '{}'.", platform::getUserDirectory().string())
		if (!m_initParams.isDummy)
			installCrashReporting(m_initParams.name);

		// load config file if any
		if (!m_initParams.isDummy && m_initParams.useConfigFile) {
			OWL_SCOPE_UNTRACK
			const auto configPath = platform::getUserDirectory() / "config.yml";
			if (exists(configPath))
				m_initParams.loadFromFile(configPath);
			// save config
			m_initParams.saveToFile(configPath);
		}

		if (m_initParams.useDebugging) {
			core::appendEnv("VK_ADD_LAYER_PATH", m_workingDirectory.string());
#ifdef OWL_VULKAN_LAYER_PATH

			core::appendEnv("VK_ADD_LAYER_PATH", OWL_VULKAN_LAYER_PATH);
#endif
		}

		core::Log::setFrameFrequency(m_initParams.frameLogFrequency);
	}
	if (!m_initParams.packFile.empty()) {
		auto packPath = std::filesystem::path(m_initParams.packFile);
		if (packPath.is_relative())
			packPath = m_workingDirectory / packPath;
		// The loaders read the pack entries in memory.
		openPack(packPath);
	}
	// Lowest priority first: a development tree finds the engine and app assets above the working directory.
	{
		if (const auto engineAssets = searchAssets("engine_assets"); engineAssets.has_value())
			addFoundAssetDirectory({.title = "Engine assets", .assetsPath = engineAssets.value()}, AssetOrigin::Engine);
		if (exists(m_workingDirectory / "assets"))
			addFoundAssetDirectory({.title = "working dir assets", .assetsPath = m_workingDirectory / "assets"},
								   AssetOrigin::WorkingDirectory);
		if (!m_initParams.assetsPattern.empty()) {
			if (const auto appAssets = searchAssets(m_initParams.assetsPattern); appAssets.has_value())
				addFoundAssetDirectory({.title = "App assets", .assetsPath = appAssets.value()},
									   AssetOrigin::Application);
		}
		if (m_assetDirectories.empty() && !hasOpenPack())
			OWL_CORE_ERROR("Application: No asset directory found from '{}'.", m_workingDirectory.string())
	}

	// Create the renderer
	{

		mp_engineContext->setRenderer(mkUniq<renderer::Renderer>(m_initParams.renderer));
		// check renderer creation
		if (getRenderer().getDevice().getState() != renderer::gpu::RenderAPI::State::Created) {
			OWL_CORE_ERROR("Application: Cannot create the renderer.")
			m_state = State::Error;
			return;
		}
		// wait for all asynchronous tasks
		m_scheduler.waitEmptyQueue();
	}

	createMainWindow();
	if (!hasUsableWindow()) {
		OWL_CORE_ERROR("Application: No window could be created (no display?).")
		m_state = State::Error;
		return;
	}

	// initialize the renderer context (no shader compilation yet)
	{
		getRenderer().initContext();
		// check renderer initialization
		if (getRenderer().getDevice().getState() != renderer::gpu::RenderAPI::State::Ready && !fallBackRenderer()) {
			OWL_CORE_ERROR("Application: Cannot initialize the renderer.")
			m_state = State::Error;
			return;
		}
		// wait for all asynchronous tasks
		m_scheduler.waitEmptyQueue();

		OWL_CORE_DEBUG("Application: Renderer context ready.")
		debug::setCrashDetail("renderer", magic_enum::enum_name(getRenderer().getDevice().getApi()));
		debug::setCrashDetail("gpu", getRenderer().getDevice().getDeviceName());
	}

	// set up the callbacks
	mp_appWindow->setEventCallback([this]<typename T0>(T0&& ioPh1) -> auto { onEvent(std::forward<T0>(ioPh1)); });

	// create the GUI layer
#if OWL_WITH_GUI
	if (m_initParams.hasGui) {
		mp_imGuiLayer = mkShared<gui::UiLayer>();

		pushOverlay(mp_imGuiLayer);

		// applying the theme.
		if (const auto defaultTheme = m_workingDirectory / "theme.yml"; exists(defaultTheme)) {
			gui::Theme theme;
			theme.loadFromFile(defaultTheme);

			gui::UiLayer::setTheme(theme);
		}
		// wait for all asynchronous tasks
		m_scheduler.waitEmptyQueue();

		OWL_CORE_DEBUG("Application: GUI layer created.")
	}
#else
	if (m_initParams.hasGui)
		OWL_CORE_WARN("Application: ImGui not built in (OWL_MODULE_GUI=OFF), no GUI layer.")
#endif

	{
		const auto requestedSound = m_initParams.isDummy ? sound::SoundAPI::Type::Null : m_initParams.sound;

		const auto openSound = [this](const sound::SoundAPI::Type iType) -> bool {
			auto audio = mkUniq<sound::SoundSystem>(iType);
			if (audio->getApiState() != sound::SoundAPI::State::Created)
				return false;
			audio->init();
			const bool ready = audio->getApiState() == sound::SoundAPI::State::Ready;
			mp_engineContext->setSound(std::move(audio));
			return ready;
		};
		bool soundReady = openSound(requestedSound);
		if (!soundReady && requestedSound != sound::SoundAPI::Type::Null) {
			OWL_CORE_WARN("Application: Sound backend unavailable, falling back to the Null backend (audio disabled).")
			soundReady = openSound(sound::SoundAPI::Type::Null);
		}
		if (!soundReady) {
			OWL_CORE_ERROR("Application: Cannot initialize the sound system.")
			m_state = State::Error;
			return;
		}
		// wait for all asynchronous tasks
		m_scheduler.waitEmptyQueue();

		OWL_CORE_INFO("Application: Sound system ready.")
	}

	// Compile renderer shaders with an ImGui loading screen.
	{
#if OWL_WITH_GUI
		getRenderer().initShaders(
				[this](const uint32_t iCurrent, const uint32_t iTotal, const std::string& iName) -> void {
					OWL_CORE_TRACE("Application: Compiling shader {}/{}, '{}'.", iCurrent + 1, iTotal, iName)
					// Render a loading frame if ImGui is available.
					if (mp_imGuiLayer && mp_appWindow && !m_minimized) {
						auto& device = getRenderer().getDevice();
						device.beginFrame();
						if (device.getState() == renderer::gpu::RenderAPI::State::Ready) {
							mp_imGuiLayer->begin();
							const auto* viewport = ImGui::GetMainViewport();
							ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
							ImGui::SetNextWindowSize(ImVec2(400, 0), ImGuiCond_Always);
							if (ImGui::Begin("##Loading", nullptr,
											 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
													 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
													 ImGuiWindowFlags_AlwaysAutoResize)) {
								ImGui::Text("Loading engine...");
								const auto progress = static_cast<float>(iCurrent) / static_cast<float>(iTotal);
								ImGui::ProgressBar(progress, ImVec2(-1, 0));
								ImGui::Text("Compiling shader: %s", iName.c_str());
							}
							ImGui::End();
							mp_imGuiLayer->end();
						}
						device.endFrame();
						mp_appWindow->onUpdate();
					}
				},
				m_initParams.renderers);
#else
		getRenderer().initShaders(
				[]([[maybe_unused]] const uint32_t iCurrent, [[maybe_unused]] const uint32_t iTotal,
				   [[maybe_unused]] const std::string& iName) -> void {
					OWL_CORE_TRACE("Application: Compiling shader {}/{}, '{}'.", iCurrent + 1, iTotal, iName)
				},
				m_initParams.renderers);
#endif
		m_scheduler.waitEmptyQueue();

		OWL_CORE_INFO("Application: Renderer ready.")
	}

	// update the state here. (required for font initialization)
	m_state = State::Running;
	m_fontLibrary.init(getRenderer().getDevice());
	// wait for all asynchronous tasks
	m_scheduler.waitEmptyQueue();

	setHotReloadEnabled(m_initParams.hotReload);

	OWL_CORE_DEBUG("Application: Creation done.")
}

auto Application::getRenderer() -> renderer::Renderer& { return mp_engineContext->getRenderer(); }

void Application::createMainWindow() {
	mp_appWindow = window::Window::create({
			.winType = m_initParams.isDummy ? window::Type::Null : window::g_NativeType,
			.title = m_initParams.name,
			.iconPath = m_initParams.icon.empty()
								? ""
								: renderer::Renderer::TextureLibrary::find(m_initParams.icon).value_or("").string(),
			.width = m_initParams.width,
			.height = m_initParams.height,
			.platform = requestedWindowPlatform(m_initParams.windowPlatform),
			.appId = m_initParams.appId,
			.installDesktopEntry = m_initParams.installDesktopEntry,
			.device = &getRenderer().getDevice(),
	});
	if (!hasUsableWindow())
		return;

	mp_engineContext->setInput(mkUniq<input::Input>(mp_appWindow->getType(), mp_appWindow->getNativeWindow()));
	if (m_initParams.lowLatencyPresent)
		mp_appWindow->setLowLatencyPresent(true);
	if (!m_initParams.vSync)
		mp_appWindow->setVSync(false);
	setFrameRateLimit(m_initParams.frameRateLimit);

	OWL_CORE_INFO("Application: Window created.")
}

auto Application::hasUsableWindow() const -> bool {
	return mp_appWindow != nullptr &&
		   (mp_appWindow->getType() != window::Type::Glfw || mp_appWindow->getNativeWindow() != nullptr);
}

auto Application::fallBackRenderer() -> bool {
	const auto failed = getRenderer().getDevice().getApi();
	const auto fallback = renderer::gpu::RenderAPI::getFallback(failed);
	if (m_initParams.isDummy || !fallback.has_value())
		return false;
	m_rendererFallbackReason = getRenderer().getDevice().getFailureReason();
	if (!m_rendererFallbackReason.empty())
		OWL_CORE_WARN("Application: {}", m_rendererFallbackReason)
	OWL_CORE_WARN("Application: The {} renderer could not start, falling back to {}.", magic_enum::enum_name(failed),
				  magic_enum::enum_name(*fallback))
	OWL_CORE_WARN("Application: Set 'renderer: {}' in 'config.yml' to skip the attempt.",
				  magic_enum::enum_name(*fallback))
	mp_engineContext->setInput(nullptr);
	// The failed renderer releases its surface through the window still current.
	mp_engineContext->setRenderer(mkUniq<renderer::Renderer>(*fallback));
	// Closed after the new window exists: closing the last window ends GLFW, and a new glfwInit leaks X11 tables.
	auto failedWindow = std::move(mp_appWindow);
	if (getRenderer().getDevice().getState() != renderer::gpu::RenderAPI::State::Created) {
		OWL_CORE_ERROR("Application: The {} fallback renderer could not be created.", magic_enum::enum_name(*fallback))
		return false;
	}
	createMainWindow();
	failedWindow.reset();
	if (!hasUsableWindow()) {
		OWL_CORE_ERROR("Application: The window of the {} fallback renderer could not be created.",
					   magic_enum::enum_name(*fallback))
		return false;
	}
	getRenderer().initContext();
	if (getRenderer().getDevice().getState() != renderer::gpu::RenderAPI::State::Ready) {
		OWL_CORE_ERROR("Application: The {} fallback renderer could not start either.",
					   magic_enum::enum_name(*fallback))
		return false;
	}
	m_rendererFallback = failed;
	return true;
}

void Application::enableDocking() const {
#if OWL_WITH_GUI
	if (mp_imGuiLayer)
		mp_imGuiLayer->enableDocking();
#endif
}

void Application::disableDocking() const {
#if OWL_WITH_GUI
	if (mp_imGuiLayer)
		mp_imGuiLayer->disableDocking();
#endif
}

Application::~Application() {
	OWL_PROFILE_FUNCTION()

	m_hotReload.setEnabled(false);
	m_plugins.unloadAll();
	m_fontLibrary.destroy();
	if (mp_engineContext && getRenderer().getDevice().getState() != renderer::gpu::RenderAPI::State::Error) {
		// Ensure the GPU is idle before tearing anything down.
		if (mp_appWindow && mp_appWindow->getGraphContext() != nullptr)
			mp_appWindow->getGraphContext()->waitIdle();
		// 1. Release layers first — they may own GPU resources (e.g. ImGui Vulkan backend).
		m_layerStack.clear();
		// 2. The context releases its GPU resources, then the renderers, then the device (it owns the renderer).
		mp_engineContext.reset();

		OWL_CORE_DEBUG("Application: Renderer shut down.")
		// 4. Finally tear down the window (destroys GLFW window / terminates GLFW).
		if (mp_appWindow) {
			mp_appWindow->shutdown();
			OWL_CORE_DEBUG("Application: Window shut down.")
		}
		mp_appWindow.reset();
	}
	OWL_CORE_DEBUG("Application: Sound system shut down with the engine context.")
	if (!m_initParams.isDummy) {
		std::signal(SIGINT, SIG_DFL);
		std::signal(SIGTERM, SIG_DFL);
	}
	invalidate();
}

void Application::addFoundAssetDirectory(const AssetDirectory& iDir, const AssetOrigin iOrigin) {
	m_assetOrigins.emplace_back(iDir.assetsPath, iOrigin);
	m_assetDirectories.push_front(iDir);
}

auto Application::getAssetOrigin(const std::filesystem::path& iPath) const -> AssetOrigin {
	const auto found = std::ranges::find(m_assetOrigins, iPath, &std::pair<std::filesystem::path, AssetOrigin>::first);
	return found == m_assetOrigins.end() ? AssetOrigin::Project : found->second;
}

void Application::addAssetDirectory(const AssetDirectory& iDir, const bool iEditable) {
	m_assetDirectories.push_front(iDir);
	std::ignore = m_assetRegistry.addDirectory(iDir.assetsPath, iEditable);
	if (m_hotReload.isEnabled())
		m_hotReload.watchDirectory(iDir.assetsPath);
}

void Application::removeAssetDirectory(const std::filesystem::path& iPath) {
	m_assetDirectories.remove_if([&iPath](const AssetDirectory& iDir) -> bool { return iDir.assetsPath == iPath; });
	m_hotReload.unwatchDirectory(iPath);
	m_assetRegistry.removeDirectory(iPath);
	std::ignore = unloadAssetsFrom(iPath);
}

auto Application::unloadAssetsFrom(const std::filesystem::path& iDirectory) -> size_t {
	OWL_PROFILE_FUNCTION()

	if (iDirectory.empty())
		return 0;
	size_t count = getRenderer().getTextureLibrary().removeIf(
			[&iDirectory](const std::string&, const shared<renderer::gpu::Texture2D>& iTexture) -> bool {
				return iTexture != nullptr && data::assets::isInDirectory(iTexture->getPath(), iDirectory);
			});
	count += mp_engineContext->getSound().getSoundLibrary().removeIf(
			[&iDirectory](const std::string&, const shared<sound::SoundData>& iSound) -> bool {
				return iSound != nullptr && data::assets::isInDirectory(iSound->getFile(), iDirectory);
			});
	count += m_fontLibrary.unloadFontsFrom(iDirectory);
	if (mp_engineContext) {
		mp_engineContext->getHudLibrary().clear();
		mp_engineContext->getVoxelMeshCache().clear();
	}
	OWL_CORE_DEBUG("Application: Unloaded {} asset(s) of '{}'.", count, iDirectory.string())
	return count;
}

void Application::setHotReloadEnabled(const bool iEnabled) {
	m_initParams.hotReload = iEnabled;
	if (iEnabled && hasOpenPack()) {
		OWL_CORE_DEBUG("HotReload: Off, the assets come from a pack.")
		m_hotReload.setEnabled(false);
		return;
	}
	if (iEnabled) {
		for (const auto& [title, assetsPath]: m_assetDirectories) m_hotReload.watchDirectory(assetsPath);
	}
	m_hotReload.setEnabled(iEnabled);
}

void Application::setWindowTitle(const std::string& iTitle) {
	if (mp_appWindow)
		mp_appWindow->setTitle(iTitle);
}

void Application::close() { m_state = State::Stopped; }

void Application::setFrameRateLimit(const uint32_t iFramesPerSecond) {
	m_frameRateLimit = iFramesPerSecond;
	updatePacing();
}

void Application::updatePacing() {
	const bool focused = mp_appWindow == nullptr || mp_appWindow->isFocused();
	const uint32_t rate = core::pacedFrameRate(m_frameRateLimit, m_backgroundFrameRateLimit, focused, m_minimized);
	if (rate == m_pacedRate)
		return;
	m_pacedRate = rate;
	m_framePacer.setRate(rate, core::FramePacer::clock::now());
}

void Application::invalidate() { s_instance = nullptr; }

void Application::run() {
	OWL_PROFILE_FUNCTION()

	OWL_PROFILE_THREAD_NAME("Main")
	while (runFrame()) {}
}

#if defined(OWL_PLATFORM_WEB)
namespace {
// The application the browser runs, released after its last frame.
shared<Application> g_browserApp;

}// namespace

void Application::installPageFiles() { owlWritePageFiles(); }

void Application::runInBrowser(shared<Application> iApp) {
	g_browserApp = std::move(iApp);
	OWL_CORE_DEBUG("Application: Running.")
	emscripten_set_main_loop(
			[]() -> void {
				if (g_browserApp->runFrame())
					return;
				emscripten_cancel_main_loop();
				OWL_CORE_DEBUG("Application: Terminating.")
				const int exitCode = g_browserApp->getExitCode();
				g_browserApp.reset();
				core::Log::invalidate();
				emscripten_force_exit(exitCode);
			},
			0, false);
}
#endif

auto Application::runFrame() -> bool {
	OWL_PROFILE_SCOPE("RunLoop")
	if (m_state != State::Running)
		return false;
	if (g_StopRequested.load()) {
		OWL_CORE_INFO("Application: Stop signal received, closing.")
		close();
		return false;
	}
	using clock = std::chrono::steady_clock;
	const auto elapsedMs = [](const clock::time_point& iFrom, const clock::time_point& iTo) -> double {
		return std::chrono::duration<double, std::milli>(iTo - iFrom).count();
	};
	if (m_idleWait.count() > 0 && m_quietFrames >= idleSettleFrames)
		mp_appWindow->waitEvents(m_idleWait);
	m_idleWait = std::chrono::milliseconds{0};
	m_quietFrames = std::min(m_quietFrames + 1, idleSettleFrames);
	OWL_CORE_FRAME_ADVANCE
	const bool timed = m_frameTimingsEnabled;
	const auto now = [timed]() -> clock::time_point { return timed ? clock::now() : clock::time_point{}; };
	const auto tStart = now();
	auto tBegin = tStart;
	auto tLayers = tStart;
	auto tGui = tStart;
	auto tEnd = tStart;
	const double paceWaitStart = timed ? getRenderer().getDevice().getRenderCounters().paceWaitMs : 0.0;
	m_stepper.update();
	mp_engineContext->getInput().beginFrame();

	// Graphics part.
	if (!m_minimized) {
		getRenderer().getDevice().beginFrame();
		tBegin = now();
		if (getRenderer().getDevice().getState() != renderer::gpu::RenderAPI::State::Ready) {
			m_state = State::Error;
			return false;
		}
		m_hotReload.onFrame();
		{

			OWL_PROFILE_SCOPE("LayerStack onUpdate")
			for (const auto& layer: m_layerStack) layer->onUpdate(m_stepper);
		}
		tLayers = now();
#if OWL_WITH_GUI
		if (mp_imGuiLayer) {
			OWL_PROFILE_SCOPE("LayerStack onImUpdate")
			mp_imGuiLayer->begin();
			for (const auto& layer: m_layerStack) layer->onImGuiRender(m_stepper);
			mp_imGuiLayer->end();
		}
#endif
		tGui = now();

		getRenderer().getDevice().endFrame();
		tEnd = now();
	}

	// sound part
	{

		auto& audio = mp_engineContext->getSound();
		audio.frame(m_stepper);
		if (audio.getApiState() != sound::SoundAPI::State::Ready) {
			m_state = State::Error;
			return false;
		}
	}
	const auto tSound = now();

	mp_appWindow->onUpdate();
	const auto tPresent = now();
	m_scheduler.frame(m_stepper);
	if (timed) {
		const auto tDone = clock::now();
		const double paceWait = getRenderer().getDevice().getRenderCounters().paceWaitMs - paceWaitStart;
		m_lastFrameTimings = {.beginFrameMs = elapsedMs(tStart, tBegin),
							  .layersMs = elapsedMs(tBegin, tLayers),
							  .guiMs = elapsedMs(tLayers, tGui),
							  .endFrameMs = elapsedMs(tGui, tEnd),
							  .soundMs = elapsedMs(tEnd, tSound),
							  .presentMs = elapsedMs(tSound, tPresent),
							  .schedulerMs = elapsedMs(tPresent, tDone),
							  .totalMs = elapsedMs(tStart, tDone),
							  .paceWaitMs = paceWait,
							  .workMs = 0.0};
		m_lastFrameTimings.workMs = std::max(0.0, m_lastFrameTimings.totalMs - m_lastFrameTimings.presentMs -
														  m_lastFrameTimings.paceWaitMs);
	}
	updatePacing();
	m_framePacer.wait();
	OWL_PROFILE_FRAME_MARK()
#if OWL_TRACKER_VERBOSITY >= 3
	if (m_frameCount > 0) {
		if (const auto& memState = debug::TrackerAPI::checkState();
			memState.allocationCalls > memState.deallocationCalls) {
			OWL_CORE_WARN("Memory: Frame leak, {} in {} unreleased chunk(s).",
						  owl::core::utils::sizeToString(memState.allocatedMemory), memState.allocs.size())
			for (const auto& chunk: memState.allocs) { OWL_CORE_DEBUG("Memory: Leaked chunk {}.", chunk.toStr()) }
		}
	}
#endif
	++m_frameCount;
	return m_state == State::Running;
}

void Application::onEvent(event::Event& ioEvent) {
	OWL_PROFILE_FUNCTION()

	m_quietFrames = 0;
	event::EventDispatcher dispatcher(ioEvent);
	dispatcher.dispatch<event::WindowCloseEvent>(
			[this]<typename T0>(T0&& ioPh1) -> bool { return onWindowClosed(std::forward<T0>(ioPh1)); });
	dispatcher.dispatch<event::WindowResizeEvent>(
			[this]<typename T0>(T0&& ioPh1) -> bool { return onWindowResized(std::forward<T0>(ioPh1)); });
	dispatcher.dispatch<event::MouseScrolledEvent>([this](const event::MouseScrolledEvent& iEvent) -> bool {
		mp_engineContext->getInput().addWheel({iEvent.getXOff(), iEvent.getYOff()});
		return false;
	});
	dispatcher.dispatch<event::KeyTypedEvent>([this](const event::KeyTypedEvent& iEvent) -> bool {
		std::string text;
		core::utils::appendUtf8(text, iEvent.getCodePoint());
		mp_engineContext->getInput().addText(text);
		return false;
	});
	dispatcher.dispatch<event::GamepadConnectedEvent>([](const event::GamepadConnectedEvent& iEvent) -> bool {
		OWL_CORE_INFO("Input: Gamepad {} connected ('{}').", iEvent.getPad(), iEvent.getGamepadName())
		return false;
	});
	dispatcher.dispatch<event::GamepadDisconnectedEvent>([](const event::GamepadDisconnectedEvent& iEvent) -> bool {
		OWL_CORE_INFO("Input: Gamepad {} disconnected.", iEvent.getPad())
		return false;
	});

#if !defined(__clang__) or __clang_major__ > 15
	for (const auto& it: std::ranges::reverse_view(m_layerStack)) {
#else
	for (auto it2 = m_layerStack.rbegin(); it2 != m_layerStack.rend(); ++it2) {
		auto it = (*it2);
#endif
		if (ioEvent.handled)
			break;
		it->onEvent(ioEvent);
	}
}

auto Application::onWindowClosed(const event::WindowCloseEvent&) -> bool {
	OWL_PROFILE_FUNCTION()

	close();
	return true;
}

auto Application::onWindowResized(const event::WindowResizeEvent& iEvent) -> bool {
	OWL_PROFILE_FUNCTION()

	if (iEvent.getWidth() == 0 || iEvent.getHeight() == 0) {
		m_minimized = true;
		return false;
	}
	m_minimized = false;
	getRenderer().onWindowResized(iEvent.getWidth(), iEvent.getHeight());
	return false;
}

void Application::pushLayer(shared<app::layer::Layer>&& iLayer) {
	OWL_PROFILE_FUNCTION()

	if (getRenderer().getDevice().getState() == renderer::gpu::RenderAPI::State::Error)
		return;
	m_layerStack.pushLayer(std::move(iLayer));
}

void Application::pushOverlay(shared<app::layer::Layer>&& iOverlay) {
	OWL_PROFILE_FUNCTION()

	if (getRenderer().getDevice().getState() == renderer::gpu::RenderAPI::State::Error)
		return;
	m_layerStack.pushOverlay(std::move(iOverlay));
}

auto Application::searchAssets(const std::string& iPattern) const -> std::optional<std::filesystem::path> {
	OWL_PROFILE_FUNCTION()

	OWL_SCOPE_UNTRACK
	std::filesystem::path parent = m_workingDirectory;
	std::filesystem::path assets = parent / iPattern;
	while (parent != parent.root_path()) {
		if (exists(assets)) {
			return assets;
		}
		parent = parent.parent_path();
		assets = parent / iPattern;
	}
	return std::nullopt;
}

void AppParams::loadFromFile(const std::filesystem::path& iFile) {
	const auto dataDocument = core::YamlDocument::fromFile(iFile);
	const auto data = dataDocument->getRoot();
	if (const auto appConfig = data["AppConfig"]; appConfig) {
		get(appConfig, "width", width);
		get(appConfig, "height", height);
		std::string rendererStr;
		get(appConfig, "renderer", rendererStr);
		if (rendererStr == "null") {
			renderer = renderer::gpu::RenderAPI::Type::Null;
		} else {
			if (const auto dRenderer = magic_enum::enum_cast<renderer::gpu::RenderAPI::Type>(rendererStr);
				dRenderer.has_value())
				renderer = dRenderer.value();
		}
		get(appConfig, "sound", rendererStr);
		if (rendererStr == "null") {
			sound = sound::SoundAPI::Type::Null;
		} else {
			if (const auto dSound = magic_enum::enum_cast<sound::SoundAPI::Type>(rendererStr); dSound.has_value())
				sound = dSound.value();
		}
		get(appConfig, "hasGui", hasGui);
		get(appConfig, "useDebugging", useDebugging);
		get(appConfig, "frameLogFrequency", frameLogFrequency);
		std::string platformStr;
		get(appConfig, "windowPlatform", platformStr);
		if (const auto platform = window::parsePlatform(platformStr); platform.has_value())
			windowPlatform = platform.value();
		else if (!platformStr.empty())
			OWL_CORE_WARN("Application: Unknown window platform '{}', keeping {}.", platformStr,
						  window::platformName(windowPlatform))
		get(appConfig, "installDesktopEntry", installDesktopEntry);
		get(appConfig, "hotReload", hotReload);
		get(appConfig, "lowLatencyPresent", lowLatencyPresent);
		get(appConfig, "frameRateLimit", frameRateLimit);
	}
}

void AppParams::saveToFile(const std::filesystem::path& iFile) const {
	core::YamlEmitter out;
	out << core::yaml::BeginMap;
	out << core::yaml::Key << "AppConfig" << core::yaml::Value << core::yaml::BeginMap;

	out << core::yaml::Key << "width" << core::yaml::Value << width;
	out << core::yaml::Key << "height" << core::yaml::Value << height;
	out << core::yaml::Key << "renderer" << core::yaml::Value << std::string(magic_enum::enum_name(renderer));
	out << core::yaml::Key << "sound" << core::yaml::Value << std::string(magic_enum::enum_name(sound));
	out << core::yaml::Key << "hasGui" << core::yaml::Value << hasGui;
	out << core::yaml::Key << "useDebugging" << core::yaml::Value << useDebugging;
	out << core::yaml::Key << "frameLogFrequency" << core::yaml::Value << frameLogFrequency;
	out << core::yaml::Key << "windowPlatform" << core::yaml::Value
		<< std::string(window::platformName(windowPlatform));
	out << core::yaml::Key << "installDesktopEntry" << core::yaml::Value << installDesktopEntry;
	out << core::yaml::Key << "hotReload" << core::yaml::Value << hotReload;
	out << core::yaml::Key << "lowLatencyPresent" << core::yaml::Value << lowLatencyPresent;
	out << core::yaml::Key << "frameRateLimit" << core::yaml::Value << frameRateLimit;

	out << core::yaml::EndMap;
	out << core::yaml::EndMap;
	std::ofstream fileOut(iFile);
	fileOut << out.str();
	fileOut.close();
}

auto Application::openPack(const std::filesystem::path& iPackFile) -> bool {
	closePack();
	if (const auto opened = m_packReader.tryOpen(iPackFile); !opened) {
		OWL_CORE_ERROR("Pack: Cannot open '{}': {} ({}). Fix: {}.", iPackFile.string(),
					   data::assets::pack::describe(opened.error()), magic_enum::enum_name(opened.error()),
					   data::assets::pack::fixHint(opened.error()))
		return false;
	}
	OWL_CORE_INFO("Pack: Asset pack '{}' opened ({} entries).", iPackFile.string(), m_packReader.getHeader().entryCount)
	if (const auto index = m_packReader.readEntry(std::string{data::assets::pack::g_assetIndexEntry}); index) {
		const auto count = m_assetRegistry.loadIndex(std::string(index->begin(), index->end()));
		OWL_CORE_DEBUG("Pack: {} asset GUID(s) in the index.", count)
	}
	m_hotReload.setEnabled(false);
	return true;
}

void Application::closePack() {
	if (m_packReader.isOpen())
		m_packReader.close();
}

auto Application::hasOpenPack() const -> bool { return m_packReader.isOpen(); }

auto Application::loadFromPack(const std::string& iPath) const -> std::optional<std::vector<uint8_t>> {
	if (auto data = m_extensions.readEntry(iPath); data)
		return data;
	if (!m_packReader.isOpen())
		return std::nullopt;
	return m_packReader.readEntry(iPath);
}

auto Application::packContains(const std::string& iPath) const -> bool {
	if (m_extensions.contains(iPath))
		return true;
	if (!m_packReader.isOpen())
		return false;
	return m_packReader.contains(iPath);
}

auto Application::setExtensionSources(const std::vector<std::filesystem::path>& iSources,
									  const std::unordered_map<std::string, int32_t>& iLoadOrder) -> size_t {
	auto changed = m_extensions.listEntries();
	m_extensions.clear();
	const size_t mounted = iSources.empty() ? 0 : m_extensions.mount(iSources, iLoadOrder);
	std::ignore = syncPlugins();
	const auto entries = m_extensions.listEntries();
	changed.insert(changed.end(), entries.begin(), entries.end());
	std::ranges::sort(changed);
	const auto [first, last] = std::ranges::unique(changed);
	changed.erase(first, last);
	std::ignore = m_hotReload.reloadAssets(changed);
	return mounted;
}

auto Application::syncPlugins() -> size_t {
	std::ignore = scene::ScriptedComponents::sync(m_extensions);
	return m_plugins.sync(m_extensions);
}

auto Application::applyMods() -> size_t {
	if (!m_modManager.isConfigured())
		return 0;
	const size_t mounted = setExtensionSources(m_modManager.getEnabledSources(), m_modManager.getLoadOrder());
	m_modManager.update(m_extensions);
	std::ignore = m_modManager.save();
	return mounted;
}

}// namespace owl::app
