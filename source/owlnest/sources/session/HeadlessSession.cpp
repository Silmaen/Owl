/**
 * @file HeadlessSession.cpp
 * @author Silmaen
 * @date 14/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "HeadlessSession.h"
#include "../commands/HudCommands.h"
#include "AppContext.h"
#include "core/Log.h"

#include <app/Application.h>
#include <app/EngineContext.h>
#include <data/assets/AssetMeta.h>
#include <data/assets/AssetRegistry.h>
#include <input/ActionMap.h>
#include <input/Input.h>
#include <platform/AtomicFile.h>
#include <platform/FileUtils.h>
#include <renderer/Renderer.h>
#include <renderer/gpu/RenderDevice.h>
#include <scene/SceneSerializer.h>
#include <window/Window.h>

#include <core/YamlEmitter.h>
#include <core/YamlNode.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <format>
#include <optional>
#include <string>
#include <system_error>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace owl::nest::session {

namespace {

auto failure(const SessionError iError, std::string iMessage) -> unexpected<SessionFailure> {
	OWL_WARN("HeadlessSession: Failed, {}.", iMessage)
	return unexpected<SessionFailure>{SessionFailure{.error = iError, .message = std::move(iMessage)}};
}

}// namespace

auto findProjectDirectory(const std::filesystem::path& iScene) -> std::filesystem::path {
	for (auto dir = iScene.parent_path(); !dir.empty(); dir = dir.parent_path()) {
		if (exists(dir / "owl_project.yml"))
			return dir;
		if (dir == dir.root_path())
			break;
	}
	return {};
}

HeadlessSession::HeadlessSession(const math::vec2ui iSize)
	: m_size{iSize.surface() > 0 ? iSize : defaultSize},
	  m_previousSimulation{app::Application::instanced()
								   ? app::Application::get().getEngineContext().getSimulationSettings()
								   : scene::SimulationSettings{}},
	  m_previousActions{app::Application::instanced() ? app::Application::get().getEngineContext().getActionMap()
													  : input::ActionMap::getDefault()} {
	m_registry.setJournal(&getJournal());
	m_plugins.setContextProvider([this]() -> commands::CommandContext { return makeCommandContext(); });
	// Without a window the GLFW input has nothing to poll: the Null input also takes the injected keys.
	if (app::Application::instanced() && app::Application::get().getWindow().getType() == window::Type::Null)
		app::Application::get().getEngineContext().setInput(mkUniq<input::Input>());
}

HeadlessSession::~HeadlessSession() {
	m_plugins.unload();
	if (m_playing && m_activeScene)
		m_activeScene->onEndRuntime();
	appInput().resetInjection();
	m_activeScene.reset();
	m_editScene.reset();
	m_target.reset();
	if (!app::Application::instanced())
		return;
	appRenderer().setRenderStack(renderer::RenderStack{});
	auto& app = app::Application::get();
	if (!m_project.empty())
		app.removeAssetDirectory(m_project);
	app.getEngineContext().setSimulationSettings(m_previousSimulation);
	app.getEngineContext().setActionMap(*m_previousActions);
}

auto HeadlessSession::loadPlugins() -> size_t {
	if (!app::Application::instanced())
		return 0;
	return m_plugins.load(app::Application::get().getExtensions());
}

void HeadlessSession::newScene(const scene::DocumentKind iKind) {
	if (m_playing)
		std::ignore = stopPlay();
	m_editScene = mkShared<scene::Scene>();
	if (iKind == scene::DocumentKind::Hud)
		commands::makeHudScene(*m_editScene);
	m_activeScene = m_editScene;
	m_scenePath.clear();
	m_undo.clear();
	m_undo.markSaved();
	installRenderStack();
}

auto HeadlessSession::loadScene(const std::filesystem::path& iPath) -> expected<void, SessionFailure> {
	const auto path = std::filesystem::weakly_canonical(std::filesystem::absolute(iPath));
	if (!exists(path))
		return failure(SessionError::LoadFailed, std::format("scene {} not found", path.string()));
	if (const auto project = findProjectDirectory(path); project != m_project) {
		auto& app = app::Application::get();
		if (!m_project.empty())
			app.removeAssetDirectory(m_project);
		m_project = project;
		if (!m_project.empty())
			app.addAssetDirectory({.title = "Session project", .assetsPath = m_project}, true);
	}
	const auto loaded = mkShared<scene::Scene>();
	if (const scene::SceneSerializer serializer{loaded, scene::documentKindOf(path)}; !serializer.deserialize(path))
		return failure(SessionError::LoadFailed, std::format("cannot load scene {}", path.string()));
	if (m_playing)
		std::ignore = stopPlay();
	m_editScene = loaded;
	m_activeScene = loaded;
	m_scenePath = path;
	m_documents.setProjectDirectory(m_project);
	m_undo.clear();
	m_undo.markSaved();
	loadProjectSettings();
	installRenderStack();
	return {};
}

void HeadlessSession::loadProjectSettings() {
	m_rendererStack = renderer::RendererStackConfig{};
	scene::SimulationSettings simulation = m_previousSimulation;
	if (!m_project.empty()) {
		try {
			const auto projectDocument = core::YamlDocument::fromFile(m_project / "owl_project.yml");
			if (const auto project = projectDocument->getRoot()["OwlProject"]; project) {
				if (const auto stack = project["RendererStack"]; stack)
					m_rendererStack = renderer::RendererStackConfig::fromYaml(stack.emit());
				if (const auto settings = project["simulation"]; settings) {
					if (const auto rate = settings["tickRate"]; rate)
						simulation.tickRate = rate.as<float>();
					if (const auto ticks = settings["maxTicksPerFrame"]; ticks)
						simulation.maxTicksPerFrame = ticks.as<uint32_t>();
				}
			}
		} catch (const std::exception& iEx) {
			OWL_WARN("HeadlessSession: Cannot read '{}/owl_project.yml' ({}).", m_project.string(), iEx.what())
		}
	}
	app::Application::get().getEngineContext().setSimulationSettings(simulation);
	std::ignore = app::Application::get().getEngineContext().loadActionMap(m_project);
}

void HeadlessSession::installRenderStack() const {
	if (!m_activeScene)
		return;
	appRenderer().setRenderStack(app::Application::get().getExtensions().buildRenderStack(
			m_rendererStack, m_activeScene->getEnabledRenderers()));
}

void HeadlessSession::saveProjectStack() const {
	if (m_project.empty())
		return;
	const auto file = m_project / "owl_project.yml";
	try {
		core::YamlDocument document{platform::fileToString(file), file.string()};
		const auto project = document.getEditableRoot()["OwlProject"];
		if (!project.isMap()) {
			OWL_WARN("HeadlessSession: '{}' has no OwlProject map, the stack is not saved.", file.string())
			return;
		}
		project.getOrAdd("RendererStack").assign(core::YamlDocument{m_rendererStack.toYaml()}.getRoot());
		if (const auto written = platform::writeFileAtomic(file, document.emit()); !written)
			OWL_WARN("HeadlessSession: Cannot write '{}': {}.", file.string(), platform::describe(written.error()))
	} catch (const std::exception& iEx) {
		OWL_WARN("HeadlessSession: Cannot save the stack to '{}' ({}).", file.string(), iEx.what())
	}
}

auto HeadlessSession::getSessionUndo() -> SceneUndoManager* { return m_editScene ? &m_undo : nullptr; }

void HeadlessSession::onCommandDone(const commands::CommandResult& iResult) {
	const auto found = iResult.data.find("path");
	const auto* text = found != iResult.data.end() ? std::get_if<std::string>(&found->second) : nullptr;
	if (text == nullptr || text->empty() || !app::Application::instanced())
		return;
	std::filesystem::path file{*text};
	if (file.is_relative())
		file = getSessionProjectDirectory() / file;
	std::error_code error;
	if (file.extension() == data::assets::g_MetaExtension || !std::filesystem::is_regular_file(file, error) ||
		std::filesystem::exists(data::assets::metaPathOf(file), error))
		return;
	std::ignore = app::Application::get().getAssetRegistry().registerFile(file);
}

auto HeadlessSession::makeCommandContext() -> commands::CommandContext {
	return {.scene = m_activeScene,
			.undo = getSessionUndo(),
			.playing = m_playing,
			.scenePath = m_scenePath,
			.onSaved = [this](const std::filesystem::path& iPath) -> void { m_scenePath = iPath; },
			.projectStack = m_project.empty() ? nullptr : &m_rendererStack,
			.onProjectStackChanged = [this]() -> void {
				saveProjectStack();
				installRenderStack();
			},
			.documents = &m_documents,
			.projectDirectory = m_project,
			.newScene = [this](const scene::DocumentKind iKind) -> void { newScene(iKind); },
			.openScene = [this](const std::filesystem::path& iPath) -> expected<void, std::string> {
				if (const auto loaded = loadScene(iPath); !loaded)
					return unexpected<std::string>{loaded.error().message};
				return {};
			},
			.createProject = [this](const std::string& iTemplate, const std::filesystem::path& iDirectory,
									const std::string& iName) -> expected<void, std::string> {
				if (!m_projectCreator)
					return unexpected<std::string>{"this session creates no project"};
				const auto created = m_projectCreator(iTemplate, iDirectory, iName);
				if (!created)
					return unexpected<std::string>{created.error()};
				if (created->empty())
					return {};
				if (const auto loaded = loadScene(*created); !loaded)
					return unexpected<std::string>{loaded.error().message};
				return {};
			}};
}

void HeadlessSession::ensureTarget() {
	if (m_target)
		return;
	using Format = renderer::gpu::AttachmentSpecification::Format;
	using Tiling = renderer::gpu::AttachmentSpecification::Tiling;
	m_target = renderer::gpu::Framebuffer::create(appRenderer().getDevice(),
												  {.size = m_size,
												   .attachments = {{Format::Surface, Tiling::Optimal},
																   {Format::RedInteger, Tiling::Optimal},
																   {Format::Depth32F, Tiling::Optimal}},
												   .samples = 1,
												   .swapChainTarget = false,
												   .debugName = "headless session"});
}

void HeadlessSession::playFrame(const core::Timestep& iStep) {
	// Frames count, not seconds: the async work (texture decodes) ends before each frame.
	app::Application::get().getTaskScheduler().waitEmptyQueue();
	ensureTarget();
	const auto drawsBefore = appRenderer().getDevice().getRenderCounters().drawCalls;
	const auto start = std::chrono::steady_clock::now();
	m_target->bind();
	appRenderer().getDevice().setClearColor({0.1f, 0.1f, 0.1f, 1.f});
	appRenderer().getDevice().clear();
	m_activeScene->onViewportResize(m_size);
	m_activeScene->onUpdateRuntime(iStep);
	m_target->unbind();
	const double frameMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
	m_statistics.addFrame(frameMs, appRenderer().getDevice().getRenderCounters().drawCalls - drawsBefore);
}

auto HeadlessSession::startPlay(const PlayRequest& iRequest) -> expected<void, SessionFailure> {
	if (!m_editScene)
		return failure(SessionError::NoScene, "no scene to play");
	if (m_driver.isActive())
		return failure(SessionError::AlreadyPlaying, "a bounded play is running");
	if (const auto invalid = PlayDriver::validate(iRequest); invalid)
		return failure(invalid->error, invalid->message);
	if (!m_playing) {
		m_activeScene = scene::Scene::copy(m_editScene);
		m_activeScene->onStartRuntime();
		m_playing = true;
	}
	m_activeScene->setRuntimeTimingsEnabled(true);
	m_driver.start(iRequest, m_activeScene->getSimulationClock().getStepTimestep(),
				   m_activeScene->getSimulationClock().getTotalTickCount());
	bool done = false;
	bool interrupted = false;
	while (!done) {
		m_driver.beginFrame();
		playFrame(m_driver.getTimestep());
		done = m_driver.endFrame(m_statistics.lastFrameMs, m_statistics.lastDrawCalls, *m_activeScene);
		const bool ended = m_activeScene->status == scene::Scene::Status::Ended;
		if (!done && (m_activeScene->quitRequested || ended)) {
			interrupted = true;
			done = true;
		}
	}
	auto report = m_driver.finish(m_activeScene.get(), interrupted);
	if (iRequest.capture)
		report.capture = readTarget();
	if (iRequest.stopAtEnd || interrupted)
		std::ignore = stopPlay();
	m_report = std::move(report);
	return {};
}

auto HeadlessSession::takePlayReport() -> std::optional<PlayReport> { return std::exchange(m_report, std::nullopt); }

auto HeadlessSession::stopPlay() -> expected<void, SessionFailure> {
	if (!m_playing)
		return failure(SessionError::NotPlaying, "the scene does not play");
	if (m_driver.isActive())
		m_report = m_driver.finish(m_activeScene.get(), /*iInterrupted=*/true);
	m_activeScene->onEndRuntime();
	m_activeScene = m_editScene;
	m_playing = false;
	return {};
}

