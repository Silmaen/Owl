/**
 * @file VisualScriptDocumentView.cpp
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "VisualScriptDocument.h"
#include "VisualScriptDocumentSupport.h"

#include "../SnapshotCommand.h"

#include "EditorLayer.h"
#include "codeEditor/LanguageDefinitions.h"
#include "core/Log.h"
#include "external/imgui_text_edit.h"

#include <app/Application.h>
#include <data/assets/pack/ExtensionRegistry.h>
#include <gui/IconFont.h>
#include <gui/UiLayer.h>
#include <gui/utils.h>
#include <gui/widgets/Badge.h>
#include <gui/widgets/Combo.h>
#include <gui/widgets/EmptyState.h>
#include <gui/widgets/IconButton.h>
#include <gui/widgets/Menu.h>
#include <gui/widgets/NodeStyle.h>
#include <gui/widgets/PropertyGrid.h>
#include <gui/widgets/SearchField.h>
#include <gui/widgets/SectionHeader.h>
#include <gui/widgets/Toggle.h>
#include <platform/AtomicFile.h>
#include <platform/FileUtils.h>
#include <script/ScriptTypeChecker.h>

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wreserved-identifier")
#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_stdlib.h>
OWL_DIAG_POP

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <format>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace owl::nest {

using vsdetail::idText;
using vsdetail::isLinked;
using vsdetail::isSelected;
using vsdetail::resultNode;

void VisualScriptDocument::onImGuiRender() {
	compileIfStale();
	const auto winTitle = documentWindowTitle(DocumentType::NodeGraph, title(), static_cast<uint64_t>(id()));
	ImGuiWindowFlags flags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar;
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
		const bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
		if (focused && ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false))
			std::ignore = save();
		renderToolbar();
		if (m_viewMode == VisualScriptViewMode::Code) {
			renderLua();
			renderContextMenu();
			ImGui::End();
			return;
		}
		if (m_viewMode == VisualScriptViewMode::Split) {
			const float width = std::max(ImGui::GetContentRegionAvail().x * 0.55f, 200.f);
			ImGui::BeginChild("##vsGraphPane", {width, 0.f}, ImGuiChildFlags_ResizeX);
		}
		m_view.setSnapToGrid(isGraphSnapOn(mp_editorLayer));
		auto shown = m_diagnostics;
		if (m_checked)
			shown.insert(shown.end(), m_checkResults.begin(), m_checkResults.end());
		const auto result = m_view.render(m_script, shown);
		if (m_viewMode == VisualScriptViewMode::Split) {
			ImGui::EndChild();
			ImGui::SameLine();
			if (ImGui::BeginChild("##vsCodePane"))
				renderLua();
			ImGui::EndChild();
		}
		if (result.edit.has_value())
			if (const auto done = sendCommand(result.edit->command, result.edit->args);
				done.has_value() && done->data.contains("node"))
				m_view.setSelection({resultNode(*done)});
		if (result.droppedType.has_value())
			std::ignore = addNode(*result.droppedType, result.mouse);
		if (result.contextMenu || result.linkDropped.has_value()) {
			m_contextNode = result.contextNode;
			m_contextGroup = result.contextGroup;
			m_contextPin = result.contextPin;
			m_pendingLink = result.linkDropped;
			m_paletteTarget = result.mouse;
			m_paletteFilter.clear();
			m_openContextMenu = true;
		}
		if (focused && !ImGui::GetIO().WantTextInput)
			handleShortcuts(result.deleteUsed);
		renderContextMenu();
	}
	ImGui::End();
}

void VisualScriptDocument::renderToolbar() {
	const auto separator = []() -> void {
		ImGui::SameLine();
		ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical);
		ImGui::SameLine();
	};
	if (gui::widgets::iconButton("##vsFrame", {.glyph = gui::icon::focus,
											   .tooltip = "Frame All",
											   .shortcut = "Home",
											   .description = "Show every node.",
											   .disabled = m_viewMode == VisualScriptViewMode::Code}))
		m_view.requestFrameAll();
	ImGui::SameLine();
	graphSnapButton(mp_editorLayer);
	separator();
	constexpr std::array modes{
			std::tuple{VisualScriptViewMode::Graph, gui::icon::workflow, "Graph", "The nodes only."},
			std::tuple{VisualScriptViewMode::Split, gui::icon::columns3, "Split",
					   "The nodes and the generated Lua side by side."},
			std::tuple{VisualScriptViewMode::Code, gui::icon::code, "Lua", "The generated Lua only, read-only."}};
	for (const auto& [mode, glyph, label, tip]: modes) {
		ImGui::PushID(label);
		if (gui::widgets::iconButton(
					"##mode", {.glyph = glyph, .tooltip = label, .description = tip, .selected = m_viewMode == mode}))
			m_viewMode = mode;
		ImGui::PopID();
		ImGui::SameLine(0.f, 2.f);
	}
	separator();
	if (m_diagnostics.empty()) {
		gui::widgets::badge(std::format("{} Compiles to Lua", gui::icon::circleCheck).c_str(),
							gui::widgets::BadgeKind::Success);
	} else if (gui::widgets::button(
					   "##vsErrors",
					   {.glyph = gui::icon::triangleAlert,
						.label = std::format("{} error{}", m_diagnostics.size(), m_diagnostics.size() > 1 ? "s" : "")
										 .c_str(),
						.tooltip = "Compilation errors",
						.description = "Click to list them; click one to centre its node."})) {
		ImGui::OpenPopup("##vsErrorList");
	}
	ImGui::SameLine();
	if (gui::widgets::button("##vsCheck", {.glyph = gui::icon::check,
										   .label = "Check",
										   .tooltip = "Check the graph",
										   .description = "Type-check the generated Lua against the engine API; "
														  "click a problem to centre its node."})) {
		check();
		ImGui::OpenPopup("##vsCheckList");
	}
	if (ImGui::BeginPopup("##vsCheckList")) {
		gui::widgets::menuHeader("Check");
		if (m_checkResults.empty())
			gui::widgets::badge(std::format("{} No problem found", gui::icon::circleCheck).c_str(),
								gui::widgets::BadgeKind::Success);
		for (size_t i = 0; i < m_checkResults.size(); ++i) {
			const auto& found = m_checkResults[i];
			ImGui::PushID(static_cast<int>(i));
			if (gui::widgets::menuItem({.glyph = gui::icon::triangleAlert, .label = found.message.c_str()}) &&
				found.node != 0) {
				m_view.setSelection({found.node});
				m_view.requestFocus(found.node);
			}
			ImGui::PopID();
		}
		ImGui::EndPopup();
	}
	ImGui::SameLine();
	if (gui::widgets::button("##vsGroupEvents",
							 {.glyph = gui::icon::layoutGrid,
							  .label = "Group by Events",
							  .tooltip = "Group by Events",
							  .description = "Frame each event and function outside a group with the nodes it runs."}))
		std::ignore = groupEvents();
	if (ImGui::BeginPopup("##vsErrorList")) {
		gui::widgets::menuHeader("Compilation errors");
		for (size_t i = 0; i < m_diagnostics.size(); ++i) {
			const auto& diagnostic = m_diagnostics[i];
			ImGui::PushID(static_cast<int>(i));
			if (gui::widgets::menuItem({.glyph = gui::icon::triangleAlert, .label = diagnostic.message.c_str()}) &&
				diagnostic.node != 0) {
				m_view.setSelection({diagnostic.node});
				m_view.requestFocus(diagnostic.node);
			}
			ImGui::PopID();
		}
		ImGui::EndPopup();
	}
}

void VisualScriptDocument::handleShortcuts(const bool iDeleteUsed) {
	const auto selection = m_view.getSelection();
	const bool ctrl = ImGui::GetIO().KeyCtrl;
	if (!iDeleteUsed && ImGui::IsKeyPressed(ImGuiKey_Delete, false) && !selection.empty()) {
		deleteNodes(selection);
		return;
	}
	if (ImGui::IsKeyPressed(ImGuiKey_Home, false))
		m_view.requestFrameAll();
	if (ImGui::IsKeyPressed(ImGuiKey_F9, false))
		for (const auto node: selection) toggleBreakpoint(node);
	if (!ctrl && !ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Q, false) && !selection.empty())
		std::ignore = straightenNodes(selection);
	if (!ctrl)
		return;
	if (ImGui::IsKeyPressed(ImGuiKey_A, false)) {
		std::vector<core::UUID> all;
		all.reserve(m_script.nodes.size());
		for (const auto& node: m_script.nodes) all.push_back(node.id);
		m_view.setSelection(std::move(all));
	} else if (ImGui::IsKeyPressed(ImGuiKey_C, false) && !selection.empty()) {
		ImGui::SetClipboardText(copyNodes(selection).c_str());
	} else if (ImGui::IsKeyPressed(ImGuiKey_X, false) && !selection.empty()) {
		ImGui::SetClipboardText(copyNodes(selection).c_str());
		deleteNodes(selection);
	} else if (ImGui::IsKeyPressed(ImGuiKey_V, false)) {
		if (const char* text = ImGui::GetClipboardText(); text != nullptr) {
			const float shift = 30.f * static_cast<float>(++m_pasteCount);
			std::ignore = pasteNodes(text, {shift, shift});
		}
	} else if (ImGui::IsKeyPressed(ImGuiKey_D, false) && !selection.empty()) {
		std::ignore = pasteNodes(copyNodes(selection), {30.f, 30.f});
	} else if (ImGui::IsKeyPressed(ImGuiKey_G, false) && !selection.empty()) {
		std::ignore = groupNodes(selection);
	}
}

void VisualScriptDocument::renderContextMenu() {
	if (m_openContextMenu) {
		ImGui::OpenPopup("##visualScriptMenu");
		m_openContextMenu = false;
	}
	if (!ImGui::BeginPopup("##visualScriptMenu")) {
		m_pendingLink.reset();
		return;
	}
	if (m_contextPin.has_value()) {
		renderPinContextMenu(*m_contextPin);
		ImGui::EndPopup();
		return;
	}
	if (const auto group = m_contextGroup.has_value()
								   ? std::ranges::find(m_script.groups, *m_contextGroup, &vs::GraphGroup::id)
								   : m_script.groups.end();
		group != m_script.groups.end()) {
		renderGroupContextMenu(*group);
		ImGui::EndPopup();
		return;
	}
	const auto* node = m_contextNode.has_value() ? m_script.findNode(*m_contextNode) : nullptr;
	if (node == nullptr) {
		renderNodeList(true);
		ImGui::EndPopup();
		return;
	}
	renderNodeContextMenu(*node);
	ImGui::EndPopup();
}

void VisualScriptDocument::renderPinContextMenu(const VisualScriptPinRef& iPin) {
	const auto& pin = iPin;
	const auto* node = m_script.findNode(pin.node);
	const auto pins = node == nullptr ? vs::NodePins{} : vs::getNodePins(m_script, *node);
	const auto& side = pin.output ? pins.outputs : pins.inputs;
	const auto spec = std::ranges::find(side, pin.pin, &vs::PinSpec::name);
	gui::widgets::menuHeader(pin.pin.c_str(), "Pin");
	if (spec != side.end() && !spec->group.empty()) {
		if (spec->group == spec->name) {
			if (gui::widgets::menuItem({.glyph = gui::icon::split, .label = "Split Pin"}))
				setPinSplit(pin.node, spec->group, true);
		} else if (gui::widgets::menuItem(
						   {.glyph = gui::icon::merge, .label = std::format("Recombine as {}", spec->group).c_str()})) {
			setPinSplit(pin.node, spec->group, false);
		}
	}
	if (isLinked(m_script, pin.node, pin.pin, pin.output) &&
		gui::widgets::menuItem({.glyph = gui::icon::unlink, .label = "Break Links", .shortcut = "Alt+Click"})) {
		std::ignore = sendCommand("vs.unlink", {{pin.output ? "from_node" : "to_node", idText(pin.node)},
												{pin.output ? "from_pin" : "to_pin", pin.pin}});
	}
}

void VisualScriptDocument::renderGroupContextMenu(const vs::GraphGroup& iGroup) {
	auto edited = iGroup;
	gui::widgets::menuHeader(iGroup.title.empty() ? "Group" : iGroup.title.c_str(), "Group");
	ImGui::SetNextItemWidth(220.f);
	if (ImGui::InputText("##groupTitle", &edited.title))
		setGroup(edited);
	if (const auto chosen = gui::widgets::linkColorSwatches(iGroup.color); chosen.has_value()) {
		edited.color = *chosen;
		setGroup(edited);
	}
	if (gui::widgets::menuItem({.glyph = gui::icon::squareDashed, .label = "Ungroup"}))
		removeGroup(iGroup.id, false);
	if (gui::widgets::menuItem({.glyph = gui::icon::trash2, .label = "Delete with Its Nodes", .danger = true}))
		removeGroup(iGroup.id, true);
}

void VisualScriptDocument::renderNodeContextMenu(const vs::GraphNode& iNode) {
	const auto* node = &iNode;
	auto selection = m_view.getSelection();
	if (!isSelected(selection, node->id))
		selection = {node->id};
	const auto* type = vs::findNodeType(node->type);
	gui::widgets::menuHeader(type == nullptr ? node->type.c_str() : getNodeTitle(*node, *type).c_str(), "Node");
	if (gui::widgets::menuItem({.glyph = gui::icon::copy, .label = "Duplicate", .shortcut = "Ctrl+D"}))
		std::ignore = pasteNodes(copyNodes(selection), {30.f, 30.f});
	if (gui::widgets::menuItem({.glyph = gui::icon::clipboardCopy, .label = "Copy", .shortcut = "Ctrl+C"}))
		ImGui::SetClipboardText(copyNodes(selection).c_str());
	if (gui::widgets::menuItem({.glyph = gui::icon::circleDot,
								.label = m_breakpoints.contains(node->id) ? "Remove Breakpoint" : "Add Breakpoint",
								.shortcut = "F9"}))
		for (const auto id: selection) toggleBreakpoint(id);
	if (gui::widgets::menuItem({.glyph = gui::icon::minus, .label = "Straighten Links", .shortcut = "Q"}))
		std::ignore = straightenNodes(selection);
	if (gui::widgets::menuItem({.glyph = gui::icon::squareDashed, .label = "Group", .shortcut = "Ctrl+G"}))
		std::ignore = groupNodes(selection);
	if (gui::widgets::menuItem({.glyph = gui::icon::squareFunction, .label = "Set as Function"}))
		std::ignore = collapseToFunction(selection);
	if (gui::widgets::menuItem({.glyph = gui::icon::trash2, .label = "Delete", .shortcut = "Delete", .danger = true}))
		deleteNodes(selection);
}

}// namespace owl::nest
