/**
 * @file EditorLayerCallbacks.cpp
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

void EditorLayer::bindDataTableCallbacks() {
	m_contentBrowser.setDataTableOpenCallback(
			[this](const std::filesystem::path& iPath) -> void { openDataTableFile(iPath); });
	m_contentBrowser.setDataTableCreateCallback([this](const std::filesystem::path& iPath) -> void {
		runCommandFromUi("table.create", {{"path", iPath.string()}}, commands::CommandSource::Gesture);
		openDataTableFile(iPath);
	});
}

void EditorLayer::bindHudThemeCallbacks() {
	m_contentBrowser.setHudThemeOpenCallback(
			[this](const std::filesystem::path& iPath) -> void { openHudThemeFile(iPath); });
	m_contentBrowser.setHudThemeCreateCallback([this](const std::filesystem::path& iPath) -> void {
		runCommandFromUi("theme.create", {{"path", iPath.string()}}, commands::CommandSource::Gesture);
		openHudThemeFile(iPath);
	});
}

void EditorLayer::bindDialogueCallbacks() {
	m_contentBrowser.setDialogueOpenCallback(
			[this](const std::filesystem::path& iPath) -> void { openDialogueFile(iPath); });
	m_contentBrowser.setDialogueCreateCallback([this](const std::filesystem::path& iPath) -> void {
		runCommandFromUi("dialogue.create", {{"path", iPath.string()}}, commands::CommandSource::Gesture);
		openDialogueFile(iPath);
	});
}

void EditorLayer::bindSequenceCallbacks() {
	m_contentBrowser.setSequenceOpenCallback(
			[this](const std::filesystem::path& iPath) -> void { openSequenceFile(iPath); });
	m_contentBrowser.setSequenceCreateCallback([this](const std::filesystem::path& iPath) -> void {
		runCommandFromUi("sequence.create", {{"path", iPath.string()}}, commands::CommandSource::Gesture);
		openSequenceFile(iPath);
	});
	m_contentBrowser.setBehaviourTreeCreateCallback([this](const std::filesystem::path& iPath) -> void {
		runCommandFromUi("bt.create", {{"path", iPath.string()}}, commands::CommandSource::Gesture);
		openNodeGraphFile(iPath);
	});
}

void EditorLayer::bindContentBrowserCallbacks() {
	m_contentBrowser.attach();
	gui::component::setOpenAssetHandler(
			[this](const std::filesystem::path& iPath) -> void { openAssetFromInspector(iPath); });
	gui::component::setEditInGraphHandler(
			[this](const std::string& iFunction) -> void { editHandlerInGraph(iFunction); });
	gui::component::setOpenAssetAtLineHandler([this](const std::filesystem::path& iPath, const uint32_t iLine) -> void {
		openAssetFromInspector(iPath, iLine);
	});
	m_contentBrowser.setSceneOpenCallback([this](const std::filesystem::path& iPath) -> void { openScene(iPath); });
	m_contentBrowser.setPackageSettingsCallback([this]() -> std::optional<data::assets::pack::ExportSettings> {
		if (!m_project.isLoaded())
			return std::nullopt;
		return m_project.makeExportSettings({}, app::Application::get().getWorkingDirectory());
	});
	m_contentBrowser.setCodeOpenCallback([this](const std::filesystem::path& iPath) -> void { openCodeFile(iPath); });
	m_contentBrowser.setNodeGraphOpenCallback(
			[this](const std::filesystem::path& iPath) -> void { openNodeGraphFile(iPath); });
	m_contentBrowser.setAnimationOpenCallback(
			[this](const std::filesystem::path& iPath) -> void { openAnimationFile(iPath); });
	m_contentBrowser.setTilemapOpenCallback(
			[this](const std::filesystem::path& iPath) -> void { openTilemapFile(iPath); });
	m_contentBrowser.setTilesetOpenCallback(
			[this](const std::filesystem::path& iPath) -> void { openTilesetFile(iPath); });
	m_contentBrowser.setActionMapOpenCallback(
			[this](const std::filesystem::path& iPath) -> void { openActionMapFile(iPath); });
	m_contentBrowser.setFontOpenCallback([this](const std::filesystem::path& iPath) -> void { openFontFile(iPath); });
	m_contentBrowser.setImageOpenCallback([this](const std::filesystem::path& iPath) -> void { openImageFile(iPath); });
	m_contentBrowser.setMeshPlaceCallback([this](const std::filesystem::path& iPath) -> void { placeMesh(iPath); });
	m_contentBrowser.setMeshOpenCallback([this](const std::filesystem::path& iPath) -> void { openMeshFile(iPath); });
	m_contentBrowser.setMaterialOpenCallback(
			[this](const std::filesystem::path& iPath) -> void { openMaterialFile(iPath); });
	m_contentBrowser.setMaterialCreateCallback([this](const std::filesystem::path& iPath) -> void {
		runCommandFromUi("material.create", {{"path", iPath.string()}}, commands::CommandSource::Gesture);
		openMaterialFile(iPath);
	});
	m_contentBrowser.setMaterialGraphCreateCallback([this](const std::filesystem::path& iPath) -> void {
		runCommandFromUi("material.create", {{"path", iPath.string()}, {"graph", true}},
						 commands::CommandSource::Gesture);
		openMaterialFile(iPath);
	});
	m_contentBrowser.setLocalisationOpenCallback(
			[this](const std::filesystem::path& iPath) -> void { openLocalisationFile(iPath); });
	m_contentBrowser.setSoundOpenCallback([this](const std::filesystem::path& iPath) -> void { openSoundFile(iPath); });
	bindDataTableCallbacks();
	bindHudThemeCallbacks();
	bindDialogueCallbacks();
	bindSequenceCallbacks();
	m_contentBrowser.setSoundCreateCallback([this](const std::filesystem::path& iPath) -> void {
		runCommandFromUi("sound.create", {{"path", iPath.string()}}, commands::CommandSource::Gesture);
		openSoundFile(iPath);
	});
	m_contentBrowser.setMacroRunCallback([this](const std::filesystem::path& iPath) -> void {
		runCommandFromUi("macro.run", {{"path", iPath.string()}}, commands::CommandSource::Gesture);
	});
	m_contentBrowser.setReplayPlayCallback(
			[this](const std::filesystem::path& iPath) -> void { playReplayFile(iPath); });
	bindScriptCallbacks();
	m_contentBrowser.setCommandCallback([this](const std::string& iName, const commands::CommandArgs& iArgs) -> bool {
		const auto result = execute(iName, iArgs, commands::CommandSource::Gesture);
		if (!result)
			m_toasts.push(gui::widgets::ToastKind::Error, std::format("{} failed", iName), result.error().message);
		return result.has_value();
	});
	m_contentBrowser.setImportSettingsCallback(
			[this](const std::filesystem::path& iPath) -> void { m_assetImport.show(iPath); });
}

void EditorLayer::bindScriptCallbacks() {
	m_plugins.setContextProvider([this]() -> commands::CommandContext { return makeCommandContext(); });
	m_plugins.setSelectionProvider([this]() -> core::UUID {
		const auto selected = getSelectedEntity();
		return activeSceneDocument() != nullptr && selected ? selected.getUUID() : core::UUID{0};
	});
	m_contentBrowser.setPluginImporters(
			[this](const std::filesystem::path& iPath) -> std::string {
				const auto* importer = m_plugins.findImporter(iPath);
				return importer != nullptr ? importer->title : std::string{};
			},
			[this](const std::filesystem::path& iPath) -> void {
				runCommandFromUi("asset.import", {{"path", iPath.string()}}, commands::CommandSource::Gesture);
			});
	m_contentBrowser.setEditorScriptRunCallback(
			[this](const std::filesystem::path& iPath) -> void { m_consolePanel.runEditorScript(iPath); });
	m_contentBrowser.setMacroExportCallback([this](const std::filesystem::path& iPath) -> void {
		const auto macro = commands::Macro::load(iPath);
		if (!macro) {
			m_toasts.push(gui::widgets::ToastKind::Error, "Export to Lua failed", macro.error().message);
			return;
		}
		auto target = iPath;
		target.replace_extension(".lua");
		for (uint32_t counter = 2; exists(target); ++counter)
			target = iPath.parent_path() / std::format("{}_{}.lua", iPath.stem().string(), counter);
		if (!platform::writeFileAtomic(target, session::LuaConsole::macroToLua(macro->getLines(), m_commands))) {
			m_toasts.push(gui::widgets::ToastKind::Error, "Export to Lua failed", target.string());
			return;
		}
		openAssetFile(target);
	});
}

}// namespace owl::nest