auto HeadlessSession::captureFrame() -> expected<FrameCapture, SessionFailure> {
	if (!m_activeScene)
		return failure(SessionError::NoScene, "no scene to capture");
	ensureTarget();
	m_target->bind();
	appRenderer().getDevice().setClearColor({0.1f, 0.1f, 0.1f, 1.f});
	appRenderer().getDevice().clear();
	m_activeScene->onViewportResize(m_size);
	m_activeScene->onRenderRuntime();
	m_target->unbind();
	auto frame = readTarget();
	if (!frame)
		return failure(SessionError::CaptureUnavailable, "the renderer cannot read the frame back");
	return std::move(*frame);
}

auto HeadlessSession::readTarget() const -> std::optional<FrameCapture> {
	auto pixels = m_target->readColorAttachment(0);
	if (pixels.empty()) {
		OWL_WARN("HeadlessSession: The renderer cannot read the frame back.")
		return std::nullopt;
	}
	// Captures read the same in any viewer: opaque.
	for (size_t i = 3; i < pixels.size(); i += 4) pixels[i] = 255;
	return FrameCapture{.size = m_target->getSpecification().size, .rgba = std::move(pixels)};
}

auto HeadlessSession::getStatistics() const -> SessionStatistics {
	SessionStatistics statistics = m_statistics;
	if (m_activeScene) {
		statistics.entityCount = m_activeScene->getAllEntities().size();
		statistics.lastPhases = m_activeScene->getLastRuntimeTimings();
		statistics.tickCount = m_playing ? m_activeScene->getSimulationClock().getTotalTickCount() : 0;
	}
	return statistics;
}

}// namespace owl::nest::session
