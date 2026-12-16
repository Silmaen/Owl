/**
 * @file NodeGraphDocument.cpp
 * @author Silmaen
 * @date 24/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "NodeGraphDocument.h"

#include "../commands/NodeGraphCommands.h"
#include "EditorLayer.h"
#include "core/Log.h"

#include <gui/IconFont.h>
#include <gui/widgets/IconButton.h>
#include <gui/widgets/Menu.h>
#include <gui/widgets/NodeCanvasSerializer.h>

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wreserved-identifier")
#include <imgui.h>
#include <imgui_internal.h>
OWL_DIAG_POP

#include <cstdint>
#include <format>
#include <optional>
#include <tuple>
#include <vector>

namespace owl::nest {

auto isGraphSnapOn(const EditorLayer* iEditor) -> bool {
	return iEditor != nullptr && iEditor->getSettings().graphSnap;
}

void graphSnapButton(EditorLayer* ioEditor) {
	if (ioEditor == nullptr)
		return;
	auto& settings = ioEditor->getSettings();
	if (gui::widgets::iconButton("##graphSnap", {.glyph = gui::icon::magnet,
												 .tooltip = "Snap to Grid",
												 .description = "Nodes and waypoints land on the grid when moved.",
												 .selected = settings.graphSnap}))
		settings.graphSnap = !settings.graphSnap;
}

NodeGraphDocument::NodeGraphDocument() = default;

NodeGraphDocument::~NodeGraphDocument() = default;

auto NodeGraphDocument::title() const -> std::string {
	if (!m_path.empty())
		return m_path.stem().string();
	return "Untitled";
}

auto NodeGraphDocument::isDirty() const -> bool {
	return gui::widgets::NodeCanvasSerializer::serializeToString(m_canvas) != m_savedSnapshot;
}

auto NodeGraphDocument::recoverySnapshot() const -> std::optional<std::string> {
	return gui::widgets::NodeCanvasSerializer::serializeToString(m_canvas);
}

auto NodeGraphDocument::restoreRecoverySnapshot(const std::string& iSnapshot) -> bool {
	if (!gui::widgets::NodeCanvasSerializer::deserializeFromString(m_canvas, iSnapshot)) {
		OWL_WARN("Recovery: Cannot restore the autosave of graph '{}'.", title())
		return false;
	}
	return true;
}

void NodeGraphDocument::onAttach(EditorLayer* iEditor) {
	mp_editorLayer = iEditor;
	// A derived graph replaces this menu with its own in `onCanvasReady`.
	m_canvas.setOnContextMenu([this](const std::optional<core::UUID> iNode) -> void {
		m_contextNode = iNode;
		m_openContextMenu = true;
	});
	// The canvas applied the gesture while it was dragged: put the link back, then run the command that does it.
	m_canvas.setOnLinkWaypointsChanged([this](const core::UUID iLink, const std::vector<math::vec2f>& iBefore) -> void {
		const auto* link = m_canvas.findLink(iLink);
		if (link == nullptr || mp_editorLayer == nullptr)
			return;
		std::string points;
		for (const auto& point: link->waypoints) points += std::format("{},{};", point.x(), point.y());
		m_canvas.setLinkWaypoints(iLink, iBefore);
		std::ignore = runCommand("nodegraph.set_link_waypoints",
								 {{"link", std::to_string(static_cast<uint64_t>(iLink))}, {"points", points}});
	});
	m_canvas.setLinkColorsEnabled(true);
	m_canvas.setOnLinkColorChanged([this](const core::UUID iLink, const std::string& iBefore) -> void {
		const auto* link = m_canvas.findLink(iLink);
		if (link == nullptr || mp_editorLayer == nullptr)
			return;
		const auto color = link->color;
		m_canvas.setLinkColor(iLink, iBefore);
		std::ignore = runCommand("nodegraph.set_link_color",
								 {{"link", std::to_string(static_cast<uint64_t>(iLink))}, {"color", color}});
	});
	onCanvasReady();
	m_savedSnapshot = gui::widgets::NodeCanvasSerializer::serializeToString(m_canvas);
}

auto NodeGraphDocument::setLinkWaypoints(const core::UUID iLink, const std::vector<math::vec2f>& iWaypoints) -> bool {
	const auto* link = m_canvas.findLink(iLink);
	if (link == nullptr || link->waypoints == iWaypoints)
		return false;
	const auto before = link->waypoints;
	m_canvas.setLinkWaypoints(iLink, iWaypoints);
	m_undoManager.push(mkUniq<commands::SetLinkWaypointsCommand>(*m_canvas.findLink(iLink), before));
	return true;
}

auto NodeGraphDocument::setLinkColor(const core::UUID iLink, const std::string& iColor) -> bool {
	const auto* link = m_canvas.findLink(iLink);
	if (link == nullptr || link->color == iColor)
		return false;
	const auto before = link->color;
	m_canvas.setLinkColor(iLink, iColor);
	m_undoManager.push(mkUniq<commands::SetLinkColorCommand>(*m_canvas.findLink(iLink), before));
	return true;
}

auto NodeGraphDocument::runCommand(const std::string_view iName, commands::CommandArgs iArgs) -> bool {
	if (mp_editorLayer == nullptr)
		return false;
	iArgs.set("path", m_path.generic_string());
	return mp_editorLayer->execute(iName, iArgs, commands::CommandSource::Gesture).has_value();
}

void NodeGraphDocument::onDetach() { mp_editorLayer = nullptr; }

void NodeGraphDocument::onUpdate([[maybe_unused]] const core::Timestep& iTimeStep) {
	// No per-frame update — the canvas is a pure UI widget.
}

void NodeGraphDocument::onEvent([[maybe_unused]] event::Event& ioEvent) {
	// ImGui consumes its own events; nothing to dispatch at the document level.
}

void NodeGraphDocument::onImGuiRender() {
	const auto winTitle = documentWindowTitle(DocumentType::NodeGraph, title(), static_cast<uint64_t>(id()));

	ImGuiWindowFlags flags = ImGuiWindowFlags_NoCollapse;
	if (isDirty())
		flags |= ImGuiWindowFlags_UnsavedDocument;

	if (const auto dockspaceId = ImGui::GetID("OwlDockSpace");
		const auto* centralNode = ImGui::DockBuilderGetCentralNode(dockspaceId))
		ImGui::SetNextWindowDockID(centralNode->ID, ImGuiCond_FirstUseEver);

	const bool wantFocus = consumeFocusRequest();
	if (wantFocus)
		ImGui::SetNextWindowFocus();
	const bool open = ImGui::Begin(winTitle.c_str(), &m_pOpen, flags);
	if (mp_editorLayer != nullptr)
		mp_editorLayer->renderDocumentTabMenu(*this);
	if (wantFocus)
		ImGui::SetWindowFocus();
	if (open) {
		const bool windowFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
		if (windowFocused && ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) {
			std::ignore = save();
		}
		m_canvas.setSnapToGrid(isGraphSnapOn(mp_editorLayer));
		m_canvas.onRender();
		renderContextMenu();
	}
	ImGui::End();
}

void NodeGraphDocument::renderContextMenu() {
	if (m_openContextMenu) {
		ImGui::OpenPopup("##nodeGraphMenu");
		m_openContextMenu = false;
	}
	if (!ImGui::BeginPopup("##nodeGraphMenu"))
		return;
	if (const auto* node = m_contextNode.has_value() ? m_canvas.findNode(*m_contextNode) : nullptr; node != nullptr) {
		gui::widgets::menuHeader(node->title.c_str(), "Node");
		if (gui::widgets::menuItem({.glyph = gui::icon::trash2, .label = "Delete Node", .danger = true}))
			m_canvas.removeNode(*m_contextNode);
	} else {
		gui::widgets::menuHeader(title().c_str(), "Graph");
		if (gui::widgets::menuItem({.glyph = gui::icon::maximize2, .label = "Fit to Content"}))
			m_canvas.requestFitToContent();
	}
	ImGui::EndPopup();
}

auto NodeGraphDocument::fileContent() const -> std::optional<std::string> {
	return gui::widgets::NodeCanvasSerializer::serializeToString(m_canvas);
}

void NodeGraphDocument::onSaved([[maybe_unused]] const std::filesystem::path& iPath) {
	m_savedSnapshot = gui::widgets::NodeCanvasSerializer::serializeToString(m_canvas);
}

auto NodeGraphDocument::loadFromFile(const std::filesystem::path& iPath) -> bool {
	if (!gui::widgets::NodeCanvasSerializer::deserializeFromFile(m_canvas, iPath)) {
		OWL_CORE_ERROR("NodeGraphDocument: Failed to load '{}'.", iPath.string())
		return false;
	}
	m_path = iPath;
	m_savedSnapshot = gui::widgets::NodeCanvasSerializer::serializeToString(m_canvas);
	return true;
}

}// namespace owl::nest
