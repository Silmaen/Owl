/**
 * @file EditorHotReload.cpp
 * @author Silmaen
 * @date 08/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "EditorLayer.h"

#include "commands/ExtensionCommands.h"
#include "document/SceneDocument.h"

#include <app/Application.h>
#include <app/EngineContext.h>
#include <data/assets/AssetSearchPaths.h>
#include <input/ActionMap.h>
#include <network/Match.h>
#include <platform/FileWatcher.h>
#include <scene/Tileset.h>

#include <filesystem>
#include <string>
#include <tuple>
#include <utility>

namespace owl::nest {

void EditorLayer::applyProjectToEngine(const std::string& iPreviousMappings) {
	auto& context = app::Application::get().getEngineContext();
	context.setSimulationSettings(m_project.simulation);
	script::ScriptEngine::setGcSettings(m_project.scriptGc);
	context.setAutosaveSettings(m_project.autosave);
	context.setNetworkRules(m_project.network);
	context.setNetworkGame(m_project.name, network::getVersionNumber(m_project.getGameVersion()));
	context.setDefaultHud(m_project.defaultHud);
	context.setDefaultHudTheme(m_project.defaultHudTheme);
	context.setModScreen(m_project.modScreen);
	app::Application::get().getExtensions().setRefusedPermissions(m_project.refusedModPermissions);
	if (app::Application::get().getExtensions().areNativePluginsAllowed() != m_project.allowNativePlugins)
		mountProjectExtensions();
	if (m_project.gamepadMappings != iPreviousMappings)
		std::ignore = m_project.loadGamepadMappings();
}

void EditorLayer::reloadProjectFromDisk() {
	Project reloaded;
	const auto file = m_project.projectDirectory / "owl_project.yml";
	if (!reloaded.loadFromFile(file)) {
		OWL_WARN("HotReload: '{}' cannot be read, the settings in use are kept.", file.string())
		return;
	}
	// The editor's own save writes the settings it holds: nothing to take in.
	if (reloaded.toYaml() == m_project.toYaml())
		return;
	const auto previousMappings = m_project.gamepadMappings;
	m_project = std::move(reloaded);
	applyProjectToEngine(previousMappings);
	syncActiveDocumentPanels();
	OWL_INFO("HotReload: '{}' reloaded, the renderer stack and the project settings are those of the file.",
			 file.string())
}

void EditorLayer::reloadActionMapFromDisk() const {
	if (!app::Application::get().getEngineContext().loadActionMap(m_project.projectDirectory)) {
		OWL_WARN("HotReload: '{}' changed but cannot be read, the actions in use are kept.",
				 std::string{input::ActionMap::fileName})
		return;
	}
	OWL_INFO("HotReload: '{}' reloaded.", std::string{input::ActionMap::fileName})
}

void EditorLayer::onAssetFileChanged(const std::filesystem::path& iFile) {
	OWL_PROFILE_FUNCTION()

	if (m_project.isLoaded() && platform::isSameFile(iFile.parent_path(), m_project.projectDirectory)) {
		if (iFile.filename() == "owl_project.yml")
			reloadProjectFromDisk();
		else if (iFile.filename() == input::ActionMap::fileName)
			reloadActionMapFromDisk();
	}
	const auto extension = iFile.extension().string();
	if (m_project.isLoaded() &&
		data::assets::isInDirectory(iFile, commands::getExtensionsFolder(m_project.projectDirectory)))
		mountProjectExtensions();
	if (extension == scene::Tileset::fileExtension())
		onTilesetSaved(iFile);
	for (const auto& docPtr: m_documents.list()) {
		if (!docPtr || docPtr->type() != DocumentType::Scene)
			continue;
		auto* sceneDoc = static_cast<SceneDocument*>(docPtr.get());
		if (extension == ".owl") {
			if (!sceneDoc->filePath().empty() && platform::isSameFile(sceneDoc->filePath(), iFile))
				static_cast<void>(sceneDoc->reloadFromDisk(activeViewportSize()));
			continue;
		}
		const auto& active = sceneDoc->getActiveScene();
		if (active)
			static_cast<void>(active->onAssetFileChanged(iFile));
		if (const auto& edited = sceneDoc->getEditorScene(); edited && edited != active)
			static_cast<void>(edited->onAssetFileChanged(iFile));
	}
}

}// namespace owl::nest
