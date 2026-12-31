/**
 * @file EditorLayerAssets.cpp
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

void EditorLayer::packScene() {
	if (const auto* doc = activeSceneDocument(); doc != nullptr)
		m_packager.packScene(doc->filePath());
}

void EditorLayer::packGame() {
	if (m_asyncProgress.isActive()) {
		OWL_CORE_WARN("Editor: Cannot pack the game while another operation runs.")
		return;
	}
	if (m_project.isLoaded())
		m_packager.open();
}

void EditorLayer::instantiatePrefab(const std::filesystem::path& iPrefabPath, const std::string& iAssetRelativePath) {
	auto* doc = activeSceneDocument();
	if (doc == nullptr || doc->state() != SceneDocument::State::Edit || !doc->getActiveScene())
		return;
	commands::CommandArgs args{{"path", iPrefabPath.string()}};
	if (!iAssetRelativePath.empty())
		args.set("asset_path", iAssetRelativePath);
	if (const auto result = execute("prefab.instantiate", args, commands::CommandSource::Gesture); result)
		setSelectedEntity(doc->getActiveScene()->findEntityByUUID(result->entity));
}

void EditorLayer::placeMesh(const std::filesystem::path& iMeshPath, const std::string& iAssetRelativePath,
							const std::optional<math::vec3>& iPosition) {
	auto* doc = activeSceneDocument();
	if (doc == nullptr || doc->state() != SceneDocument::State::Edit || !doc->getActiveScene())
		return;
	const auto& layers = appRenderer().getRenderStack().getLayers();
	const auto meshLayer = std::ranges::find_if(layers, [](const shared<renderer::RenderLayer>& iLayer) -> bool {
		return std::string_view{iLayer->getTypeKey()} == "RendererMesh";
	});
	if (meshLayer == layers.end()) {
		m_pendingMesh = PendingMesh{.path = iMeshPath, .assetPath = iAssetRelativePath, .position = iPosition};
		m_openMeshLayerModal = true;
		return;
	}
	createMeshEntity(iMeshPath, iAssetRelativePath, iPosition,
					 meshLayer == layers.begin() ? std::string{} : (*meshLayer)->getName());
}

void EditorLayer::createMeshEntity(const std::filesystem::path& iMeshPath, const std::string& iAssetRelativePath,
								   const std::optional<math::vec3>& iPosition, const std::string& iLayer) {
	auto* doc = activeSceneDocument();
	if (doc == nullptr || doc->state() != SceneDocument::State::Edit || !doc->getActiveScene())
		return;
	commands::CommandArgs args{{"path", iMeshPath.string()}};
	if (!iAssetRelativePath.empty())
		args.set("asset_path", iAssetRelativePath);
	if (iPosition)
		args.set("translation", *iPosition);
	if (!iLayer.empty())
		args.set("layer", iLayer);
	if (const auto result = execute("mesh.create", args, commands::CommandSource::Gesture); result)
		setSelectedEntity(doc->getActiveScene()->findEntityByUUID(result->entity));
}

void EditorLayer::renderMeshLayerModal() {
	static constexpr auto kTitle = "No Mesh Layer";
	static constexpr auto kLayerName = "mesh_world";
	if (m_openMeshLayerModal) {
		ImGui::OpenPopup(kTitle);
		m_openMeshLayerModal = false;
	}
	if (!ImGui::BeginPopupModal(kTitle, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
		return;
	if (!m_pendingMesh) {
		ImGui::CloseCurrentPopup();
		ImGui::EndPopup();
		return;
	}
	ImGui::Text("No RendererMesh layer of the render stack draws '%s'.",
				m_pendingMesh->path.filename().string().c_str());
	const auto projectLayer = std::ranges::find_if(m_project.rendererStack.entries, [](const auto& iEntry) -> bool {
		return iEntry.typeKey == "RendererMesh";
	});
	const bool disabledInScene = projectLayer != m_project.rendererStack.entries.end();
	if (disabledInScene)
		ImGui::TextDisabled("The project layer '%s' is disabled in this scene (Scene Settings).",
							projectLayer->name.c_str());
	else
		ImGui::TextDisabled("The layer is added to the project settings, after the first layer.");
	ImGui::Spacing();
	const float width = ImGui::GetFontSize() * 9.f;
	if (!disabledInScene &&
		gui::widgets::button("Add the layer", {.glyph = gui::icon::layers, .label = "Add the layer", .width = width})) {
		const auto pending = *m_pendingMesh;
		m_pendingMesh.reset();
		ImGui::CloseCurrentPopup();
		const commands::CommandArgs args{{"type", std::string{"RendererMesh"}}, {"name", std::string{kLayerName}}};
		if (const auto added = execute("project.add_render_layer", args, commands::CommandSource::Gesture); added)
			createMeshEntity(pending.path, pending.assetPath, pending.position, kLayerName);
		else
			m_toasts.push(gui::widgets::ToastKind::Error, "Mesh layer not added", added.error().message);
	}
	if (!disabledInScene)
		ImGui::SameLine();
	if (gui::widgets::button("Place anyway", {.glyph = gui::icon::plus, .label = "Place anyway", .width = width})) {
		const auto pending = *m_pendingMesh;
		m_pendingMesh.reset();
		ImGui::CloseCurrentPopup();
		createMeshEntity(pending.path, pending.assetPath, pending.position, {});
	}
	ImGui::SameLine();
	if (gui::widgets::button("Cancel",
							 {.glyph = gui::icon::x, .label = "Cancel", .width = ImGui::GetFontSize() * 7.f})) {
		m_pendingMesh.reset();
		ImGui::CloseCurrentPopup();
	}
	ImGui::EndPopup();
}

void EditorLayer::onContextualHelp() {
	static const std::unordered_map<std::string, std::string> kComponentToPage = {
			{"Transform", "scene"},
			{"Hierarchy", "scene"},
			{"Visibility", "scene"},
			{"Tag", "scene"},
			{"PhysicBody", "physics"},
			{"Trigger", "scene"},
			{"LuaScript", "scripting"},
			{"NativeScript", "scripting"},
			{"Camera", "scene"},
			{"SoundSource", "sound"},
			{"SoundListener", "sound"},
			{"ReverbZone", "sound"},
			{"AdaptiveMusic", "sound"},
			{"SpriteRenderer", "renderer"},
			{"AnimatedSpriteRenderer", "renderer"},
			{"Isometric Object", "renderer"},
			{"CircleRenderer", "renderer"},
			{"MeshRenderer", "renderer"},
			{"Light", "renderer"},
			{"Light2D", "renderer"},
			{"BackgroundTexture", "renderer"},
			{"Text", "renderer"},
			{"Player", "scene"},
			{"PrefabLink", "scene"},
			{"EntityLink", "scene"},
			{"Canvas", "editor_hud"},
			{"UiRect", "editor_hud"},
			{"UiText", "editor_hud"},
			{"UiImage", "editor_hud"},
			{"UiButton", "editor_hud"},
			{"UiCheckbox", "editor_hud"},
			{"UiDropdown", "editor_hud"},
			{"UiPanel", "editor_hud"},
			{"UiProgressBar", "editor_hud"},
			{"UiSlider", "editor_hud"},
			{"UiWindow", "editor_hud"},
			{"UiLayout", "editor_hud"},
			{"UiTooltip", "editor_hud"},
			{"UiToolCursor", "editor_hud"},
			{"HudMarker", "editor_hud"},
			{"UiFocus", "editor_hud"},
			{"UiScrollView", "editor_hud"},
			{"UiList", "editor_hud"},
			{"UiTable", "editor_hud"},
			{"UiTree", "editor_hud"},
			{"UiDragDrop", "editor_hud"},
			{"UiPlot", "editor_hud"},
			{"UiLine", "editor_hud"},
	};
	const auto& hovered = panel::SceneHierarchy::lastHoveredComponentName();
	if (const auto it = kComponentToPage.find(hovered); it != kComponentToPage.end()) {
		m_helpPanel.open(it->second);
		return;
	}
	m_helpPanel.open();
}

}// namespace owl::nest
