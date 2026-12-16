/**
 * @file VisualScriptDocument.cpp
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

using vsdetail::componentNames;
using vsdetail::findCompatiblePin;

VisualScriptDocument::VisualScriptDocument() { m_savedText = vs::serialize(m_script); }

VisualScriptDocument::~VisualScriptDocument() = default;

auto VisualScriptDocument::starterScript() -> vs::VisualScript {
	vs::VisualScript script;
	script.nodes.push_back({.id = core::UUID{}, .type = "event.on_create", .position = {0.f, 0.f}, .values = {}});
	script.nodes.push_back({.id = core::UUID{}, .type = "event.on_update", .position = {0.f, 160.f}, .values = {}});
	return script;
}

auto VisualScriptDocument::title() const -> std::string {
	return m_path.empty() ? std::string{"Untitled"} : m_path.filename().string();
}

auto VisualScriptDocument::isDirty() const -> bool { return vs::serialize(m_script) != m_savedText; }

auto VisualScriptDocument::recoverySnapshot() const -> std::optional<std::string> { return vs::serialize(m_script); }

auto VisualScriptDocument::restoreRecoverySnapshot(const std::string& iSnapshot) -> bool {
	auto script = vs::deserialize(iSnapshot, title());
	if (!script) {
		OWL_WARN("Recovery: Cannot restore the autosave of visual script '{}'.", title())
		return false;
	}
	m_script = std::move(*script);
	m_undo.clear();
	m_compileStale = true;
	m_view.requestFrameAll();
	return true;
}

auto VisualScriptDocument::fileContent() const -> std::optional<std::string> { return vs::serialize(m_script); }

void VisualScriptDocument::onHistoryApplied() { m_compileStale = true; }

void VisualScriptDocument::onWritten([[maybe_unused]] const std::filesystem::path& iPath) {
	m_savedText = vs::serialize(m_script);
	vs::clearLibraryCache();
}

auto VisualScriptDocument::loadFromFile(const std::filesystem::path& iPath) -> bool {
	auto script = vs::deserialize(platform::fileToString(iPath), iPath.string());
	if (!script) {
		OWL_WARN("VisualScriptDocument: '{}' is not a visual script.", iPath.string())
		return false;
	}
	m_script = std::move(*script);
	m_path = iPath;
	m_savedText = vs::serialize(m_script);
	resetHistory();
	m_compileStale = true;
	m_view.requestFrameAll();
	return true;
}

void VisualScriptDocument::onAttach(EditorLayer* iEditor) { NodeGraphDocument::onAttach(iEditor); }

auto VisualScriptDocument::commit(vs::VisualScript iNext, const std::string& iDescription, const bool iMerge) -> bool {
	if (iNext == m_script)
		return false;
	auto before = std::move(m_script);
	m_script = iNext;
	m_undo.push(mkUniq<SnapshotCommand<vs::VisualScript>>(std::move(before), std::move(iNext), iDescription, iMerge));
	m_compileStale = true;
	return true;
}

void VisualScriptDocument::compileIfStale() {
	if (!m_compileStale)
		return;
	m_compileStale = false;
	m_checked = false;
	auto compiled = vs::compile(m_script);
	m_diagnostics = compiled ? std::vector<vs::CompileDiagnostic>{} : compiled.error();
	if (!compiled)
		return;
	m_compiledLua = std::move(*compiled);
	if (auto debug = vs::compileForDebug(m_script); debug)
		m_nodeLines = std::move(debug->nodeLines);
	std::erase_if(m_breakpoints,
				  [this](const core::UUID iNode) -> bool { return m_script.findNode(iNode) == nullptr; });
	syncBreakpoints();
}

void VisualScriptDocument::syncBreakpoints() const {
	if (m_path.empty())
		return;
	std::vector<int> lines;
	for (const auto node: m_breakpoints)
		if (const auto found = m_nodeLines.find(node); found != m_nodeLines.end())
			lines.insert(lines.end(), found->second.begin(), found->second.end());
	script::ScriptDebugger::setBreakpoints(m_path.string(), lines);
}

void VisualScriptDocument::toggleBreakpoint(const core::UUID iNode) {
	if (m_script.findNode(iNode) == nullptr)
		return;
	if (m_breakpoints.erase(iNode) == 0)
		m_breakpoints.insert(iNode);
	compileIfStale();
	syncBreakpoints();
	auto view = m_view.getDebugView();
	view.breakpoints = m_breakpoints;
	m_view.setDebugView(std::move(view));
}

auto VisualScriptDocument::findNodeAtLine(const int iLine) -> std::optional<core::UUID> {
	compileIfStale();
	for (const auto& [node, lines]: m_nodeLines)
		if (std::ranges::contains(lines, iLine))
			return node;
	return std::nullopt;
}

void VisualScriptDocument::revealLine(const int iLine) {
	if (const auto node = findNodeAtLine(iLine); node.has_value()) {
		m_view.setSelection({*node});
		m_view.requestFocus(*node);
	}
}

void VisualScriptDocument::setDebugState(const std::vector<script::WatchValue>& iValues,
										 const std::optional<int> iStoppedLine) {
	VisualScriptDebugView view{.breakpoints = m_breakpoints, .stopped = std::nullopt, .values = {}, .entries = {}};
	for (const auto& value: iValues) {
		view.values.emplace(value.name, value.value);
		if (value.entries.empty())
			continue;
		auto& entries = view.entries[value.name];
		for (const auto& entry: value.entries) entries.emplace_back(entry.name, entry.value);
	}
	if (iStoppedLine.has_value())
		view.stopped = findNodeAtLine(*iStoppedLine);
	m_view.setDebugView(std::move(view));
}

auto VisualScriptDocument::addNode(const std::string& iType, const std::array<float, 2> iPosition,
								   const std::optional<VisualScriptPinRef>& iLinkFrom) -> core::UUID {
	const auto separator = iType.find('|');
	const auto typeId = iType.substr(0, separator);
	const auto* type = vs::findNodeType(typeId);
	if (type == nullptr) {
		OWL_WARN("VisualScriptDocument: Unknown node type '{}'.", iType)
		return core::UUID{0};
	}
	auto next = m_script;
	vs::GraphNode node{.id = core::UUID{}, .type = typeId, .position = iPosition, .values = {}};
	if (type->kind == vs::NodeKind::GetVariable || type->kind == vs::NodeKind::SetVariable) {
		if (separator != std::string::npos)
			node.values["variable"] = iType.substr(separator + 1);
		else if (!m_script.variables.empty())
			node.values["variable"] = m_script.variables.front().name;
	} else if (type->kind == vs::NodeKind::CustomEvent) {
		node.values["function"] = "my_event";
	} else if (type->kind == vs::NodeKind::FunctionEntry || type->kind == vs::NodeKind::FunctionReturn ||
			   type->kind == vs::NodeKind::FunctionCall) {
		const auto rest = separator == std::string::npos ? std::string{} : iType.substr(separator + 1);
		const auto split = rest.find('|');
		node.values["function"] = rest.substr(0, split);
		if (split != std::string::npos)
			node.values["library"] = rest.substr(split + 1);
		if (const auto* function = vs::findNodeFunction(next, node);
			function != nullptr && function->exits.size() > 1 && type->kind == vs::NodeKind::FunctionReturn)
			node.values["exit"] = function->exits.front();
	} else if (type->kind == vs::NodeKind::CustomCall) {
		if (separator != std::string::npos)
			node.values["custom"] = iType.substr(separator + 1);
	} else if (type->kind == vs::NodeKind::LuaCall && separator != std::string::npos) {
		const auto rest = iType.substr(separator + 1);
		const auto split = rest.find('|');
		node.values["module"] = rest.substr(0, split);
		if (split != std::string::npos)
			node.values["function"] = rest.substr(split + 1);
	}
	const auto id = node.id;
	if (iLinkFrom.has_value()) {
		const auto pins = vs::getNodePins(next, node);
		if (const auto* pin = findCompatiblePin(iLinkFrom->output ? pins.inputs : pins.outputs, *iLinkFrom);
			pin != nullptr) {
			const VisualScriptPinRef created{.node = id,
											 .pin = pin->name,
											 .output = !iLinkFrom->output,
											 .type = pin->type};
			const auto& from = iLinkFrom->output ? *iLinkFrom : created;
			const auto& to = iLinkFrom->output ? created : *iLinkFrom;
			std::erase_if(next.links, [&](const vs::GraphLink& iLink) -> bool {
				if (from.type == vs::PinType::Exec)
					return iLink.fromNode == from.node && iLink.fromPin == from.pin;
				return iLink.toNode == to.node && iLink.toPin == to.pin;
			});
			next.links.push_back(
					{.fromNode = from.node, .fromPin = from.pin, .toNode = to.node, .toPin = to.pin, .waypoints = {}});
		}
	}
	next.nodes.push_back(std::move(node));
	commit(std::move(next), "Add Node");
	m_view.setSelection({id});
	return id;
}

void VisualScriptDocument::deleteNodes(const std::span<const core::UUID> iNodes) {
	auto next = m_script;
	for (const auto id: iNodes) next.removeNode(id);
	commit(std::move(next), iNodes.size() > 1 ? "Delete Nodes" : "Delete Node");
}

void VisualScriptDocument::setPinSplit(const core::UUID iNode, const std::string& iGroup, const bool iSplit) {
	auto next = m_script;
	auto* node = next.findNode(iNode);
	if (node == nullptr)
		return;
	const auto key = std::string{vs::g_SplitPrefix} + iGroup;
	const auto components = componentNames(m_script, *m_script.findNode(iNode), iGroup);
	if (iSplit) {
		node->values[key] = "true";
		if (const auto it = node->values.find(iGroup); it != node->values.end()) {
			size_t start = 0;
			for (const auto& component: components) {
				const auto end = std::min(it->second.find(',', start), it->second.size());
				if (start < it->second.size()) {
					auto part = it->second.substr(start, end - start);
					std::erase(part, ' ');
					node->values[component] = part;
				}
				start = end + 1;
			}
			node->values.erase(iGroup);
		}
	} else {
		node->values.erase(key);
		std::string joined;
		bool complete = true;
		for (const auto& component: components) {
			const auto it = node->values.find(component);
			complete = complete && it != node->values.end();
			if (it != node->values.end()) {
				joined += (joined.empty() ? "" : ", ") + it->second;
				node->values.erase(it);
			}
		}
		if (complete)
			node->values[iGroup] = joined;
	}
	std::erase_if(next.links, [&](const vs::GraphLink& iLink) -> bool {
		const auto touches = [&](const std::string& iPin) -> bool {
			return iSplit ? iPin == iGroup : std::ranges::find(components, iPin) != components.end();
		};
		return (iLink.fromNode == iNode && touches(iLink.fromPin)) || (iLink.toNode == iNode && touches(iLink.toPin));
	});
	commit(std::move(next), iSplit ? "Split Pin" : "Recombine Pin");
}

auto VisualScriptDocument::copyNodes(const std::span<const core::UUID> iNodes) const -> std::string {
	vs::VisualScript part;
	const std::set<uint64_t> ids(iNodes.begin(), iNodes.end());
	for (const auto& node: m_script.nodes) {
		if (!ids.contains(node.id))
			continue;
		part.nodes.push_back(node);
		if (const auto name = node.values.find("variable"); name != node.values.end())
			if (const auto* variable = m_script.findVariable(name->second);
				variable != nullptr && part.findVariable(variable->name) == nullptr)
				part.variables.push_back(*variable);
	}
	for (const auto& link: m_script.links)
		if (ids.contains(link.fromNode) && ids.contains(link.toNode))
			part.links.push_back(link);
	return vs::serialize(part);
}

auto VisualScriptDocument::pasteNodes(const std::string& iText, const std::array<float, 2> iOffset)
		-> std::vector<core::UUID> {
	auto part = vs::deserialize(iText, "clipboard");
	if (!part || part->nodes.empty())
		return {};
	auto next = m_script;
	std::unordered_map<uint64_t, core::UUID> fresh;
	std::vector<core::UUID> pasted;
	for (auto node: part->nodes) {
		const core::UUID id{};
		fresh[node.id] = id;
		node.id = id;
		node.position = {node.position[0] + iOffset[0], node.position[1] + iOffset[1]};
		pasted.push_back(id);
		next.nodes.push_back(std::move(node));
	}
	for (auto link: part->links) {
		link.fromNode = fresh[link.fromNode];
		link.toNode = fresh[link.toNode];
		next.links.push_back(std::move(link));
	}
	for (const auto& variable: part->variables)
		if (next.findVariable(variable.name) == nullptr)
			next.variables.push_back(variable);
	commit(std::move(next), "Paste Nodes");
	m_view.setSelection(pasted);
	return pasted;
}

}// namespace owl::nest
