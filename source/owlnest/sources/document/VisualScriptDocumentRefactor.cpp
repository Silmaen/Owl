/**
 * @file VisualScriptDocumentRefactor.cpp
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

using vsdetail::typeChecker;
using vsdetail::valueOf;

namespace {

// Width of a text for the layout of nodes: ImGui's when it runs, a fixed advance otherwise (tests).
auto measureText(const std::string_view iText) -> float {
	if (ImGui::GetCurrentContext() == nullptr)
		return 7.f * static_cast<float>(iText.size());
	return ImGui::CalcTextSize(iText.data(), iText.data() + iText.size()).x;
}

// Canvas box around nodes: top-left, bottom-right.
auto boundsOf(const vs::VisualScript& iScript, std::span<const core::UUID> iNodes)
		-> std::optional<std::array<std::array<float, 2>, 2>> {
	std::optional<std::array<std::array<float, 2>, 2>> box;
	for (const auto id: iNodes) {
		const auto* node = iScript.findNode(id);
		if (node == nullptr)
			continue;
		const auto size = layoutNode(iScript, *node, measureText).size;
		const std::array lo = node->position;
		const std::array hi{node->position[0] + size[0], node->position[1] + size[1]};
		if (!box.has_value()) {
			box = {lo, hi};
			continue;
		}
		(*box)[0] = {std::min((*box)[0][0], lo[0]), std::min((*box)[0][1], lo[1])};
		(*box)[1] = {std::max((*box)[1][0], hi[0]), std::max((*box)[1][1], hi[1])};
	}
	return box;
}

// Name of a parameter or result made unique among those already taken.
auto uniqueName(std::string iBase, std::set<std::string>& ioTaken) -> std::string {
	std::ranges::replace(iBase, ' ', '_');
	if (iBase.empty())
		iBase = "value";
	auto name = iBase;
	for (int i = 2; !ioTaken.insert(name).second; ++i) name = std::format("{}_{}", iBase, i);
	return name;
}


// Height of a pin of a node above its top edge, canvas units.
auto pinHeight(const vs::VisualScript& iScript, const vs::GraphNode& iNode, const std::string& iPin, const bool iOutput)
		-> std::optional<float> {
	const auto pins = vs::getNodePins(iScript, iNode);
	const auto layout = layoutNode(iScript, iNode, measureText);
	const auto& side = iOutput ? pins.outputs : pins.inputs;
	const auto& at = iOutput ? layout.outputs : layout.inputs;
	const auto found = std::ranges::find(side, iPin, &vs::PinSpec::name);
	const auto index = static_cast<size_t>(std::distance(side.begin(), found));
	if (found == side.end() || index >= at.size())
		return std::nullopt;
	return at[index][1];
}

auto isExecLink(const vs::VisualScript& iScript, const vs::GraphLink& iLink) -> bool {
	const auto* node = iScript.findNode(iLink.fromNode);
	if (node == nullptr)
		return false;
	const auto outputs = vs::getNodePins(iScript, *node).outputs;
	const auto found = std::ranges::find(outputs, iLink.fromPin, &vs::PinSpec::name);
	return found != outputs.end() && found->type == vs::PinType::Exec;
}

auto isPureNode(const vs::GraphNode& iNode) -> bool {
	const auto* type = vs::findNodeType(iNode.type);
	return type != nullptr && type->pure;
}

auto overlaps(const vs::GraphGroup& iFirst, const vs::GraphGroup& iSecond) -> bool {
	return iFirst.position[0] < iSecond.position[0] + iSecond.size[0] &&
		   iSecond.position[0] < iFirst.position[0] + iFirst.size[0] &&
		   iFirst.position[1] < iSecond.position[1] + iSecond.size[1] &&
		   iSecond.position[1] < iFirst.position[1] + iFirst.size[1];
}

// The nodes an event runs: its execution chain, then the pure nodes feeding it, minus those already taken.
auto collectChain(const vs::VisualScript& iScript, const core::UUID iStart, std::set<core::UUID>& ioTaken)
		-> std::vector<core::UUID> {
	std::vector<core::UUID> chain{iStart};
	ioTaken.insert(iStart);
	for (size_t i = 0; i < chain.size(); ++i) {
		const auto current = chain[i];
		for (const auto& link: iScript.links) {
			const bool forward = link.fromNode == current && isExecLink(iScript, link);
			const auto* source = link.toNode == current ? iScript.findNode(link.fromNode) : nullptr;
			const bool feeding = source != nullptr && isPureNode(*source);
			auto next = core::UUID{0};
			if (forward)
				next = link.toNode;
			else if (feeding)
				next = link.fromNode;
			if (next != 0 && !ioTaken.contains(next)) {
				ioTaken.insert(next);
				chain.push_back(next);
			}
		}
	}
	return chain;
}

}// namespace

auto VisualScriptDocument::groupNodes(const std::span<const core::UUID> iNodes, const std::string& iTitle)
		-> core::UUID {
	constexpr float margin = 24.f;
	constexpr float header = 28.f;
	const auto box = boundsOf(m_script, iNodes);
	if (!box.has_value())
		return core::UUID{0};
	auto next = m_script;
	const core::UUID id{};
	next.groups.push_back(
			{.id = id,
			 .title = iTitle,
			 .position = {(*box)[0][0] - margin, (*box)[0][1] - margin - header},
			 .size = {(*box)[1][0] - (*box)[0][0] + 2.f * margin, (*box)[1][1] - (*box)[0][1] + 2.f * margin + header},
			 .color = {}});
	commit(std::move(next), "Group Nodes");
	return id;
}

void VisualScriptDocument::setGroup(const vs::GraphGroup& iGroup) {
	auto next = m_script;
	const auto found = std::ranges::find(next.groups, iGroup.id, &vs::GraphGroup::id);
	if (found == next.groups.end() || *found == iGroup)
		return;
	*found = iGroup;
	commit(std::move(next), "Edit Group", true);
}

auto VisualScriptDocument::straightenNodes(const std::span<const core::UUID> iNodes) -> size_t {
	auto next = m_script;
	std::vector<vs::GraphNode*> nodes;
	for (const auto id: iNodes)
		if (auto* node = next.findNode(id); node != nullptr)
			nodes.push_back(node);
	std::ranges::sort(nodes, {}, [](const vs::GraphNode* iNode) -> float { return iNode->position[0]; });
	size_t moved = 0;
	for (auto* node: nodes) {
		const auto incoming = [&](const vs::GraphLink& iLink) -> bool { return iLink.toNode == node->id; };
		const auto outgoing = [&](const vs::GraphLink& iLink) -> bool { return iLink.fromNode == node->id; };
		// The execution wire coming in first, else the first value wire coming in, else the first wire leaving.
		auto link = std::ranges::find_if(next.links, [&](const vs::GraphLink& iLink) -> bool {
			return incoming(iLink) && isExecLink(next, iLink);
		});
		if (link == next.links.end())
			link = std::ranges::find_if(next.links, incoming);
		const bool leaving = link == next.links.end();
		if (leaving)
			link = std::ranges::find_if(next.links, outgoing);
		if (link == next.links.end())
			continue;
		const auto* other = next.findNode(leaving ? link->toNode : link->fromNode);
		if (other == nullptr || other == node)
			continue;
		const auto otherPin = pinHeight(next, *other, leaving ? link->toPin : link->fromPin, !leaving);
		const auto ownPin = pinHeight(next, *node, leaving ? link->fromPin : link->toPin, leaving);
		if (!otherPin.has_value() || !ownPin.has_value())
			continue;
		const float target = other->position[1] + *otherPin - *ownPin;
		if (std::abs(node->position[1] - target) < 0.5f)
			continue;
		node->position[1] = target;
		link->waypoints.clear();
		++moved;
	}
	if (moved > 0)
		commit(std::move(next), "Straighten Links");
	return moved;
}

void VisualScriptDocument::check() {
	compileIfStale();
	m_checkResults = vs::checkTypes(m_script, typeChecker());
	m_checked = true;
}

auto VisualScriptDocument::groupEvents() -> size_t {
	constexpr float margin = 24.f;
	constexpr float header = 28.f;
	std::set<core::UUID> taken;
	for (const auto& node: m_script.nodes)
		if (std::ranges::any_of(m_script.groups,
								[&](const vs::GraphGroup& iGroup) -> bool { return iGroup.holds(node); }))
			taken.insert(node.id);
	std::vector<std::pair<vs::GraphGroup, std::vector<core::UUID>>> made;
	for (const auto& node: m_script.nodes) {
		const auto* type = vs::findNodeType(node.type);
		if (type == nullptr || taken.contains(node.id) ||
			(type->kind != vs::NodeKind::Event && type->kind != vs::NodeKind::CustomEvent &&
			 type->kind != vs::NodeKind::FunctionEntry))
			continue;
		made.push_back({{.id = {}, .title = getNodeTitle(node, *type), .position = {}, .size = {}, .color = {}},
						collectChain(m_script, node.id, taken)});
	}
	const auto fit = [&](std::pair<vs::GraphGroup, std::vector<core::UUID>>& ioGroup) -> void {
		const auto box = boundsOf(m_script, ioGroup.second);
		ioGroup.first.position = {(*box)[0][0] - margin, (*box)[0][1] - margin - header};
		ioGroup.first.size = {(*box)[1][0] - (*box)[0][0] + 2.f * margin,
							  (*box)[1][1] - (*box)[0][1] + 2.f * margin + header};
	};
	std::ranges::for_each(made, fit);
	// Chains whose frames cross share one group: two frames over each other would read as nested.
	for (bool merged = true; merged;) {
		merged = false;
		for (size_t i = 0; i < made.size() && !merged; ++i)
			for (size_t j = i + 1; j < made.size() && !merged; ++j) {
				if (!overlaps(made[i].first, made[j].first))
					continue;
				made[i].first.title += " + " + made[j].first.title;
				made[i].second.insert(made[i].second.end(), made[j].second.begin(), made[j].second.end());
				made.erase(made.begin() + static_cast<std::ptrdiff_t>(j));
				fit(made[i]);
				merged = true;
			}
	}
	if (made.empty())
		return 0;
	auto next = m_script;
	const auto colors = gui::widgets::getLinkColors();
	for (size_t i = 0; i < made.size(); ++i) {
		made[i].first.color = colors[(next.groups.size() + i) % colors.size()].name;
		next.groups.push_back(made[i].first);
	}
	commit(std::move(next), "Group by Events");
	return made.size();
}

void VisualScriptDocument::removeGroup(const core::UUID iGroup, const bool iWithNodes) {
	const auto found = std::ranges::find(m_script.groups, iGroup, &vs::GraphGroup::id);
	if (found == m_script.groups.end())
		return;
	auto next = m_script;
	if (iWithNodes)
		for (const auto& node: m_script.nodes)
			if (found->holds(node))
				next.removeNode(node.id);
	std::erase_if(next.groups, [iGroup](const vs::GraphGroup& iEntry) -> bool { return iEntry.id == iGroup; });
	commit(std::move(next), iWithNodes ? "Delete Group" : "Ungroup");
}

namespace {

using ExecPin = std::pair<uint64_t, std::string>;

// Whether the nodes can go into a function, and whether all of them are pure; empty when one cannot.
auto collapsePurity(const vs::VisualScript& iScript, const std::span<const core::UUID> iNodes) -> std::optional<bool> {
	bool pure = true;
	for (const auto id: iNodes) {
		const auto* node = iScript.findNode(id);
		const auto* type = node == nullptr ? nullptr : vs::findNodeType(node->type);
		if (type == nullptr || type->kind == vs::NodeKind::Event || type->kind == vs::NodeKind::CustomEvent ||
			type->kind == vs::NodeKind::FunctionEntry || type->kind == vs::NodeKind::FunctionReturn) {
			OWL_WARN("VisualScriptDocument: Events and function entries or returns cannot go into a function.")
			return std::nullopt;
		}
		pure = pure && type->pure;
	}
	return pure;
}

auto pinTypeOf(const vs::VisualScript& iScript, const core::UUID iNode, const std::string& iPin, const bool iOutput)
		-> vs::PinType {
	const auto* node = iScript.findNode(iNode);
	if (node == nullptr)
		return vs::PinType::Any;
	const auto pins = vs::getNodePins(iScript, *node);
	const auto& side = iOutput ? pins.outputs : pins.inputs;
	const auto found = std::ranges::find(side, iPin, &vs::PinSpec::name);
	return found == side.end() ? vs::PinType::Any : found->type;
}

// The execution pins entering the selection and the ones leaving it.
auto findExecBoundary(const vs::VisualScript& iScript, const std::set<uint64_t>& iInside, const auto& iPinType)
		-> std::pair<std::set<ExecPin>, std::set<ExecPin>> {
	std::set<ExecPin> execTargets;
	std::set<ExecPin> execSources;
	for (const auto& link: iScript.links) {
		if (iPinType(link.fromNode, link.fromPin, true) != vs::PinType::Exec)
			continue;
		const bool fromInside = iInside.contains(static_cast<uint64_t>(link.fromNode));
		const bool toInside = iInside.contains(static_cast<uint64_t>(link.toNode));
		if (!fromInside && toInside)
			execTargets.emplace(static_cast<uint64_t>(link.toNode), link.toPin);
		if (fromInside && !toInside)
			execSources.emplace(static_cast<uint64_t>(link.fromNode), link.fromPin);
	}
	return {std::move(execTargets), std::move(execSources)};
}

}// namespace

auto VisualScriptDocument::collapseToFunction(const std::span<const core::UUID> iNodes) -> std::string {
	const std::set<uint64_t> inside(iNodes.begin(), iNodes.end());
	const auto isInside = [&inside](const core::UUID iNode) -> bool {
		return inside.contains(static_cast<uint64_t>(iNode));
	};
	const auto purity = collapsePurity(m_script, iNodes);
	if (!purity.has_value())
		return {};
	const bool pure = *purity;
	const auto box = boundsOf(m_script, iNodes);
	if (!box.has_value())
		return {};
	const auto pinType = [this](const core::UUID iNode, const std::string& iPin, const bool iOutput) -> vs::PinType {
		return pinTypeOf(m_script, iNode, iPin, iOutput);
	};
	using Pin = std::pair<uint64_t, std::string>;
	const auto [execTargets, execSources] = findExecBoundary(m_script, inside, pinType);
	if ((!pure && execTargets.size() != 1) || execSources.size() > 1) {
		OWL_WARN("VisualScriptDocument: A function needs one execution entry and one exit at most.")
		return {};
	}
	std::string name = "new_function";
	for (int i = 2; m_script.findFunction(name) != nullptr || !vs::isValidName(name); ++i)
		name = std::format("new_function_{}", i);

	auto next = m_script;
	vs::GraphFunction function{.name = name,
							   .inputs = {},
							   .outputs = {},
							   .macro = false,
							   .exits = {"Then"},
							   .exported = false,
							   .category = {},
							   .pure = pure};
	float bottom = (*box)[1][1];
	for (const auto& node: m_script.nodes)
		bottom = std::max(bottom, node.position[1] + layoutNode(m_script, node, measureText).size[1]);
	const std::array shift{0.f, bottom + 300.f - (*box)[0][1]};
	const vs::GraphNode entry{.id = core::UUID{},
							  .type = "func.entry",
							  .position = {(*box)[0][0] - 260.f, (*box)[0][1] + shift[1]},
							  .values = {{"function", name}}};
	const vs::GraphNode ret{.id = core::UUID{},
							.type = "func.return",
							.position = {(*box)[1][0] + 80.f, (*box)[0][1] + shift[1]},
							.values = {{"function", name}}};
	const vs::GraphNode call{.id = core::UUID{},
							 .type = pure ? "func.pure" : "func.call",
							 .position = (*box)[0],
							 .values = {{"function", name}}};
	std::set<std::string> parameterNames;
	std::set<std::string> resultNames;
	std::map<Pin, std::string> parameters;
	std::map<Pin, std::string> results;
	std::vector<vs::GraphLink> links;
	const auto add = [&links](const core::UUID iFrom, const std::string& iFromPin, const core::UUID iTo,
							  const std::string& iToPin) -> void {
		const vs::GraphLink link{.fromNode = iFrom,
								 .fromPin = iFromPin,
								 .toNode = iTo,
								 .toPin = iToPin,
								 .waypoints = {}};
		if (std::ranges::find(links, link) == links.end())
			links.push_back(link);
	};
	for (const auto& link: m_script.links) {
		const bool fromInside = isInside(link.fromNode);
		const bool toInside = isInside(link.toNode);
		const Pin source{static_cast<uint64_t>(link.fromNode), link.fromPin};
		const bool exec = pinType(link.fromNode, link.fromPin, true) == vs::PinType::Exec;
		if (fromInside == toInside) {
			auto kept = link;
			if (fromInside)
				for (auto& [x, y]: kept.waypoints) y += shift[1];
			links.push_back(std::move(kept));
		} else if (exec && toInside) {
			add(link.fromNode, link.fromPin, call.id, "Exec");
			add(entry.id, "Then", link.toNode, link.toPin);
		} else if (exec) {
			add(call.id, "Then", link.toNode, link.toPin);
			add(link.fromNode, link.fromPin, ret.id, "Exec");
		} else if (toInside) {
			auto [it, added] = parameters.try_emplace(source);
			if (added) {
				it->second = uniqueName(link.toPin, parameterNames);
				function.inputs.push_back({.name = it->second, .type = pinType(link.fromNode, link.fromPin, true)});
			}
			add(link.fromNode, link.fromPin, call.id, it->second);
			add(entry.id, it->second, link.toNode, link.toPin);
		} else {
			auto [it, added] = results.try_emplace(source);
			if (added) {
				it->second = uniqueName(link.fromPin, resultNames);
				function.outputs.push_back({.name = it->second, .type = pinType(link.fromNode, link.fromPin, true)});
			}
			add(link.fromNode, link.fromPin, ret.id, it->second);
			add(call.id, it->second, link.toNode, link.toPin);
		}
	}
	if (pure)
		add(entry.id, "Then", ret.id, "Exec");
	next.links = std::move(links);
	for (auto& node: next.nodes)
		if (isInside(node.id))
			node.position[1] += shift[1];
	next.nodes.push_back(entry);
	next.nodes.push_back(ret);
	next.nodes.push_back(call);
	next.functions.push_back(std::move(function));
	next.groups.push_back({.id = core::UUID{},
						   .title = name,
						   .position = {entry.position[0] - 24.f, entry.position[1] - 52.f},
						   .size = {ret.position[0] + 240.f - entry.position[0], (*box)[1][1] - (*box)[0][1] + 100.f},
						   .color = {}});
	commit(std::move(next), "Set as Function");
	m_view.setSelection({call.id});
	return name;
}

namespace {

// The body of a function: what its entry reaches, and the pure nodes that feed it.
auto findFunctionBody(const vs::VisualScript& iScript, const std::string& iName) -> std::set<uint64_t> {
	std::set<uint64_t> body;
	std::vector<core::UUID> pending;
	for (const auto& node: iScript.nodes)
		if (node.type == "func.entry" && valueOf(node, "function") == iName)
			pending.push_back(node.id);
	while (!pending.empty()) {
		const auto id = pending.back();
		pending.pop_back();
		if (!body.insert(static_cast<uint64_t>(id)).second)
			continue;
		for (const auto& link: iScript.links) {
			if (link.fromNode == id)
				pending.push_back(link.toNode);
			if (link.toNode == id)
				if (const auto* from = iScript.findNode(link.fromNode); from != nullptr)
					if (const auto* type = vs::findNodeType(from->type); type != nullptr && type->pure)
						pending.push_back(link.fromNode);
		}
	}
	return body;
}

}// namespace

auto VisualScriptDocument::moveFunctionToLibrary(const std::string& iName, const std::filesystem::path& iAssetDirectory,
												 const std::string& iLibrary) -> bool {
	const auto* function = m_script.findFunction(iName);
	if (function == nullptr || function->macro || !vs::isVisualScriptPath(iLibrary)) {
		OWL_WARN("VisualScriptDocument: '{}' cannot move to the library '{}'.", iName, iLibrary)
		return false;
	}
	const auto file = iAssetDirectory / iLibrary;
	vs::VisualScript library;
	if (std::filesystem::exists(file)) {
		auto read = vs::deserialize(platform::fileToString(file), file.string());
		if (!read || read->findFunction(iName) != nullptr) {
			OWL_WARN("VisualScriptDocument: The library '{}' cannot take the function '{}'.", iLibrary, iName)
			return false;
		}
		library = std::move(*read);
	}
	const auto body = findFunctionBody(m_script, iName);
	const auto inBody = [&body](const core::UUID iNode) -> bool { return body.contains(static_cast<uint64_t>(iNode)); };
	auto next = m_script;
	library.functions.push_back(*function);
	for (const auto& node: m_script.nodes)
		if (inBody(node.id))
			library.nodes.push_back(node);
	for (const auto& link: m_script.links)
		if (inBody(link.fromNode) && inBody(link.toNode))
			library.links.push_back(link);
	std::erase_if(next.nodes, [&inBody](const vs::GraphNode& iNode) -> bool { return inBody(iNode.id); });
	std::erase_if(next.links, [&inBody](const vs::GraphLink& iLink) -> bool {
		return inBody(iLink.fromNode) || inBody(iLink.toNode);
	});
	std::erase_if(next.functions, [&iName](const vs::GraphFunction& iEntry) -> bool { return iEntry.name == iName; });
	for (auto& node: next.nodes)
		if ((node.type == "func.call" || node.type == "func.pure") && valueOf(node, "function") == iName &&
			valueOf(node, "library").empty())
			node.values["library"] = iLibrary;
	std::error_code error;
	std::filesystem::create_directories(file.parent_path(), error);
	if (!platform::writeFileAtomic(file, vs::serialize(library))) {
		OWL_ERROR("VisualScriptDocument: Cannot write the library '{}'.", file.string())
		return false;
	}
	vs::clearLibraryCache();
	m_libraryScanFrame = -1000;
	commit(std::move(next), "Move Function to Library");
	return true;
}

}// namespace owl::nest
