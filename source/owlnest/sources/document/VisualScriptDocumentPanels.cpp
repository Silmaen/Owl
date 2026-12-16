/**
 * @file VisualScriptDocumentPanels.cpp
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

using vsdetail::categoryRank;
using vsdetail::containsNoCase;
using vsdetail::findCompatiblePin;
using vsdetail::g_variableTypes;
using vsdetail::isLinked;
using vsdetail::parseBound;
using vsdetail::typedCombo;
using vsdetail::TypedItem;
using vsdetail::valueField;
using vsdetail::valueOf;

void VisualScriptDocument::renderNodeSearch(const std::span<const vs::NodeType* const> iHeads,
											const PaletteEntry& iEntry,
											const std::function<void(const vs::NodeType&)>& iItem,
											const std::function<bool(const vs::NodeType&)>& iAccepts) {
	const auto& types = vs::getNodeTypes();
	const auto categoryLabel = [](const std::string& iCategory) -> std::string {
		return std::format("{}  {}", getCategoryGlyph(iCategory), iCategory);
	};
	// The matches stay under their category: a search for `vector` lists every node of the category.
	const auto matches = [&](const vs::NodeType& iType) -> bool {
		return containsNoCase(iType.title, m_paletteFilter) || containsNoCase(iType.description, m_paletteFilter) ||
			   containsNoCase(iType.category, m_paletteFilter);
	};
	std::vector<std::tuple<std::string, std::string, vs::NodeType>> functions;
	renderFunctionEntries([&](const std::string& iKey, const std::string& iLabel, const vs::NodeType& iType) -> void {
		if (containsNoCase(iLabel, m_paletteFilter))
			functions.emplace_back(iKey, iLabel, iType);
	});
	if (!functions.empty()) {
		ImGui::SeparatorText(categoryLabel("Functions").c_str());
		for (const auto& [key, label, type]: functions) iEntry(key, label, type);
	}
	for (const auto* head: iHeads) {
		const auto inCategory = [&](const vs::NodeType& iType) -> bool {
			return iType.category == head->category && iAccepts(iType) && matches(iType);
		};
		if (std::ranges::none_of(types, inCategory))
			continue;
		ImGui::SeparatorText(categoryLabel(head->category).c_str());
		for (const auto& type: types)
			if (inCategory(type))
				iItem(type);
	}
}

namespace {

auto collectCategoryHeads(const std::vector<vs::NodeType>& iTypes) -> std::vector<const vs::NodeType*> {
	const auto isFunctionNode = [](const vs::NodeType& iType) -> bool {
		return iType.category == "Functions" || iType.category == "Custom" || iType.category == "Lua";
	};
	std::vector<const vs::NodeType*> heads;
	for (const auto& type: iTypes)
		if (!isFunctionNode(type) && std::ranges::none_of(heads, [&](const vs::NodeType* iHead) -> bool {
				return iHead->category == type.category;
			}))
			heads.push_back(&type);
	std::ranges::stable_sort(heads, {},
							 [](const vs::NodeType* iHead) -> size_t { return categoryRank(iHead->category); });
	return heads;
}

}// namespace

auto VisualScriptDocument::renderPaletteHeader(const bool iPopup) -> bool {
	if (iPopup) {
		gui::widgets::menuHeader(m_pendingLink.has_value() ? "Add Linked Node" : "Add Node", "Palette");
		if (ImGui::IsWindowAppearing()) {
			ImGui::SetKeyboardFocusHere();
			// Read once per opening: the system clipboard is slow to query and Wayland reports every empty read.
			const char* text = ImGui::GetClipboardText();
			m_paletteClipboard = text != nullptr && std::string_view{text}.contains("VisualScript:") ? text : "";
		}
		ImGui::SetNextItemWidth(320.f);
		ImGui::InputTextWithHint("##paletteFilter", "Search nodes", &m_paletteFilter);
		if (!m_pendingLink.has_value() && !m_paletteClipboard.empty() &&
			gui::widgets::menuItem({.glyph = gui::icon::clipboardPaste, .label = "Paste Here", .shortcut = "Ctrl+V"})) {
			if (const auto part = vs::deserialize(m_paletteClipboard, "clipboard"); part && !part->nodes.empty()) {
				const auto& first = part->nodes.front().position;
				std::ignore =
						pasteNodes(m_paletteClipboard, {m_paletteTarget[0] - first[0], m_paletteTarget[1] - first[1]});
			}
			ImGui::CloseCurrentPopup();
			return true;
		}
	} else {
		std::ignore = gui::widgets::searchField("##librarySearch", m_paletteFilter, "Search nodes");
	}
	return false;
}

auto VisualScriptDocument::acceptsPendingLink(const vs::NodeType& iType) const -> bool {
	if (!m_pendingLink.has_value())
		return true;
	const vs::GraphNode probe{.id = core::UUID{0}, .type = iType.id, .position = {0.f, 0.f}, .values = {}};
	const auto pins = vs::getNodePins(m_script, probe);
	return findCompatiblePin(m_pendingLink->output ? pins.inputs : pins.outputs, *m_pendingLink) != nullptr;
}

void VisualScriptDocument::renderPaletteItem(const std::string& iKey, const std::string& iLabel,
											 const vs::NodeType& iType, const bool iPopup) {
	ImGui::PushID(iKey.c_str());
	const vs::GraphNode probe{.id = core::UUID{0}, .type = iType.id, .position = {0.f, 0.f}, .values = {}};
	const auto color = getNodeColor(m_script, probe, iType);
	ImGui::PushStyleColor(ImGuiCol_Text, gui::vec(gui::Theme::mix(color, {1.f, 1.f, 1.f, 1.f}, 0.45f)));
	ImGui::TextUnformatted(getNodeGlyph(iType));
	ImGui::PopStyleColor();
	ImGui::SameLine();
	if (ImGui::Selectable(iLabel.c_str(), false, ImGuiSelectableFlags_AllowDoubleClick)) {
		if (iPopup) {
			std::ignore = addNode(iKey, m_paletteTarget, m_pendingLink);
			m_pendingLink.reset();
			ImGui::CloseCurrentPopup();
		} else {
			const auto center = m_view.getViewCenter();
			std::ignore = addNode(iKey, {center[0] - 60.f, center[1] - 30.f});
		}
	}
	if (!iPopup && ImGui::BeginDragDropSource()) {
		ImGui::SetDragDropPayload(g_VisualScriptNodePayload, iKey.data(), iKey.size());
		ImGui::Text("%s %s", getNodeGlyph(iType), iLabel.c_str());
		ImGui::EndDragDropSource();
	}
	if (ImGui::IsItemHovered() && !iType.description.empty())
		ImGui::SetTooltip("%s\n%s", iType.title.c_str(), iType.description.c_str());
	ImGui::PopID();
}

void VisualScriptDocument::renderNodeList(const bool iPopup) {
	if (renderPaletteHeader(iPopup))
		return;
	const bool child = iPopup ? ImGui::BeginChild("##paletteList", {320.f, 380.f})
							  : ImGui::BeginChild("##libraryList", {0.f, 0.f});
	if (!child) {
		ImGui::EndChild();
		return;
	}
	const auto accepts = [this](const vs::NodeType& iType) -> bool { return acceptsPendingLink(iType); };
	const auto keyedItem = [&](const std::string& iKey, const std::string& iLabel, const vs::NodeType& iType) -> void {
		renderPaletteItem(iKey, iLabel, iType, iPopup);
	};
	const auto item = [&](const vs::NodeType& iType) -> void {
		const vs::GraphNode probe{.id = core::UUID{0}, .type = iType.id, .position = {0.f, 0.f}, .values = {}};
		keyedItem(iType.id, iType.kind == vs::NodeKind::Call ? getNodeTitle(probe, iType) : iType.title, iType);
	};
	refreshLibraries();
	const auto& types = vs::getNodeTypes();
	const auto heads = collectCategoryHeads(types);
	const auto categoryLabel = [](const std::string& iCategory) -> std::string {
		return std::format("{}  {}", getCategoryGlyph(iCategory), iCategory);
	};
	if (!m_paletteFilter.empty()) {
		renderNodeSearch(heads, keyedItem, item, accepts);
		ImGui::EndChild();
		return;
	}
	if (!m_pendingLink.has_value() &&
		(!m_script.functions.empty() || !m_script.customNodes.empty() || !m_libraries.empty() ||
		 !m_luaModules.empty()) &&
		ImGui::TreeNodeEx("Functions", ImGuiTreeNodeFlags_SpanAvailWidth, "%s  Functions", gui::icon::component)) {
		renderFunctionEntries(keyedItem);
		ImGui::TreePop();
	}
	for (const auto* head: heads) {
		if (m_pendingLink.has_value() && std::ranges::none_of(types, [&](const vs::NodeType& iType) -> bool {
				return iType.category == head->category && accepts(iType);
			}))
			continue;
		const auto label = categoryLabel(head->category);
		const auto flags = ImGuiTreeNodeFlags_SpanAvailWidth |
						   (m_pendingLink.has_value() ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None);
		if (!ImGui::TreeNodeEx(head->category.c_str(), flags, "%s", label.c_str()))
			continue;
		for (const auto& type: types)
			if (type.category == head->category && accepts(type))
				item(type);
		ImGui::TreePop();
	}
	ImGui::EndChild();
}

void VisualScriptDocument::renderHierarchyPanel() { renderNodeList(false); }

void VisualScriptDocument::renderPropertiesPanel() {
	compileIfStale();
	if (!ImGui::BeginTabBar("##vsTabs"))
		return;
	if (ImGui::BeginTabItem(std::format("{} Variables###variables", gui::icon::variable).c_str())) {
		renderVariables();
		ImGui::EndTabItem();
	}
	if (ImGui::BeginTabItem(std::format("{} Functions###functions", gui::icon::component).c_str())) {
		renderFunctions();
		ImGui::EndTabItem();
	}
	if (ImGui::BeginTabItem(std::format("{} Custom###custom", gui::icon::code).c_str())) {
		renderCustomNodes();
		ImGui::EndTabItem();
	}
	if (ImGui::BeginTabItem(std::format("{} Node###node", gui::icon::squareFunction).c_str())) {
		renderSelectedNode();
		ImGui::EndTabItem();
	}
	ImGui::EndTabBar();
}

void VisualScriptDocument::drawVariableBounds(const size_t iIndex) {
	const auto& variable = m_script.variables[iIndex];
	const std::array<std::pair<const char*, std::optional<float> vs::GraphVariable::*>, 3> bounds{
			{{"Min", &vs::GraphVariable::min}, {"Max", &vs::GraphVariable::max}, {"Step", &vs::GraphVariable::step}}};
	for (const auto& [label, member]: bounds) {
		const auto& bound = variable.*member;
		gui::widgets::propertyLabel(label, "Bound of the inspector field; empty for none.");
		const auto text = bound.has_value() ? std::format("{}", *bound) : std::string{};
		const auto value = valueField(std::format("##{}", label).c_str(), vs::PinType::Number, 1, text, {});
		if (gui::widgets::propertyReset(bound.has_value()) || value.has_value()) {
			auto next = m_script;
			auto& edited = next.variables[iIndex].*member;
			edited.reset();
			if (value.has_value() && !value->empty())
				edited = parseBound(*value);
			commit(std::move(next), "Edit Variable Bounds", true);
		}
	}
}

void VisualScriptDocument::renderVariables() {
	std::optional<size_t> removed;
	for (size_t i = 0; i < m_script.variables.size(); ++i) {
		ImGui::PushID(static_cast<int>(i));
		const auto& variable = m_script.variables[i];
		const auto pinType = vs::getVariablePinType(variable.type);
		const auto section = gui::widgets::sectionHeader(variable.name.c_str(), getPinGlyph(pinType), true, false,
														 getPinColor(pinType));
		if (ImGui::BeginDragDropSource()) {
			const auto payload = std::format("var.get|{}", variable.name);
			ImGui::SetDragDropPayload(g_VisualScriptNodePayload, payload.data(), payload.size());
			ImGui::Text("%s Get %s", gui::icon::variable, variable.name.c_str());
			ImGui::EndDragDropSource();
		}
		if (section.menuClicked)
			ImGui::OpenPopup("##variableMenu");
		if (ImGui::BeginPopup("##variableMenu")) {
			gui::widgets::menuHeader(variable.name.c_str(), "Variable");
			if (gui::widgets::menuItem({.glyph = gui::icon::trash2, .label = "Remove", .danger = true}))
				removed = i;
			ImGui::EndPopup();
		}
		if (section.open)
			renderVariableProperties(i);
		ImGui::PopID();
	}
	if (removed.has_value()) {
		auto next = m_script;
		next.variables.erase(next.variables.begin() + static_cast<std::ptrdiff_t>(*removed));
		commit(std::move(next), "Remove Variable");
	}
	if (m_script.variables.empty())
		std::ignore = gui::widgets::emptyState(gui::icon::variable, "No variable",
											   "Variables are script properties, set per entity in the inspector.");
	ImGui::Spacing();
	renderAddVariable();
}

void VisualScriptDocument::renderVariableProperties(const size_t iIndex) {
	const auto& variable = m_script.variables[iIndex];
	const auto pinType = vs::getVariablePinType(variable.type);
	if (gui::widgets::beginProperties("##variable")) {
		auto name = variable.name;
		gui::widgets::propertyLabel("Name", "Lua name of the property; renaming updates its nodes.");
		if (ImGui::InputText("##name", &name)) {
			auto next = m_script;
			for (auto& node: next.nodes)
				if (const auto it = node.values.find("variable");
					it != node.values.end() && it->second == variable.name)
					it->second = name;
			next.variables[iIndex].name = name;
			commit(std::move(next), "Rename Variable", true);
		}
		if (!vs::isValidName(name) && ImGui::IsItemHovered())
			ImGui::SetTooltip("Not a usable Lua name.");
		std::ignore = gui::widgets::propertyReset(false);
		gui::widgets::propertyLabel("Type");
		std::vector<TypedItem> types;
		std::optional<size_t> currentType;
		for (const auto type: g_variableTypes) {
			if (type == variable.type)
				currentType = types.size();
			types.push_back({.label = std::string{script::ScriptEngine::propertyTypeName(type)},
							 .type = vs::getVariablePinType(type)});
		}
		if (const auto picked = typedCombo("##type", types, currentType);
			picked.has_value() && g_variableTypes[*picked] != variable.type) {
			auto next = m_script;
			next.variables[iIndex].type = g_variableTypes[*picked];
			next.variables[iIndex].defaultValue.clear();
			commit(std::move(next), "Change Variable Type");
		}
		std::ignore = gui::widgets::propertyReset(false);
		gui::widgets::propertyLabel("Default", "Value of the property until the inspector sets another.");
		const auto value =
				valueField("##default", pinType, vs::getPinComponents(pinType).size(), variable.defaultValue, {});
		if (gui::widgets::propertyReset(!variable.defaultValue.empty()) || value.has_value()) {
			auto next = m_script;
			next.variables[iIndex].defaultValue = value.value_or(std::string{});
			commit(std::move(next), "Edit Variable Default", true);
		}
		if (pinType == vs::PinType::Number || pinType == vs::PinType::Integer)
			drawVariableBounds(iIndex);
		if (auto exposed = variable.exposed;
			gui::widgets::propertyBool("Exposed", exposed, true,
									   "A property the inspector shows; otherwise internal state of the script.")) {
			auto next = m_script;
			next.variables[iIndex].exposed = exposed;
			commit(std::move(next), "Expose Variable");
		}
		gui::widgets::endProperties();
	}
	gui::widgets::endSection();
}

void VisualScriptDocument::renderAddVariable() {
	if (gui::widgets::button("##addVariable",
							 {.glyph = gui::icon::plus,
							  .label = "Add Variable",
							  .tooltip = "Add Variable",
							  .description = "A script property; drag its header onto the graph to read it.",
							  .width = -1.f})) {
		auto next = m_script;
		std::string name = "variable";
		for (uint32_t counter = 2; next.findVariable(name) != nullptr; ++counter)
			name = std::format("variable_{}", counter);
		next.variables.push_back({.name = name,
								  .type = script::ScriptPropertyType::Float,
								  .defaultValue = "0",
								  .min = {},
								  .max = {},
								  .step = {},
								  .exposed = true});
		commit(std::move(next), "Add Variable");
	}
}

void VisualScriptDocument::renderSelectedNode() {
	const auto& selection = m_view.getSelection();
	if (selection.empty()) {
		std::ignore = gui::widgets::emptyState(gui::icon::mousePointer2, "No node selected",
											   "Click a node in the graph to edit its values here.");
		return;
	}
	if (selection.size() > 1) {
		std::ignore =
				gui::widgets::emptyState(gui::icon::boxes, std::format("{} nodes selected", selection.size()).c_str(),
										 "Select one node to edit its values.");
		return;
	}
	const auto* node = m_script.findNode(selection.front());
	const auto* type = node == nullptr ? nullptr : vs::findNodeType(node->type);
	if (type == nullptr) {
		std::ignore = gui::widgets::emptyState(gui::icon::triangleAlert, "Unknown node type");
		return;
	}
	renderNodeHeader(*node, *type);
	renderGroupedPins(*node);
	renderNodeInputs(*node);
}

void VisualScriptDocument::setNodeValue(const core::UUID iNode, const std::string& iKey, const std::string& iValue) {
	auto next = m_script;
	if (auto* edited = next.findNode(iNode); edited != nullptr) {
		if (iValue.empty())
			edited->values.erase(iKey);
		else
			edited->values[iKey] = iValue;
	}
	commit(std::move(next), "Edit Node Value", true);
}

void VisualScriptDocument::setListItemCount(const core::UUID iNode, const size_t iCount) {
	auto next = m_script;
	auto* node = next.findNode(iNode);
	if (node == nullptr)
		return;
	node->values["count"] = std::to_string(std::clamp<size_t>(iCount, 1, vs::g_MaxListItems));
	const auto pins = vs::getNodePins(next, *node);
	const auto kept = [&pins](const std::string& iPin, const bool iOutput) -> bool {
		return std::ranges::any_of(iOutput ? pins.outputs : pins.inputs,
								   [&iPin](const vs::PinSpec& iSpec) -> bool { return iSpec.name == iPin; });
	};
	std::erase_if(next.links, [&](const vs::GraphLink& iLink) -> bool {
		return (iLink.toNode == iNode && !kept(iLink.toPin, false)) ||
			   (iLink.fromNode == iNode && !kept(iLink.fromPin, true));
	});
	std::erase_if(node->values, [&kept](const auto& iValue) -> bool {
		return iValue.first.size() == 1 && std::isupper(static_cast<unsigned char>(iValue.first.front())) != 0 &&
			   !kept(iValue.first, false);
	});
	commit(std::move(next), "Change List Items", true);
}

void VisualScriptDocument::renderNodeHeader(const vs::GraphNode& iNode, const vs::NodeType& iType) {
	const auto* node = &iNode;
	const auto* type = &iType;
	const auto id = iNode.id;
	if (gui::widgets::sectionHeader(getNodeTitle(*node, *type).c_str(), getNodeIcon(*type), false).open) {
		ImGui::PushTextWrapPos();
		ImGui::TextDisabled("%s", type->title.c_str());
		ImGui::TextUnformatted(type->description.c_str());
		ImGui::PopTextWrapPos();
		for (const auto& diagnostic: m_diagnostics)
			if (diagnostic.node == id)
				gui::widgets::notice(diagnostic.message.c_str(), gui::widgets::BadgeKind::Error);
		if (type->kind == vs::NodeKind::FunctionReturn)
			renderExitSelector(*node);
		if (const auto library = node->values.find("library");
			library != node->values.end() && !library->second.empty())
			ImGui::TextDisabled("%s Library %s", gui::icon::bookOpen, library->second.c_str());
		if ((node->type == "table.make_list" || node->type == "table.break_list") &&
			gui::widgets::beginProperties("##items")) {
			gui::widgets::propertyLabel("Items", "Number of item pins of the node.");
			auto count = static_cast<int>(vs::getListItemCount(*node));
			if (ImGui::SliderInt("##count", &count, 1, static_cast<int>(vs::g_MaxListItems)))
				setListItemCount(id, static_cast<size_t>(count));
			std::ignore = gui::widgets::propertyReset(false);
			gui::widgets::endProperties();
		}
		renderNodeSettings(*node, *type);
		gui::widgets::endSection();
	}
}

void VisualScriptDocument::renderExitSelector(const vs::GraphNode& iNode) {
	const auto* function = vs::findNodeFunction(m_script, iNode);
	if (function == nullptr || function->exits.size() <= 1 || !gui::widgets::beginProperties("##exit"))
		return;
	gui::widgets::propertyLabel("Exit", "Execution output of the macro call this return continues by.");
	const auto current = valueOf(iNode, "exit");
	if (gui::widgets::beginCombo("##exitCombo", current.c_str())) {
		for (const auto& exit: function->exits)
			if (ImGui::Selectable(exit.c_str(), exit == current))
				setNodeValue(iNode.id, "exit", exit);
		ImGui::EndCombo();
	}
	std::ignore = gui::widgets::propertyReset(false);
	gui::widgets::endProperties();
}

void VisualScriptDocument::renderNodeSettings(const vs::GraphNode& iNode, const vs::NodeType& iType) {
	const auto* node = &iNode;
	const auto* type = &iType;
	const auto id = iNode.id;
	const auto setValue = [this, id](const std::string& iKey, const std::string& iValue) -> void {
		setNodeValue(id, iKey, iValue);
	};
	const bool variableNode = type->kind == vs::NodeKind::GetVariable || type->kind == vs::NodeKind::SetVariable;
	const bool hasSettings = variableNode || type->kind == vs::NodeKind::CustomEvent;
	if (!hasSettings || !gui::widgets::beginProperties("##settings"))
		return;
	if (variableNode) {
		const auto current = valueOf(*node, "variable");
		gui::widgets::propertyLabel("Variable");
		std::vector<TypedItem> variables;
		std::optional<size_t> currentVariable;
		for (const auto& variable: m_script.variables) {
			if (variable.name == current)
				currentVariable = variables.size();
			variables.push_back({.label = variable.name, .type = vs::getVariablePinType(variable.type)});
		}
		if (const auto picked = typedCombo("##variable", variables, currentVariable); picked.has_value())
			setValue("variable", m_script.variables[*picked].name);
		std::ignore = gui::widgets::propertyReset(false);
	} else {
		auto function = valueOf(*node, "function");
		gui::widgets::propertyLabel("Function", "Lua name the engine calls, e.g. a trigger CallbackName.");
		if (ImGui::InputText("##function", &function))
			setValue("function", function);
		std::ignore = gui::widgets::propertyReset(false);
	}
	gui::widgets::endProperties();
}

void VisualScriptDocument::renderGroupedPins(const vs::GraphNode& iNode) {
	const auto* node = &iNode;
	const auto id = iNode.id;
	const auto pins = vs::getNodePins(m_script, *node);
	std::set<std::string> groups;
	for (const auto& pin: pins.inputs)
		if (!pin.group.empty())
			groups.insert(pin.group);
	for (const auto& pin: pins.outputs)
		if (!pin.group.empty())
			groups.insert(pin.group);
	if (groups.empty() || !gui::widgets::sectionHeader("Grouped Pins", "vs_node_pins", false).open)
		return;
	{
		if (gui::widgets::beginProperties("##groups")) {
			for (const auto& group: groups) {
				const bool split = valueOf(*node, std::string{vs::g_SplitPrefix} + group) == "true";
				gui::widgets::propertyLabel(group.c_str(), "A vector or a colour, or its components as numbers.");
				if (gui::widgets::button("##split", {.glyph = split ? gui::icon::merge : gui::icon::split,
													 .label = split ? "Recombine" : "Split",
													 .width = -1.f}))
					setPinSplit(id, group, !split);
				std::ignore = gui::widgets::propertyReset(false);
			}
			gui::widgets::endProperties();
		}
		gui::widgets::endSection();
	}
}

void VisualScriptDocument::renderNodeInputs(const vs::GraphNode& iNode) {
	const auto* node = &iNode;
	const auto id = iNode.id;
	const auto pins = vs::getNodePins(m_script, iNode);
	if (std::ranges::none_of(pins.inputs,
							 [](const vs::PinSpec& iPin) -> bool { return iPin.type != vs::PinType::Exec; }))
		return;
	if (!gui::widgets::sectionHeader("Inputs", "vs_node_inputs", false).open)
		return;
	if (gui::widgets::beginProperties("##inputs")) {
		for (const auto& pin: pins.inputs) {
			if (pin.type == vs::PinType::Exec)
				continue;
			const auto tip = std::format("{}{}", getPinTypeName(pin.type), pin.optional ? ", optional" : "");
			gui::widgets::propertyLabel(pin.name.c_str(), tip.c_str());
			const auto current = valueOf(*node, pin.name);
			if (isLinked(m_script, id, pin.name, false)) {
				ImGui::AlignTextToFramePadding();
				ImGui::TextDisabled("%s linked", gui::icon::link);
				std::ignore = gui::widgets::propertyReset(false);
				continue;
			}
			const auto all = vs::getPinComponents(pin.type).size();
			const auto count =
					pin.group == pin.name && !pin.components.empty() ? std::min(pin.components.size(), all) : all;
			const auto value = valueField("##value", pin.type, count, current, pin.defaultValue);
			if (gui::widgets::propertyReset(!current.empty()))
				setNodeValue(id, pin.name, {});
			else if (value.has_value())
				setNodeValue(id, pin.name, *value);
		}
		gui::widgets::endProperties();
	}
	gui::widgets::endSection();
}

}// namespace owl::nest
