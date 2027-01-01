/**
 * @file EditorLayer.cpp
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "EditorLayer.h"

#include "AppContext.h"

#include "AssetKind.h"
#include "EditorResources.h"
#include "commands/Macro.h"
#include "commands/WalkAreaCommands.h"
#include "core/Log.h"
#include "document/ActionMapDocument.h"
#include "document/AnimationDocument.h"
#include "document/CodeEditorDocument.h"
#include "document/DataTableDocument.h"
#include "document/DialogueDocument.h"
#include "document/FontDocument.h"
#include "document/HudThemeDocument.h"
#include "document/ImageDocument.h"
#include "document/LocalisationDocument.h"
#include "document/MaterialDocument.h"
#include "document/MeshDocument.h"
#include "document/NodeGraphDocument.h"
#include "document/PluginDocument.h"
#include "document/SequenceDocument.h"
#include "document/SoundDocument.h"
#include "document/TilemapDocument.h"
#include "document/TilesetDocument.h"
#include "document/VisualScriptDocument.h"

#include <debug/LogSink.h>
#include <gui/FontPreviewCache.h>
#include <gui/IconBank.h>
#include <gui/IconFont.h>
#include <gui/component/render.h>
#include <gui/utils.h>
#include <gui/widgets/IconButton.h>
#include <gui/widgets/Menu.h>
#include <gui/widgets/Tooltip.h>
#include <physics/PhysicCommand.h>
#include <platform/AtomicFile.h>
#include <platform/UserDirectory.h>
#include <renderer/gpu/RenderDevice.h>
#include <scene/SaveManager.h>
#include <scene/Screenshot.h>
#include <scene/component/components.h>
#include <sound/SoundSystem.h>

#include <imgui_stdlib.h>
#include <magic_enum/magic_enum.hpp>

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wreserved-identifier")
#include <imgui_internal.h>
OWL_DIAG_POP

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <optional>
#include <sstream>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace owl::nest {

namespace {
// A click on the tab's close X: each document type exposes its own `isOpen`, reset since the close may be cancelled.
template<typename DocumentT>
auto consumeClose(Document* ioDocument) -> bool {
	auto* typed = static_cast<DocumentT*>(ioDocument);
	if (typed->isOpen())
		return false;
	typed->setOpen(true);
	return true;
}

auto consumeTabClose(Document* ioDocument) -> bool {
	switch (ioDocument->type()) {
		case DocumentType::Scene:
			{
				auto& viewport = static_cast<SceneDocument*>(ioDocument)->getViewport();
				if (viewport.isOpen())
					return false;
				viewport.setOpen(true);
				return true;
			}
		case DocumentType::Code:
			return consumeClose<CodeEditorDocument>(ioDocument);
		case DocumentType::NodeGraph:
			return consumeClose<NodeGraphDocument>(ioDocument);
		case DocumentType::Animation:
			return consumeClose<AnimationDocument>(ioDocument);
		case DocumentType::Tilemap:
			return consumeClose<TilemapDocument>(ioDocument);
		case DocumentType::Tileset:
			return consumeClose<TilesetDocument>(ioDocument);
		case DocumentType::Font:
			return consumeClose<FontDocument>(ioDocument);
		case DocumentType::ActionMap:
			return consumeClose<ActionMapDocument>(ioDocument);
		case DocumentType::Image:
			return consumeClose<ImageDocument>(ioDocument);
		case DocumentType::Mesh:
			return consumeClose<MeshDocument>(ioDocument);
		case DocumentType::Material:
			return consumeClose<MaterialDocument>(ioDocument);
		case DocumentType::Sound:
			return consumeClose<SoundDocument>(ioDocument);
		case DocumentType::Localisation:
			return consumeClose<LocalisationDocument>(ioDocument);
		case DocumentType::DataTable:
			return consumeClose<DataTableDocument>(ioDocument);
		case DocumentType::Dialogue:
			return consumeClose<DialogueDocument>(ioDocument);
		case DocumentType::Sequence:
			return consumeClose<SequenceDocument>(ioDocument);
		case DocumentType::HudTheme:
			return consumeClose<HudThemeDocument>(ioDocument);
		case DocumentType::Plugin:
			return consumeClose<PluginDocument>(ioDocument);
	}
	return false;
}
}// namespace

EditorLayer::EditorLayer() : Layer("EditorLayer"), m_cameraController{1280.0f / 720.0f} {}

auto EditorLayer::activeSceneDocument() const -> SceneDocument* {
	auto* doc = m_documents.getActive();
	// The sequencer previews on a scene, which keeps updating and drawing under it.
	if (doc != nullptr && doc->type() == DocumentType::Sequence)
		return static_cast<const SequenceDocument*>(doc)->getPreviewDocument();
	if (doc == nullptr || doc->type() != DocumentType::Scene)
		return nullptr;
	return static_cast<SceneDocument*>(doc);
}

auto EditorLayer::activeViewport() const -> panel::Viewport* {
	if (auto* doc = activeSceneDocument(); doc != nullptr)
		return &doc->getViewport();
	return nullptr;
}

auto EditorLayer::activeViewportSize() const -> math::vec2ui {
	if (const auto* v = activeViewport(); v != nullptr && v->getSize().surface() > 0)
		return v->getSize();
	return {1280u, 720u};
}

auto EditorLayer::ensureActiveSceneDocument() -> SceneDocument& {
	if (auto* existing = activeSceneDocument(); existing != nullptr)
		return *existing;
	auto doc = mkUniq<SceneDocument>();
	doc->onAttach(this);
	auto* raw = m_documents.add(std::move(doc));
	// m_documents.add() sets it active.
	return *static_cast<SceneDocument*>(raw);
}

auto EditorLayer::getState() const -> State {
	if (const auto* doc = activeSceneDocument(); doc != nullptr)
		return doc->state();
	return State::Edit;
}

auto EditorLayer::getActiveScene() const -> const shared<scene::Scene>& {
	if (const auto* doc = activeSceneDocument(); doc != nullptr)
		return doc->getActiveScene();
	static const shared<scene::Scene> s_empty;
	return s_empty;
}

auto EditorLayer::activeUndoManager() -> SceneUndoManager* {
	if (auto* doc = activeSceneDocument(); doc != nullptr)
		return &doc->undoManager();
	return nullptr;
}

void EditorLayer::requestStop() {
	if (auto* doc = activeSceneDocument(); doc != nullptr)
		doc->requestStop();
}

auto EditorLayer::findSceneDocumentByPath(const std::filesystem::path& iPath) const -> SceneDocument* {
	const auto canonical = std::filesystem::weakly_canonical(iPath);
	for (const auto& docPtr: m_documents.list()) {
		if (docPtr && docPtr->type() == DocumentType::Scene) {
			auto* scene = static_cast<SceneDocument*>(docPtr.get());
			if (!scene->filePath().empty() && std::filesystem::weakly_canonical(scene->filePath()) == canonical)
				return scene;
		}
	}
	return nullptr;
}

auto EditorLayer::findPlayingSceneDocument() const -> SceneDocument* {
	for (const auto& docPtr: m_documents.list()) {
		if (docPtr && docPtr->type() == DocumentType::Scene) {
			auto* scene = static_cast<SceneDocument*>(docPtr.get());
			if (scene->state() != SceneDocument::State::Edit)
				return scene;
		}
	}
	return nullptr;
}

void EditorLayer::followFocusedDocument() {
	const auto* focus = ImGui::GetCurrentContext()->NavWindow;
	if (focus == nullptr || focus->RootWindow == nullptr)
		return;
	if (auto* focused = m_documents.findByWindowName(focus->RootWindow->Name); focused != nullptr)
		m_documents.setActive(focused);
}

void EditorLayer::syncActiveDocumentPanels() {
	auto* doc = activeSceneDocument();
	if (doc == nullptr) {
		static const shared<scene::Scene> s_empty;
		m_sceneHierarchy.setContext(s_empty);
		m_sceneHierarchy.setUndoManager(nullptr);
		m_sceneSettings.setScene(s_empty);
		m_sceneSettings.setUndoManager(nullptr);
		m_mixerPanel.setScene(s_empty);
		m_mixerPanel.setUndoManager(nullptr);
		m_extensionPanel.setScene(s_empty);
		m_extensionPanel.setUndoManager(nullptr);
		m_assetImport.setScene(s_empty);
		m_assetImport.setUndoManager(nullptr);
		m_voxelPalette.setScene(s_empty);
	} else {
		m_sceneHierarchy.setContext(doc->getActiveScene());
		m_sceneHierarchy.setUndoManager(&doc->undoManager());
		m_sceneSettings.setScene(doc->getActiveScene());
		m_sceneSettings.setUndoManager(&doc->undoManager());
		m_mixerPanel.setScene(doc->getActiveScene());
		m_mixerPanel.setUndoManager(&doc->undoManager());
		m_extensionPanel.setScene(doc->getActiveScene());
		m_extensionPanel.setUndoManager(&doc->undoManager());
		m_assetImport.setScene(doc->getActiveScene());
		m_assetImport.setUndoManager(&doc->undoManager());
		m_voxelPalette.setScene(doc->getActiveScene());
		// The per-document viewport owns its own undo pointer already (set in SceneDocument::onAttach).
	}
	m_sceneSettings.setProject(m_project);
	m_sceneSettings.setCommandRegistry(&m_commands);
	m_sceneSettings.setSelectCallback([this](const scene::Entity& iEntity) -> void { setSelectedEntity(iEntity); });
	m_mixerPanel.setCommandRegistry(&m_commands);
	m_extensionPanel.setCommandRegistry(&m_commands);
	m_extensionPanel.setPlugins(&m_plugins);
	m_sceneHierarchy.setPlugins(&m_plugins);
	m_extensionPanel.setContextProvider([this]() -> commands::CommandContext { return makeCommandContext(); });
	m_extensionPanel.setDisabledExtensions(m_project.isLoaded() ? &m_project.disabledExtensions : nullptr);
	m_extensionPanel.setProjectDirectory(m_project.isLoaded() ? m_project.projectDirectory : std::filesystem::path{});
	m_assetImport.setCommandRegistry(&m_commands);
	m_voxelPalette.setProjectDirectory(m_project.projectDirectory);
	m_sceneHierarchy.setActiveDocument(m_documents.getActive());
	m_sceneHierarchy.setParentEditor(this);
	installRenderStack();
	refreshWindowTitle();
	m_ribbonBuilder.refresh();
}

void EditorLayer::installRenderStack() {
	const auto* doc = activeSceneDocument();
	if (doc == nullptr || !doc->getActiveScene()) {
		appRenderer().setRenderStack(renderer::RenderStack{});
		return;
	}
	appRenderer().setRenderStack(app::Application::get().getExtensions().buildRenderStack(
			m_project.rendererStack, doc->getActiveScene()->getEnabledRenderers()));
}

void EditorLayer::handleContentBrowserDrop(const std::filesystem::path& iRelativePath,
										   const std::optional<math::vec3>& iDropPoint) {
	const auto relString = iRelativePath.generic_string();
	const auto kind = classifyAsset(iRelativePath);
	if (kind == AssetKind::Unsupported) {
		OWL_CORE_WARN("Viewport: Cannot drop '{}', its file type is not supported.", relString)
		return;
	}
	// The path is relative to the root the browser shows: another asset folder may hold a file of the same name.
	std::filesystem::path full;
	if (const auto inBrowsed = m_contentBrowser.getRootPath() / iRelativePath; exists(inBrowsed))
		full = inBrowsed;
	for (const auto& [title, assetsPath]: app::Application::get().getAssetDirectories()) {
		if (!full.empty())
			break;
		if (const auto candidate = assetsPath / iRelativePath; exists(candidate))
			full = candidate;
	}
	if (full.empty()) {
		OWL_CORE_WARN("Viewport: The dropped file '{}' is in no asset folder.", relString)
		return;
	}
	if (kind == AssetKind::Prefab)
		instantiatePrefab(full, relString);
	else if (kind == AssetKind::Mesh)
		placeMesh(full, {}, iDropPoint);
	else if (const auto target = kind == AssetKind::Material && activeViewport() != nullptr
										 ? activeViewport()->getHoveredEntity()
										 : scene::Entity{};
			 target && target.hasComponent<scene::component::MeshRenderer>())
		runCommandFromUi("material.assign",
						 {{"entity", static_cast<int64_t>(static_cast<uint64_t>(target.getUUID()))},
						  {"slot", int64_t{-1}},
						  {"material", relString}},
						 commands::CommandSource::Gesture);
	else
		requestDeferredOpen(full);
}

void EditorLayer::onAttach() {
	OWL_PROFILE_FUNCTION()

	app::Application::get().enableDocking();
	app::Application::get().setFrameTimingsEnabled(true);
	appRenderer().getDevice().setGpuTimestampsEnabled(appRenderer().getDevice().hasGpuTimestamps());
	m_hotReloadListener = app::Application::get().getHotReload().addListener(
			[this](const std::filesystem::path& iFile) -> void { onAssetFileChanged(iFile); });

	if (const auto f = platform::getUserDirectory() / "OwlNest_settings.yml"; exists(f))
		m_settings.loadFromFile(f);
	else
		m_settingsImportPrompt.open();
	utils::applyTheme(gui::Theme::fromPreset(gui::Theme::presetFromName(m_settings.themePreset)));
	core::Log::setVerbosityLevel(panel::getLogLevelSetting(m_settings.logLevel));
	offerCrashReports();

	m_dockLayout.setPreset(DockLayout::presetFromName(m_settings.layoutPreset));
	gui::component::setNavigationGraphSwitch(
			{.isShown = [this]() -> bool { return m_settings.showNavGraph; },
			 .setShown = [this](const bool iShown) -> void { m_settings.showNavGraph = iShown; }});

	// Create the initial scene document. Its onAttach() initialises its own Viewport.
	auto& initialDoc = ensureActiveSceneDocument();
	m_sceneHierarchy.setUndoManager(&initialDoc.undoManager());
	m_sceneHierarchy.setCommandRegistry(&m_commands);
	m_commands.setJournal(&getJournal());
	m_consolePanel.getConsole().setHistory(m_settings.consoleHistory);

	utils::buildIconBank();
	{
		std::vector<std::filesystem::path> assetDirectories;
		for (const auto& [title, assetsPath]: app::Application::get().getAssetDirectories())
			assetDirectories.push_back(assetsPath);
		m_sampleProject = panel::findSampleProject(assetDirectories).value_or(std::filesystem::path{});
		m_sampleGames = panel::findSampleGames(m_sampleProject);
	}

	utils::loadTriggerTextures();

	utils::loadSounds();

	// clang-format off
	m_actionRegistry.registerAction("scene.new", "New Scene", {input::key::N, Modifiers::Ctrl}, [this]() -> void {
		if (getState() == State::Edit)
			newScene();
	});
	m_actionRegistry.registerAction("scene.open", "Open Scene", {input::key::O, Modifiers::Ctrl}, [this]() -> void {
		if (getState() == State::Edit)
			openScene();
	});
	m_actionRegistry.registerAction("scene.save", "Save Document", {input::key::S, Modifiers::Ctrl},
									[this]() -> void { saveActiveDocument(); });
	m_actionRegistry.registerAction("scene.saveAs", "Save Scene As",
									{input::key::S, Modifiers::Ctrl | Modifiers::Shift}, [this]() -> void {
										if (getState() == State::Edit)
											saveSceneAs();
									});
	m_actionRegistry.registerAction("entity.duplicate", "Duplicate Entity", {input::key::D, Modifiers::Ctrl},
									[this]() -> void {
										if (getState() == State::Edit)
											onDuplicateEntity();
									});
	registerGuizmoActions();
	registerTextScaleActions();
	m_actionRegistry.registerAction(
			"view.frameSelection", "Frame Selection", {input::key::F, Modifiers::None}, [this]() -> void {
				if (auto* vp = activeViewport(); vp != nullptr && getState() == State::Edit &&
												 (vp->isFocused() || vp->isHovered()))
					vp->frameSelection();
			});
	registerCameraActions();
	m_actionRegistry.registerAction("view.toggleProjection", "Toggle 2D / 3D View", {}, [this]() -> void {
		if (auto* vp = activeViewport(); vp != nullptr) {
			using Projection = renderer::CameraEditor::Projection;
			vp->setViewProjection(vp->getViewProjection() == Projection::Orthographic ? Projection::Perspective
																					  : Projection::Orthographic);
		}
	});
	registerPlaybackActions();
	// Entity actions
	m_actionRegistry.registerAction("entity.delete", "Delete Entity", {input::key::Delete, Modifiers::None},
									[this]() -> void { deleteSelection(); });
	m_actionRegistry.registerAction("entity.copy", "Copy Entities", {input::key::C, Modifiers::Ctrl}, [this]() -> void {
		if (getState() == State::Edit && m_documents.getActive() == activeSceneDocument())
			m_sceneHierarchy.copySelection();
	});
	m_actionRegistry.registerAction("entity.paste", "Paste Entities", {input::key::V, Modifiers::Ctrl}, [this]() -> void {
		if (getState() == State::Edit && m_documents.getActive() == activeSceneDocument())
			m_sceneHierarchy.pasteClipboard(false);
	});
	// Undo/Redo
	m_actionRegistry.registerAction("edit.undo", "Undo", {input::key::Z, Modifiers::Ctrl},
									[this]() -> void { performUndo(); });
	m_actionRegistry.registerAction("edit.redo", "Redo", {input::key::Y, Modifiers::Ctrl},
									[this]() -> void { performRedo(); });
	// Document-level shortcuts
	m_actionRegistry.registerAction("doc.close", "Close Document", {input::key::W, Modifiers::Ctrl},
									[this]() -> void { requestCloseActiveDocument(); });
	registerDocumentCycleActions();
	m_actionRegistry.registerAction("help.context", "Help", {input::key::F1, Modifiers::None},
									[this]() -> void { onContextualHelp(); });
	m_actionRegistry.registerAction("view.layoutDefault", "Layout: Default", {input::key::D1, Modifiers::Alt},
									[this]() -> void { applyLayoutPreset(LayoutPreset::Default); });
	m_actionRegistry.registerAction("view.layoutHierarchyLeft", "Layout: Hierarchy Left", {input::key::D2, Modifiers::Alt},
									[this]() -> void { applyLayoutPreset(LayoutPreset::HierarchyLeft); });
	m_actionRegistry.registerAction("view.toggleRibbon", "Collapse / Expand the Ribbon", {input::key::F1, Modifiers::Ctrl},
									[this]() -> void { m_ribbonBuilder.toggleCollapsed(); });
	m_actionRegistry.registerAction("file.onlineSamples", "Online Sample Games", {},
									[this]() -> void { openSampleCatalog(); });
	m_actionRegistry.registerAction("view.resetLayout", "Reset Layout", {},
									[this]() -> void { applyLayoutPreset(m_dockLayout.getPreset()); });
	m_actionRegistry.registerAction("view.commandPalette", "Command Palette", {},
									[this]() -> void { m_commandPalette.open(); });
	m_actionRegistry.registerAction("view.console", "Console", {input::key::GraveAccent, Modifiers::Ctrl},
									[]() -> void { ImGui::SetWindowFocus(panelWindow::console); });
	// clang-format on

	// Apply saved keybinding overrides
	m_actionRegistry.loadOverrides(m_settings.keybindingOverrides);

	m_ribbonBuilder.build();
	if (auto ui = app::Application::get().getImGuiLayer(); ui != nullptr) {
		ui->setTopBarCallback([this]() -> void { m_ribbonBuilder.onRender(); });
		ui->setBottomBarCallback([this]() -> void { renderStatusBar(); });
		ui->setDockLayoutCallback([this](const uint32_t iDockSpaceId) -> void {
			std::ignore = m_dockLayout.onDockSpace(iDockSpaceId, m_settings.layoutVersion);
		});
	}

	bindContentBrowserCallbacks();

	mp_mcp = mkUniq<mcp::McpServer>(
			*this, mcp::McpServerOptions{
						   .dispatcher = {.helpRoot = panel::HelpPanel::resolveHelpRoot()},
						   .http = {.onQueued = []() -> void { app::Application::get().getWindow().wakeUp(); }}});

	newScene();
	if (!m_startupProject.empty())
		openProject(m_startupProject);
	if (!m_project.isLoaded())
		m_backstage.open();
}

void EditorLayer::onDetach() {
	OWL_PROFILE_FUNCTION()

	app::Application::get().getHotReload().removeListener(m_hotReloadListener);
	// The saves under way end before the editor does.
	scene::SaveManager::waitAllWrites();
	gui::component::setNavigationGraphSwitch({});
	appRenderer().getDevice().setGpuTimestampsEnabled(false);
	app::Application::get().setFrameTimingsEnabled(false);

	saveProjectSession();
	// Sync keybinding overrides before saving
	m_settings.keybindingOverrides = m_actionRegistry.getOverrides();
	m_settings.consoleHistory = m_consolePanel.getConsole().getHistory();
	m_settings.saveToFile(platform::getUserDirectory() / "OwlNest_settings.yml");

	// Pending MCP requests get 503 and the token file goes before any document closes.
	mp_mcp.reset();
	m_contentBrowser.detach();
	OWL_DEBUG("Editor: Editor framebuffer released.")
	if (auto ui = app::Application::get().getImGuiLayer(); ui != nullptr) {
		ui->setTopBarCallback({});
		ui->setBottomBarCallback({});
		ui->setDockLayoutCallback({});
	}
	m_ribbonBuilder.clear();

	// Unsaved changes survive a quit too: Nest asks nothing on exit.
	m_recovery.autosave(m_documents);
	m_documents.clear();
	OWL_DEBUG("Editor: All documents and their viewports closed.")

	// Free the static IconBank's atlas while the device is still valid, else it outlives vkDestroyDevice and leaks.
	gui::IconBank::instance().clear();
	gui::component::setOpenAssetHandler({});
	gui::component::setOpenAssetAtLineHandler({});
	gui::component::setEditInGraphHandler({});
}

void EditorLayer::revealCodeLine(const std::filesystem::path& iPath, const uint32_t iLine) {
	if (iLine == 0)
		return;
	for (const auto& docPtr: m_documents.list()) {
		auto* code = docPtr && docPtr->type() == DocumentType::Code ? static_cast<CodeEditorDocument*>(docPtr.get())
																	: nullptr;
		if (code == nullptr || code->filePath() != iPath)
			continue;
		code->revealLine(iLine);
		return;
	}
	for (const auto& docPtr: m_documents.list()) {
		if (auto* graph = dynamic_cast<VisualScriptDocument*>(docPtr.get());
			graph != nullptr && graph->filePath() == iPath)
			graph->revealLine(static_cast<int>(iLine));
	}
}

void EditorLayer::onUpdate(const core::Timestep& iTimeStep) {
	OWL_PROFILE_FUNCTION()

	gui::FontPreviewCache::get().pumpPending();
	updateFramePacing();

	m_recovery.setInterval(static_cast<float>(m_settings.autosaveIntervalSeconds));
	m_toasts.update(iTimeStep.getSeconds());
	if (const auto failed = app::Application::get().getRendererFallback(); failed.has_value() && !m_fallbackNotified) {
		m_fallbackNotified = true;
		m_toasts.push(gui::widgets::ToastKind::Warning,
					  std::format("{} unavailable, using {}", magic_enum::enum_name(*failed),
								  magic_enum::enum_name(appRenderer().getDevice().getApi())),
					  app::Application::get().getRendererFallbackReason().empty()
							  ? std::string{"The log tells why. Set the renderer in Parameters to skip the attempt."}
							  : app::Application::get().getRendererFallbackReason());
	}
	gui::UiLayer::setTextScale(static_cast<float>(m_settings.textScalePercent) / 100.f);
	// Before the viewports: a preview render resets the 2D stats they show.
	if (getState() == State::Edit)
		m_contentBrowser.onUpdate();
	if (m_recovery.onUpdate(iTimeStep.getSeconds()) && m_recovery.autosave(m_documents) > 0)
		m_lastAutosave = std::chrono::steady_clock::now();

	m_documents.updateSceneless(iTimeStep);
	if (auto* active = m_documents.getActive(); active != nullptr && active->type() == DocumentType::Sequence &&
												static_cast<SequenceDocument*>(active)->consumePreviewChanged())
		syncActiveDocumentPanels();

	// Queued MCP requests run here, on the main thread, before the scene of the frame updates.
	updateMcp();

	// The document of a bounded play stopped playing or was closed: the play ends there.
	if (m_playDriver.isActive() && !isPlayDocumentPlaying())
		finishBoundedPlay(/*iInterrupted=*/true);

	auto* activeDoc = activeSceneDocument();
	for (const auto& docPtr: m_documents.list()) {
		if (!docPtr || docPtr->type() != DocumentType::Scene)
			continue;
		auto* scene = static_cast<SceneDocument*>(docPtr.get());
		if (scene == activeDoc)
			continue;
		if (scene->state() != SceneDocument::State::Play)
			continue;
		if (const auto& s = scene->getActiveScene(); s) {
			if (s->status == scene::Scene::Status::Editing)
				s->onStartRuntime();
			s->onResumeRuntime();
			s->onUpdateRuntime(iTimeStep, /*iRender=*/false);
			scene->applyPendingTeleportVelocity();
		}
	}

	if (activeDoc == nullptr)
		return;

	auto& viewport = activeDoc->getViewport();
	m_cameraController.onResize(viewport.getSize());
	if (const auto& scene = activeDoc->getActiveScene())
		scene->onViewportResize(viewport.getSize());

	// Update scene
	if (activeDoc->state() == SceneDocument::State::Edit) {
		if (viewport.isFocused())
			m_cameraController.onUpdate(iTimeStep, appInput());
	}

	const auto& activeScene = activeDoc->getActiveScene();
	if ((activeDoc->state() == SceneDocument::State::Play || activeDoc->state() == SceneDocument::State::Pause) &&
		activeScene && activeScene->status == scene::Scene::Status::Editing) {
		activeScene->onStartRuntime();
		activeDoc->applyPendingTeleportVelocity();
	}
	if (activeScene && activeScene->isSuspended()) {
		activeScene->onResumeRuntime();
		activeDoc->applyPendingTeleportVelocity();
	}

	// Handle deferred quit request from Lua (scene.quit()).
	if (activeDoc->isStopRequested()) {
		activeDoc->clearStopRequest();
		if (activeDoc->state() == SceneDocument::State::Play || activeDoc->state() == SceneDocument::State::Pause)
			onSceneStop();
		return;
	}

	// Drive the active document's scene update (which renders into its own framebuffer).
	updateActiveDocument(*activeDoc, iTimeStep);
	takePlayScreenshot(*activeDoc);

	if (activeDoc->consumeSceneSwapped())
		syncActiveDocumentPanels();
}

