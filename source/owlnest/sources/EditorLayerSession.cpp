/**
 * @file EditorLayerSession.cpp
 * @author Silmaen
 * @date 08/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "EditorLayer.h"

#include "AssetKind.h"
#include "SettingsImport.h"
#include "core/Log.h"

#include <debug/CrashReporter.h>
#include <platform/FileDialog.h>
#include <platform/UserDirectory.h>
#include <platform/openExternalUrl.h>


#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

namespace owl::nest {

namespace {

auto getImportErrorMessage(const settings_import::ImportError iError) -> const char* {
	switch (iError) {
		case settings_import::ImportError::NoSettings:
			return "No Owl Nest settings in this folder.";
		case settings_import::ImportError::SameDirectory:
			return "This folder holds the settings in use.";
		case settings_import::ImportError::CopyFailed:
			return "A file could not be copied, see the log.";
	}
	return "";
}

}// namespace

void EditorLayer::startProjectRecovery() {
	m_recovery.setDirectory(RecoveryManager::directoryFor(platform::getUserDirectory(), m_project.projectDirectory));
	m_recovery.setInterval(static_cast<float>(m_settings.autosaveIntervalSeconds));
	const auto pending = m_recovery.getPendingEntries();
	m_recovery.setSuspended(!pending.empty());
	if (pending.empty()) {
		m_recovery.clear();
		return;
	}
	OWL_WARN("Recovery: {} autosaved document(s) found for project '{}'.", pending.size(), m_project.name)
	m_recoveryPrompt.open(pending);
}

void EditorLayer::importSettings() {
	const auto folder = platform::FileDialog::pickFolder();
	if (folder.empty())
		return;
	const auto staged = settings_import::stageImport(folder, platform::getUserDirectory());
	if (!staged) {
		m_toasts.push(gui::widgets::ToastKind::Error, "Settings not imported", getImportErrorMessage(staged.error()));
		return;
	}
	m_toasts.push(gui::widgets::ToastKind::Success, std::format("{} settings file(s) imported", *staged),
				  "Restart Owl Nest to apply them.");
}

void EditorLayer::offerCrashReports() {
	if (const auto reports = debug::pendingCrashReports(platform::getUserDirectory() / "crash_reports");
		!reports.empty())
		m_crashReportPrompt.open(reports);
}

void EditorLayer::handleCrashReportChoice(const panel::CrashReportPrompt::Choice iChoice) {
	switch (iChoice) {
		case panel::CrashReportPrompt::Choice::None:
			return;
		case panel::CrashReportPrompt::Choice::OpenFolder:
			std::ignore = platform::openFolder(m_crashReportPrompt.getSelected().folder);
			return;
		case panel::CrashReportPrompt::Choice::ReportIssue:
			platform::openExternalUrl(debug::crashIssueUrl(m_crashReportPrompt.getSelected(), panel::g_newIssueUrl));
			return;
		case panel::CrashReportPrompt::Choice::Close:
			for (const auto& report: m_crashReportPrompt.getReports()) debug::acknowledgeCrashReport(report);
			return;
	}
}

void EditorLayer::handleRecoveryChoice(const panel::RecoveryPrompt::Choice iChoice) {
	if (iChoice == panel::RecoveryPrompt::Choice::None)
		return;
	if (iChoice == panel::RecoveryPrompt::Choice::Discard) {
		OWL_INFO("Recovery: Autosaves discarded.")
		m_recovery.clear();
		m_recovery.setSuspended(false);
		return;
	}
	size_t failures = 0;
	Document* last = nullptr;
	for (const auto& entry: m_recoveryPrompt.getEntries()) {
		const auto snapshot = m_recovery.readSnapshot(entry);
		auto* doc = snapshot ? openDocumentForRecovery(entry) : nullptr;
		if (doc == nullptr || !doc->restoreRecoverySnapshot(*snapshot)) {
			OWL_ERROR("Recovery: Cannot restore '{}' ({}). Fix: copy its content by hand from the folder named below.",
					  entry.title, entry.originalPath.string())
			++failures;
			continue;
		}
		OWL_INFO("Recovery: Restored '{}' (autosave of {}), save it to keep the changes.", entry.title, entry.savedAt)
		last = doc;
	}
	if (failures > 0) {
		const auto kept = m_recovery.keepAside();
		OWL_WARN("Recovery: {} autosave(s) not restored, kept in '{}'.", failures, kept.string())
	} else {
		m_recovery.clear();
	}
	m_recovery.setSuspended(false);
	if (last != nullptr) {
		m_documents.setActive(last);
		last->requestFocus();
		syncActiveDocumentPanels();
	}
	refreshWindowTitle();
}

auto EditorLayer::openDocumentForRecovery(const RecoveryEntry& iEntry) -> Document* {
	const auto& path = iEntry.originalPath;
	const bool onDisk = !path.empty() && exists(path);
	if (iEntry.type == DocumentType::Scene) {
		if (onDisk)
			return loadOrOpenSceneDocument(path);
		auto doc = mkUniq<SceneDocument>();
		doc->onAttach(this);
		auto* scene = static_cast<SceneDocument*>(m_documents.add(std::move(doc)));
		scene->newScene(activeViewportSize());
		scene->setScenePath(path);
		return scene;
	}
	if (!onDisk) {
		OWL_WARN("Recovery: '{}' no longer exists.", path.string())
		return nullptr;
	}
	switch (iEntry.type) {
		case DocumentType::Code:
			openCodeFile(path);
			break;
		case DocumentType::NodeGraph:
			openNodeGraphFile(path);
			break;
		case DocumentType::Animation:
			openAnimationFile(path);
			break;
		case DocumentType::Tilemap:
			openTilemapFile(path);
			break;
		case DocumentType::Tileset:
			openTilesetFile(path);
			break;
		case DocumentType::Font:
			openFontFile(path);
			break;
		case DocumentType::ActionMap:
			openActionMapFile(path);
			break;
		case DocumentType::Image:
			openImageFile(path);
			break;
		case DocumentType::Mesh:
			openMeshFile(path);
			break;
		case DocumentType::Material:
			openMaterialFile(path);
			break;
		case DocumentType::Sound:
			openSoundFile(path);
			break;
		case DocumentType::Localisation:
			openLocalisationFile(path);
			break;
		case DocumentType::DataTable:
			openDataTableFile(path);
			break;
		case DocumentType::Dialogue:
			openDialogueFile(path);
			break;
		case DocumentType::Sequence:
			openSequenceFile(path);
			break;
		case DocumentType::HudTheme:
			openHudThemeFile(path);
			break;
		case DocumentType::Plugin:
			openPluginDocumentFile(path);
			break;
		case DocumentType::Scene:
			break;
	}
	return findDocument(iEntry.type, path);
}

void EditorLayer::saveProjectSession() {
	if (!m_project.isLoaded())
		return;
	ProjectSession session;
	const auto& dir = m_project.projectDirectory;
	for (const auto& doc: m_documents.list()) {
		if (!doc || doc->filePath().empty())
			continue;
		session.documents.push_back(ProjectSession::toStored(dir, doc->filePath()));
	}
	if (const auto* active = m_documents.getActive(); active != nullptr && !active->filePath().empty())
		session.activeDocument = ProjectSession::toStored(dir, active->filePath());
	if (const auto selected = getSelectedEntity(); activeSceneDocument() != nullptr && selected)
		session.selectedEntity = static_cast<uint64_t>(selected.getUUID());
	m_settings.setProjectSession(dir, session);
}

auto EditorLayer::restoreProjectSession() -> bool {
	const auto session = m_settings.getProjectSession(m_project.projectDirectory);
	if (!session || session->documents.empty())
		return false;
	const auto& dir = m_project.projectDirectory;
	size_t restored = 0;
	for (const auto& stored: session->documents) {
		const auto path = ProjectSession::resolve(dir, stored);
		if (!exists(path)) {
			OWL_WARN("Session: '{}' no longer exists, its tab is not reopened.", stored)
			continue;
		}
		if (const auto kind = classifyAsset(path); kind == AssetKind::Scene)
			std::ignore = loadOrOpenSceneDocument(path);
		else if (kind == AssetKind::Prefab || kind == AssetKind::Macro || kind == AssetKind::Replay ||
				 kind == AssetKind::Mesh)
			openCodeFile(path);
		else
			openAssetFile(path);
		++restored;
	}
	if (restored == 0)
		return false;
	// Drop the blank tab the editor starts with, now that the session filled the strip.
	std::vector<core::UUID> blanks;
	for (const auto& doc: m_documents.list()) {
		if (doc && doc->type() == DocumentType::Scene && doc->filePath().empty() && !doc->isDirty())
			blanks.push_back(doc->id());
	}
	if (blanks.size() < m_documents.size()) {
		for (const auto id: blanks) std::ignore = m_documents.remove(id);
	}
	Document* active = nullptr;
	if (!session->activeDocument.empty()) {
		const auto activePath = ProjectSession::resolve(dir, session->activeDocument);
		for (const auto& doc: m_documents.list()) {
			if (doc && doc->filePath() == activePath)
				active = doc.get();
		}
	}
	if (active == nullptr && !m_documents.empty())
		active = m_documents.list().back().get();
	m_documents.setActive(active);
	if (active != nullptr)
		active->requestFocus();
	syncActiveDocumentPanels();
	if (const auto* scene = activeSceneDocument();
		scene != nullptr && session->selectedEntity != 0 && scene->getEditorScene()) {
		if (const auto entity = scene->getEditorScene()->findEntityByUUID(core::UUID{session->selectedEntity}); entity)
			setSelectedEntity(entity);
	}
	OWL_INFO("Session: Reopened {} document(s) of project '{}'.", restored, m_project.name)
	return true;
}

void EditorLayer::createProject(const panel::NewProjectRequest& iRequest) {
	const auto& dir = iRequest.directory;
	if (iRequest.projectTemplate) {
		if (const auto created = createProjectFromTemplate(*iRequest.projectTemplate, dir, iRequest.name); !created) {
			OWL_ERROR("New Project: Cannot create '{}': {}.", dir.string(), describe(created.error()))
			return;
		}
	} else {
		std::error_code ec;
		create_directories(dir / "scenes", ec);
		Project project;
		project.name = iRequest.name;
		project.projectDirectory = dir;
		if (ec || !project.saveToFile(dir / "owl_project.yml")) {
			OWL_ERROR("New Project: Cannot create the project file in '{}'.", dir.string())
			return;
		}
	}
	requestProjectSwitch(dir);
}

auto EditorLayer::findDocument(const DocumentType iType, const std::filesystem::path& iPath) const -> Document* {
	for (const auto& doc: m_documents.list()) {
		if (doc && doc->type() == iType && doc->filePath() == iPath)
			return doc.get();
	}
	return nullptr;
}

}// namespace owl::nest
