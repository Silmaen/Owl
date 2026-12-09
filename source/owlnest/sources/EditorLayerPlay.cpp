/**
 * @file EditorLayerPlay.cpp
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "EditorLayer.h"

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
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace owl::nest {

void EditorLayer::onScenePlay() {
	auto* doc = activeSceneDocument();
	if (doc == nullptr)
		return;
	doc->onScenePlay();
	m_sceneHierarchy.setContext(doc->getActiveScene());
}

void EditorLayer::onScenePause() {
	if (auto* doc = activeSceneDocument(); doc != nullptr)
		doc->onScenePause();
}

void EditorLayer::onSceneResume() {
	if (auto* doc = activeSceneDocument(); doc != nullptr)
		doc->onSceneResume();
}

void EditorLayer::renderScriptDebug() {
	auto* doc = activeSceneDocument();
	const bool running = doc != nullptr &&
						 (doc->state() == SceneDocument::State::Play || doc->state() == SceneDocument::State::Pause);
	if (running) {
		if (auto hit = script::ScriptDebugger::takeHit(); hit.has_value()) {
			if (doc->state() == SceneDocument::State::Play)
				onScenePause();
			OWL_INFO("Script: Breakpoint reached in '{}' at line {}.", hit->script, hit->line)
			m_scriptDebugPanel.setHit(std::move(*hit));
		}
	} else if (m_scriptDebugPanel.getHit().has_value()) {
		m_scriptDebugPanel.clearHit();
	}
	const auto& hit = m_scriptDebugPanel.getHit();
	for (const auto& docPtr: m_documents.list()) {
		auto* graph = dynamic_cast<VisualScriptDocument*>(docPtr.get());
		if (graph == nullptr)
			continue;
		const auto* instance =
				running ? panel::findScriptInstance(*doc->getActiveScene(), m_sceneHierarchy.getSelectedEntity(),
													graph->filePath())
						: nullptr;
		std::optional<int> stopped;
		if (hit.has_value() && script::ScriptDebugger::isSameScript(hit->script, graph->filePath().string()))
			stopped = hit->line;
		graph->setDebugState(instance == nullptr ? std::vector<script::WatchValue>{} : instance->getProbeValues(),
							 stopped);
	}
	const panel::ScriptDebugPanel::Context context{.scene = running ? doc->getActiveScene().get() : nullptr,
												   .selected = running ? m_sceneHierarchy.getSelectedEntity()
																	   : scene::Entity{},
												   .paused = running && doc->state() == SceneDocument::State::Pause};
	switch (m_scriptDebugPanel.onImGuiRender(context)) {
		case panel::ScriptDebugPanel::Request::Continue:
			m_scriptDebugPanel.clearHit();
			onSceneResume();
			break;
		case panel::ScriptDebugPanel::Request::OpenHit:
			if (hit.has_value())
				openAssetFromInspector(hit->script, static_cast<uint32_t>(hit->line));
			break;
		case panel::ScriptDebugPanel::Request::None:
			break;
	}
}

void EditorLayer::selectDeferredGraphEvent(const std::filesystem::path& iPath) {
	for (auto event = m_deferredGraphEvents.begin(); event != m_deferredGraphEvents.end();) {
		if (!script::ScriptDebugger::isSameScript(iPath.string(), event->first)) {
			++event;
			continue;
		}
		for (const auto& docPtr: m_documents.list())
			if (auto* graph = dynamic_cast<VisualScriptDocument*>(docPtr.get());
				graph != nullptr && graph->filePath() == iPath)
				std::ignore = graph->ensureCustomEvent(event->second);
		event = m_deferredGraphEvents.erase(event);
	}
}

void EditorLayer::editHandlerInGraph(const std::string& iFunction) {
	auto* doc = activeSceneDocument();
	if (doc == nullptr || doc->state() != SceneDocument::State::Edit) {
		OWL_WARN("Editor: Stop the game to edit a handler in a graph.")
		return;
	}
	const auto scene = doc->getActiveScene();
	auto script = scene->getSceneScript().scriptPath;
	if (script.empty()) {
		const auto graph = VisualScriptDocument::prepareSceneGraph(doc->filePath());
		if (!graph.has_value())
			return;
		const commands::CommandTarget target{.registry = &m_commands, .scene = scene, .undo = &doc->undoManager()};
		std::ignore = target.execute("scene.set_script", {{"script", std::format("scriptPath: {}", graph->second)}});
		script = graph->second;
	}
	m_deferredGraphEvents[script] = iFunction;
	openAssetFromInspector(script);
}

void EditorLayer::onSceneStop() {
	auto* doc = activeSceneDocument();
	if (doc == nullptr)
		return;
	if (m_playDriver.isActive() && doc == mp_playDocument)
		finishBoundedPlay(/*iInterrupted=*/true);
	doc->onSceneStop();
	saveRecording(*doc);
	if (doc->consumeSceneSwapped())
		syncActiveDocumentPanels();
}