void EditorLayer::takePlayScreenshot(const SceneDocument& iDocument) {
	const auto& played = iDocument.getActiveScene();
	const auto& framebuffer = iDocument.getViewport().getFramebuffer();
	if (iDocument.state() != SceneDocument::State::Play || !played || !framebuffer ||
		!played->getActions().isJustPressed(scene::g_screenshotAction))
		return;
	const auto path =
			scene::nextScreenshotPath(scene::getScreenshotDirectory(m_project.name), std::chrono::system_clock::now());
	if (scene::writeScreenshot(*framebuffer, path))
		m_toasts.push(gui::widgets::ToastKind::Success, "Screenshot taken", path.string());
	else
		m_toasts.push(gui::widgets::ToastKind::Error, "Screenshot not taken", "The frame cannot be read back.");
}

void EditorLayer::onEvent(event::Event& ioEvent) {
	m_cameraController.onEvent(ioEvent);
	if (auto* doc = activeSceneDocument(); doc != nullptr)
		doc->onEvent(ioEvent);

	event::EventDispatcher dispatcher(ioEvent);
	dispatcher.dispatch<event::KeyPressedEvent>(
			[this]<typename T0>(T0&& ioPh1) -> auto { return onKeyPressed(std::forward<T0>(ioPh1)); });
	dispatcher.dispatch<event::MouseButtonPressedEvent>(
			[]<typename T0>(T0&& ioPh1) -> auto { return onMouseButtonPressed(std::forward<T0>(ioPh1)); });
	dispatcher.dispatch<event::FileDropEvent>([this](const event::FileDropEvent& iEvent) -> bool {
		m_contentBrowser.handleFileDrop(iEvent.getPaths());
		return true;
	});
}

