/**
 * @file EditorLayerDocuments.cpp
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
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace owl::nest {

void EditorLayer::renderDocumentTabMenu(Document& ioDocument) {
	if (!ImGui::BeginPopupContextItem("##tabMenu"))
		return;
	const auto path = ioDocument.filePath();
	gui::widgets::menuHeader(ioDocument.title().c_str(), path.empty() ? "Unsaved" : nullptr);
	const auto saveKey = getActionShortcut("scene.save");
	if (gui::widgets::menuItem({.glyph = gui::icon::save, .label = "Save", .shortcut = saveKey.c_str()})) {
		m_documents.setActive(&ioDocument);
		saveActiveDocument();
	}
	ImGui::Separator();
	const auto closeKey = getActionShortcut("doc.close");
	if (gui::widgets::menuItem({.glyph = gui::icon::x, .label = "Close", .shortcut = closeKey.c_str()}))
		requestCloseDocument(ioDocument.id());
	if (gui::widgets::menuItem({.label = "Close Others", .enabled = m_documents.list().size() > 1})) {
		for (const auto& doc: m_documents.list()) {
			if (doc && doc.get() != &ioDocument)
				requestCloseDocument(doc->id());
		}
	}
	ImGui::Separator();
	if (gui::widgets::menuItem(
				{.glyph = gui::icon::folderSearch, .label = "Reveal in Content Browser", .enabled = !path.empty()})) {
		m_contentBrowser.reveal(path);
		ImGui::SetWindowFocus(panelWindow::contentBrowser);
	}
	if (gui::widgets::menuItem({.glyph = gui::icon::clipboardCopy, .label = "Copy Path", .enabled = !path.empty()}))
		ImGui::SetClipboardText(path.string().c_str());
	ImGui::EndPopup();
}

void EditorLayer::openAssetFromInspector(const std::filesystem::path& iPath, const uint32_t iLine) {
	const auto request = [this, iLine](const std::filesystem::path& iAbsolute) -> void {
		if (iLine > 0)
			m_deferredOpenLines[iAbsolute] = iLine;
		requestDeferredOpen(iAbsolute);
	};
	for (const auto& [title, assetsPath]: app::Application::get().getAssetDirectories()) {
		if (const auto candidate = assetsPath / iPath; exists(candidate)) {
			request(candidate);
			return;
		}
	}
	if (exists(iPath))
		request(iPath);
	else
		OWL_ERROR("Editor: Cannot open '{}', it is in no asset folder.", iPath.string())
}

void EditorLayer::closeDocument(const core::UUID iId) {
	const bool wasActive = (m_documents.getActive() != nullptr && m_documents.getActive()->id() == iId);
	if (!m_documents.remove(iId))
		return;
	if (m_documents.empty())
		ensureActiveSceneDocument();
	if (wasActive || m_documents.getActive() != nullptr)
		syncActiveDocumentPanels();
}

void EditorLayer::requestCloseDocument(const core::UUID iId) {
	const auto* doc = m_documents.find(iId);
	if (doc == nullptr)
		return;
	if (doc->isDirty()) {
		m_pendingCloseDocId = iId;
		m_openCloseDocModal = true;
	} else {
		m_deferredCloseIds.push_back(iId);
	}
}

void EditorLayer::requestCloseActiveDocument() {
	if (const auto* doc = m_documents.getActive(); doc != nullptr)
		requestCloseDocument(doc->id());
}

void EditorLayer::renderSnapStepPopup() {
	const auto* doc = activeSceneDocument();
	const auto& scene = doc != nullptr ? doc->getActiveScene() : shared<scene::Scene>{};
	const bool hasTilemap =
			scene && scene->view<scene::component::Tilemap>().begin() != scene->view<scene::component::Tilemap>().end();

	if (hasTilemap && m_settings.snapAutoFromTilemap) {
		ImGui::TextDisabled("Snap step (× cell size)");
		ImGui::Separator();
		struct Preset {
			const char* label;
			float value;
		};
		constexpr std::array presets{Preset{"1/4 cell", 0.25f}, Preset{"1/2 cell", 0.5f}, Preset{"1 cell", 1.f},
									 Preset{"2 cells", 2.f},    Preset{"5 cells", 5.f},   Preset{"10 cells", 10.f}};
		for (const auto& p: presets) {
			const bool selected = std::abs(m_settings.snapMultiplier - p.value) < 0.0001f;
			if (ImGui::MenuItem(p.label, nullptr, selected)) {
				m_settings.snapMultiplier = p.value;
				ImGui::CloseCurrentPopup();
			}
		}
	} else {
		ImGui::TextDisabled("Snap step (world units)");
		ImGui::Separator();
		struct Preset {
			const char* label;
			float value;
		};
		constexpr std::array presets{Preset{"0.25", 0.25f}, Preset{"0.5", 0.5f}, Preset{"1", 1.f}, Preset{"5", 5.f},
									 Preset{"10", 10.f}};
		for (const auto& p: presets) {
			const bool selected = std::abs(m_settings.snapStep - p.value) < 0.0001f;
			if (ImGui::MenuItem(p.label, nullptr, selected)) {
				m_settings.snapStep = p.value;
				ImGui::CloseCurrentPopup();
			}
		}
	}
}

void EditorLayer::renderCloseDocumentModal() {
	if (m_openCloseDocModal) {
		ImGui::OpenPopup("Close Unsaved Document?");
		m_openCloseDocModal = false;
	}
	if (ImGui::BeginPopupModal("Close Unsaved Document?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
		if (const auto* doc = m_documents.find(m_pendingCloseDocId); doc != nullptr) {
			ImGui::Text("'%s' has unsaved changes.", doc->title().c_str());
			ImGui::Spacing();
			if (gui::widgets::button("Discard changes", {.glyph = gui::icon::trash2,
														 .label = "Discard changes",
														 .width = ImGui::GetFontSize() * 9.f})) {
				const auto id = m_pendingCloseDocId;
				m_pendingCloseDocId = core::UUID{0};
				ImGui::CloseCurrentPopup();
				m_deferredCloseIds.push_back(id);
			}
			ImGui::SameLine();
			if (gui::widgets::button("Cancel",
									 {.glyph = gui::icon::x, .label = "Cancel", .width = ImGui::GetFontSize() * 7.f})) {
				m_pendingCloseDocId = core::UUID{0};
				ImGui::CloseCurrentPopup();
			}
		} else {
			m_pendingCloseDocId = core::UUID{0};
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	}
}

void EditorLayer::deleteSelection() {
	if (getState() != State::Edit || m_documents.getActive() != activeSceneDocument())
		return;
	const auto ent = getSelectedEntity();
	if (!ent)
		return;
	const auto entity = static_cast<int64_t>(static_cast<uint64_t>(ent.getUUID()));
	if (auto& points = gui::component::getSplineSelection(); points.entity == ent.getUUID() && !points.points.empty()) {
		std::ignore = execute("spline.delete_points",
							  {{"entity", entity}, {"points", commands::formatIndices(points.points)}},
							  commands::CommandSource::Gesture);
		points.clear();
		return;
	}
	if (auto& vertices = gui::component::getWalkAreaSelection();
		vertices.entity == ent.getUUID() && !vertices.vertices.empty()) {
		std::ignore = execute("walk.delete_vertices",
							  {{"entity", entity}, {"vertices", commands::formatWalkVertices(vertices.vertices)}},
							  commands::CommandSource::Gesture);
		vertices.clear();
		return;
	}
	if (m_sceneHierarchy.getSelectedIds().size() > 1) {
		m_sceneHierarchy.deleteSelection();
		return;
	}
	setSelectedEntity({});
	std::ignore = execute("entity.delete", {{"entity", entity}}, commands::CommandSource::Gesture);
}

void EditorLayer::cycleDocument(const bool iForward) {
	const auto& docs = m_documents.list();
	if (docs.size() < 2)
		return;
	auto* current = m_documents.getActive();
	for (size_t i = 0; i < docs.size(); ++i) {
		if (docs[i].get() != current)
			continue;
		m_documents.setActive(docs[(i + (iForward ? 1 : docs.size() - 1)) % docs.size()].get());

		syncActiveDocumentPanels();
		return;
	}
}

}// namespace owl::nest