void EditorLayer::onSceneStep() {
	if (auto* doc = activeSceneDocument(); doc != nullptr)
		doc->onSceneStep();
}

auto EditorLayer::consumeStepRequest() -> bool {
	auto* doc = activeSceneDocument();
	return doc != nullptr && doc->consumeStepRequest();
}

void EditorLayer::handleTeleportRequest() {
	auto* doc = activeSceneDocument();
	if (doc == nullptr)
		return;
	doc->handleTeleportRequest(activeViewportSize());
	m_sceneHierarchy.setContext(doc->getActiveScene());
}

void EditorLayer::handleSaveLoadRequest() {
	auto* doc = activeSceneDocument();
	if (doc == nullptr)
		return;
	doc->handleSaveLoadRequest(activeViewportSize());
	m_sceneHierarchy.setContext(doc->getActiveScene());
}

void EditorLayer::refreshWindowTitle() {
	auto& app = app::Application::get();
	const auto* doc = activeSceneDocument();
	const auto* const dirty = (doc != nullptr && doc->isDirty()) ? " *" : "";
	if (m_project.isLoaded())
		app.setWindowTitle(std::format("{} - {}{}", app.getInitParams().name, m_project.name, dirty));
	else
		app.setWindowTitle(std::format("{}{}", app.getInitParams().name, dirty));
}

void EditorLayer::onDuplicateEntity() {
	auto* doc = activeSceneDocument();
	if (doc == nullptr || doc != m_documents.getActive() || doc->state() != SceneDocument::State::Edit)
		return;

	if (const scene::Entity selectedEntity = m_sceneHierarchy.getSelectedEntity(); selectedEntity)
		std::ignore = execute("entity.duplicate",
							  {{"entity", static_cast<int64_t>(static_cast<uint64_t>(selectedEntity.getUUID()))}},
							  commands::CommandSource::Gesture);
}

void EditorLayer::performUndo() {
	auto* doc = m_documents.getActive();
	if (doc == nullptr)
		return;
	doc->performUndo();
	// Scene-level undo also propagates a selection hint into the global selection.
	if (doc->type() == DocumentType::Scene) {
		auto* sceneDoc = static_cast<SceneDocument*>(doc);
		const auto& undo = sceneDoc->undoManager();
		if (const auto hint = undo.lastSelectionHint(); hint != core::UUID{0}) {
			if (auto entity = sceneDoc->getActiveScene()->findEntityByUUID(hint); entity)
				setSelectedEntity(entity);
		}
	}
}

void EditorLayer::performRedo() {
	auto* doc = m_documents.getActive();
	if (doc == nullptr)
		return;
	doc->performRedo();
	if (doc->type() == DocumentType::Scene) {
		auto* sceneDoc = static_cast<SceneDocument*>(doc);
		const auto& undo = sceneDoc->undoManager();
		if (const auto hint = undo.lastSelectionHint(); hint != core::UUID{0}) {
			if (auto entity = sceneDoc->getActiveScene()->findEntityByUUID(hint); entity)
				setSelectedEntity(entity);
		}
	}
}

}// namespace owl::nest