void EditorLayer::onImGuiRender(const core::Timestep& iTimeStep) {
	OWL_PROFILE_FUNCTION()

	std::ignore = m_actionRegistry.dispatchImGuiChords();

	if (auto project = std::exchange(m_pendingProjectSwitch, std::nullopt); project.has_value()) {
		if (project->empty())
			closeProject();
		else
			openProject(*project);
	}

	if (!m_deferredCloseIds.empty()) {
		auto ids = std::move(m_deferredCloseIds);
		m_deferredCloseIds.clear();
		for (const auto id: ids) closeDocument(id);
	}

	if (!m_deferredOpenPaths.empty()) {
		auto paths = std::move(m_deferredOpenPaths);
		m_deferredOpenPaths.clear();
		for (const auto& path: paths) {
			if (!exists(path))
				continue;
			openAssetFile(path);
			if (const auto line = m_deferredOpenLines.find(path); line != m_deferredOpenLines.end()) {
				revealCodeLine(path, line->second);
				m_deferredOpenLines.erase(line);
			}
			selectDeferredGraphEvent(path);
		}
	}

	const auto* activeBefore = m_documents.getActive();
	std::vector<Document*> renderList;
	renderList.reserve(m_documents.list().size());
	for (const auto& docPtr: m_documents.list()) {
		if (docPtr)
			renderList.push_back(docPtr.get());
	}
	std::vector<core::UUID> toClose;
	for (auto* doc: renderList) {
		doc->onImGuiRender();
		if (consumeTabClose(doc))
			toClose.push_back(doc->id());
	}
	followFocusedDocument();
	if (m_documents.getActive() != activeBefore)
		syncActiveDocumentPanels();
	for (const auto id: toClose) requestCloseDocument(id);

	renderCloseDocumentModal();
	renderMeshLayerModal();
	handleUpgradeChoice(m_upgradePrompt.onImGuiRender());
	handleRecoveryChoice(m_recoveryPrompt.onImGuiRender());
	handleCrashReportChoice(m_crashReportPrompt.onImGuiRender());
	if (m_settingsImportPrompt.onImGuiRender() == panel::SettingsImportPrompt::Choice::Import)
		importSettings();
	if (const auto request = m_newProjectDialog.onImGuiRender(); request)
		createProject(*request);
	if (const auto sample = m_sampleCatalogDialog.onImGuiRender(); sample)
		requestProjectSwitch(*sample);
	//=============================================================
	m_sceneHierarchy.onImGuiRender();
	// The last window to appear takes the focus, which picks the tab shown in its group.
	m_logPanel.onImGuiRender(m_settings.logLevel);
	m_consolePanel.onImGuiRender();
	renderScriptDebug();
	renderStats(iTimeStep);
	m_contentBrowser.setShowAllFiles(m_settings.showAllFiles);
	m_contentBrowser.onImGuiRender();
	m_parameters.onImGuiRender();
	m_projectSettings.onImGuiRender();
	if (m_projectSettings.consumeActionMapRequest())
		openActionMapEditor();
	if (m_projectSettings.hasResult()) {
		const auto previousMappings = m_project.gamepadMappings;
		m_project = m_projectSettings.consumeResult();
		applyProjectToEngine(previousMappings);

		saveProject();

		syncActiveDocumentPanels();
	}
	m_assetImport.setSelection(m_contentBrowser.getSelectedPath());
	m_assetImport.onImGuiRender();
	m_sceneSettings.onImGuiRender();
	m_mixerPanel.onImGuiRender();
	m_networkPanel.onImGuiRender(app::Application::get().getEngineContext());
	m_extensionPanel.onImGuiRender();
	panel::renderPluginPanels(m_plugins, m_pluginUi);
	if (m_sceneSettings.consumeDirtyFlag()) {
		syncActiveDocumentPanels();
	}
	m_settingsPanel.onImGuiRender(m_settings, m_actionRegistry);
	m_helpPanel.onImGuiRender(iTimeStep);
	{
		// The palette paints the edited scene only: not while it plays, nor behind another document.
		const auto* sceneDoc = activeSceneDocument();
		m_voxelPalette.onImGuiRender(m_voxelBrush, sceneDoc != nullptr && sceneDoc == m_documents.getActive() &&
														   sceneDoc->state() == SceneDocument::State::Edit);
	}
	m_asyncProgress.onImGuiRender();

	renderBackstage();

	m_packager.onRender();
	renderCommandPalette();
	renderCommandForm();
	m_toasts.onImGuiRender();
}

auto EditorLayer::onKeyPressed(const event::KeyPressedEvent& ioEvent) -> bool {
	// While the right button flies the view, the letter keys move the camera.
	if (const auto* viewport = activeViewport(); viewport != nullptr && viewport->isFlying())
		return false;
	return m_actionRegistry.dispatch(ioEvent);
}

auto EditorLayer::onMouseButtonPressed([[maybe_unused]] const event::MouseButtonPressedEvent& ioEvent) -> bool {
	// noting yet
	return false;
}

auto EditorLayer::getSelectedEntity() const -> scene::Entity { return m_sceneHierarchy.getSelectedEntity(); }

void EditorLayer::setSelectedEntity(const scene::Entity iEntity) { m_sceneHierarchy.setSelectedEntity(iEntity); }

}// namespace owl::nest
