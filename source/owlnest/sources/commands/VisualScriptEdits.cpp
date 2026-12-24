/**
 * @file VisualScriptEdits.cpp
 * @author Silmaen
 * @date 23/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "VisualScriptEdits.h"
#include "VisualScriptLayout.h"

#include "core/Log.h"

#include <gui/widgets/NodeStyle.h>
#include <platform/AtomicFile.h>
#include <platform/FileUtils.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <iterator>
#include <map>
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

namespace owl::nest::vsedit {

namespace vs = script::visual;

namespace {

auto valueOf(const vs::GraphNode& iNode, const std::string& iKey) -> std::string {
	const auto it = iNode.values.find(iKey);
	return it == iNode.values.end() ? std::string{} : it->second;
}

// Canvas box around nodes: top-left, bottom-right.
auto boundsOf(const vs::VisualScript& iScript, std::span<const core::UUID> iNodes, const TextMeasure& iMeasure)
		-> std::optional<std::array<std::array<float, 2>, 2>> {
	std::optional<std::array<std::array<float, 2>, 2>> box;
	for (const auto id: iNodes) {
		const auto* node = iScript.findNode(id);
		if (node == nullptr)
			continue;
		const auto size = layoutNode(iScript, *node, iMeasure).size;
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
auto pinHeight(const vs::VisualScript& iScript, const vs::GraphNode& iNode, const std::string& iPin, const bool iOutput,
			   const TextMeasure& iMeasure) -> std::optional<float> {
	const auto pins = vs::getNodePins(iScript, iNode);
	const auto layout = layoutNode(iScript, iNode, iMeasure);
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

void renameFunctionLinks(vs::VisualScript& ioScript, const std::string& iName,
						 const std::map<std::string, std::string>& iInputs,
						 const std::map<std::string, std::string>& iOutputs) {
	for (auto& link: ioScript.links) {
		const auto* from = ioScript.findNode(link.fromNode);
		const auto* to = ioScript.findNode(link.toNode);
		const auto named = [&iName](const vs::GraphNode* iNode, const char* iType) -> bool {
			return iNode != nullptr && iNode->type == iType && valueOf(*iNode, "function") == iName &&
				   valueOf(*iNode, "library").empty();
		};
		if (((named(from, "func.call") || named(from, "func.pure")) && iOutputs.contains(link.fromPin)))
			link.fromPin = iOutputs.at(link.fromPin);
		if ((named(from, "func.entry") && iInputs.contains(link.fromPin)))
			link.fromPin = iInputs.at(link.fromPin);
		if (((named(to, "func.call") || named(to, "func.pure")) && iInputs.contains(link.toPin)))
			link.toPin = iInputs.at(link.toPin);
		if ((named(to, "func.return") && iOutputs.contains(link.toPin)))
			link.toPin = iOutputs.at(link.toPin);
	}
}

void eraseDanglingFunctionLinks(vs::VisualScript& ioScript) {
	std::erase_if(ioScript.links, [&ioScript](const vs::GraphLink& iLink) -> bool {
		for (const auto& [nodeId, pinName, output]:
			 {std::tuple{iLink.fromNode, iLink.fromPin, true}, std::tuple{iLink.toNode, iLink.toPin, false}}) {
			const auto* node = ioScript.findNode(nodeId);
			if (node == nullptr || !node->type.starts_with("func."))
				continue;
			const auto pins = vs::getNodePins(ioScript, *node);
			const auto& side = output ? pins.outputs : pins.inputs;
			if (std::ranges::find(side, pinName, &vs::PinSpec::name) == side.end())
				return true;
		}
		return false;
	});
}

}// namespace

auto addFunction(vs::VisualScript& ioScript, const bool iMacro, const std::array<float, 2> iCenter)
		-> std::pair<std::string, core::UUID> {
	auto next = ioScript;
	std::string name = iMacro ? "macro" : "function";
	const std::string base = name;
	for (uint32_t counter = 2; next.findFunction(name) != nullptr; ++counter)
		name = std::format("{}_{}", base, counter);
	next.functions.push_back(
			{.name = name,
			 .inputs = {},
			 .outputs = {},
			 .macro = iMacro,
			 .exits = iMacro ? std::vector<std::string>{"Then", "Else"} : std::vector<std::string>{"Then"},
			 .exported = false,
			 .category = {},
			 .pure = false});
	const auto& center = iCenter;
	const vs::GraphNode entry{.id = core::UUID{},
							  .type = "func.entry",
							  .position = {center[0] - 220.f, center[1]},
							  .values = {{"function", name}}};
	vs::GraphNode ret{.id = core::UUID{},
					  .type = "func.return",
					  .position = {center[0] + 80.f, center[1]},
					  .values = {{"function", name}}};
	if (iMacro)
		ret.values["exit"] = "Then";
	next.links.push_back({.fromNode = entry.id, .fromPin = "Then", .toNode = ret.id, .toPin = "Exec", .waypoints = {}});
	next.nodes.push_back(entry);
	next.nodes.push_back(std::move(ret));
	ioScript = std::move(next);
	return {name, entry.id};
}

auto removeFunction(vs::VisualScript& ioScript, const std::string& iName) -> bool {
	auto next = ioScript;
	if (std::erase_if(next.functions,
					  [&](const vs::GraphFunction& iFunction) -> bool { return iFunction.name == iName; }) == 0)
		return false;
	std::vector<core::UUID> doomed;
	for (const auto& node: next.nodes)
		if (node.type.starts_with("func.") && valueOf(node, "function") == iName && valueOf(node, "library").empty())
			doomed.push_back(node.id);
	for (const auto id: doomed) next.removeNode(id);
	ioScript = std::move(next);
	return true;
}

auto renameFunction(vs::VisualScript& ioScript, const std::string& iName, const std::string& iNewName) -> bool {
	if (iName == iNewName || ioScript.findFunction(iName) == nullptr || ioScript.findFunction(iNewName) != nullptr)
		return false;
	auto next = ioScript;
	for (auto& function: next.functions)
		if (function.name == iName)
			function.name = iNewName;
	for (auto& node: next.nodes)
		if (node.type.starts_with("func.") && valueOf(node, "function") == iName && valueOf(node, "library").empty())
			node.values["function"] = iNewName;
	ioScript = std::move(next);
	return true;
}

auto setFunction(vs::VisualScript& ioScript, const std::string& iName, vs::GraphFunction iFunction) -> bool {
	auto next = ioScript;
	const auto found = std::ranges::find(next.functions, iName, &vs::GraphFunction::name);
	if (found == next.functions.end())
		return false;
	iFunction.name = iName;
	if (iFunction.exits.empty())
		iFunction.exits = {"Then"};
	// A pin renamed in place keeps its links and the returns their exit.
	std::map<std::string, std::string> inputs;
	std::map<std::string, std::string> outputs;
	const auto renames = [](const auto& iBefore, const auto& iAfter, auto&& iKey,
							std::map<std::string, std::string>& oMap) -> void {
		if (iBefore.size() != iAfter.size())
			return;
		for (size_t i = 0; i < iBefore.size(); ++i)
			if (iKey(iBefore[i]) != iKey(iAfter[i]))
				oMap[iKey(iBefore[i])] = iKey(iAfter[i]);
	};
	const auto parameterName = [](const vs::GraphParameter& iParameter) -> std::string { return iParameter.name; };
	const auto exitName = [](const std::string& iExit) -> std::string { return iExit; };
	renames(found->inputs, iFunction.inputs, parameterName, inputs);
	renames(found->outputs, iFunction.outputs, parameterName, outputs);
	renames(found->exits, iFunction.exits, exitName, outputs);
	renameFunctionLinks(next, iName, inputs, outputs);
	for (auto& node: next.nodes)
		if (node.type == "func.return" && valueOf(node, "function") == iName && outputs.contains(valueOf(node, "exit")))
			node.values["exit"] = outputs.at(valueOf(node, "exit"));
	*found = std::move(iFunction);
	eraseDanglingFunctionLinks(next);
	for (auto& node: next.nodes)
		if (node.type == "func.return" && valueOf(node, "function") == iName && found->exits.size() > 1 &&
			!std::ranges::contains(found->exits, valueOf(node, "exit")))
			node.values["exit"] = found->exits.front();
	ioScript = std::move(next);
	return true;
}

auto addCustomNode(vs::VisualScript& ioScript, const std::array<float, 2> iCenter)
		-> std::pair<std::string, core::UUID> {
	auto next = ioScript;
	std::string name = "custom";
	for (uint32_t counter = 2; next.findCustomNode(name) != nullptr || next.findFunction(name) != nullptr; ++counter)
		name = std::format("custom_{}", counter);
	next.customNodes.push_back({.name = name,
								.title = "Custom",
								.inputs = {{.name = "value", .type = vs::PinType::Number}},
								.outputs = {{.name = "result", .type = vs::PinType::Number}},
								.code = "return value",
								.pure = true});
	const auto& center = iCenter;
	const vs::GraphNode call{.id = core::UUID{},
							 .type = "custom.pure",
							 .position = {center[0] - 60.f, center[1] - 30.f},
							 .values = {{"custom", name}}};
	next.nodes.push_back(call);
	ioScript = std::move(next);
	return {name, call.id};
}

auto removeCustomNode(vs::VisualScript& ioScript, const std::string& iName) -> bool {
	auto next = ioScript;
	if (std::erase_if(next.customNodes, [&](const vs::CustomNode& iCustom) -> bool { return iCustom.name == iName; }) ==
		0)
		return false;
	std::vector<core::UUID> doomed;
	for (const auto& node: next.nodes)
		if (node.type.starts_with("custom.") && valueOf(node, "custom") == iName)
			doomed.push_back(node.id);
	for (const auto id: doomed) next.removeNode(id);
	ioScript = std::move(next);
	return true;
}

auto renameCustomNode(vs::VisualScript& ioScript, const std::string& iName, const std::string& iNewName) -> bool {
	if (iName == iNewName || ioScript.findCustomNode(iName) == nullptr ||
		ioScript.findCustomNode(iNewName) != nullptr || ioScript.findFunction(iNewName) != nullptr)
		return false;
	auto next = ioScript;
	for (auto& custom: next.customNodes)
		if (custom.name == iName)
			custom.name = iNewName;
	for (auto& node: next.nodes)
		if (node.type.starts_with("custom.") && valueOf(node, "custom") == iName)
			node.values["custom"] = iNewName;
	ioScript = std::move(next);
	return true;
}

auto setCustomNode(vs::VisualScript& ioScript, const std::string& iName, vs::CustomNode iCustom) -> bool {
	auto next = ioScript;
	const auto found = std::ranges::find(next.customNodes, iName, &vs::CustomNode::name);
	if (found == next.customNodes.end())
		return false;
	iCustom.name = iName;
	const auto renamed = [](const std::vector<vs::GraphParameter>& iBefore,
							const std::vector<vs::GraphParameter>& iAfter) -> std::map<std::string, std::string> {
		std::map<std::string, std::string> out;
		if (iBefore.size() == iAfter.size())
			for (size_t i = 0; i < iBefore.size(); ++i)
				if (iBefore[i].name != iAfter[i].name)
					out[iBefore[i].name] = iAfter[i].name;
		return out;
	};
	const auto inputs = renamed(found->inputs, iCustom.inputs);
	const auto outputs = renamed(found->outputs, iCustom.outputs);
	const auto isCall = [&iName](const vs::GraphNode* iNode) -> bool {
		return iNode != nullptr && iNode->type.starts_with("custom.") && valueOf(*iNode, "custom") == iName;
	};
	for (auto& link: next.links) {
		if (isCall(next.findNode(link.fromNode)) && outputs.contains(link.fromPin))
			link.fromPin = outputs.at(link.fromPin);
		if (isCall(next.findNode(link.toNode)) && inputs.contains(link.toPin))
			link.toPin = inputs.at(link.toPin);
	}
	for (auto& node: next.nodes)
		if (isCall(&node)) {
			node.type = iCustom.pure ? "custom.pure" : "custom.call";
			for (const auto& [before, after]: inputs)
				if (const auto value = node.values.extract(before); !value.empty())
					node.values[after] = value.mapped();
		}
	*found = std::move(iCustom);
	std::erase_if(next.links, [&](const vs::GraphLink& iLink) -> bool {
		for (const auto& [nodeId, pinName, output]:
			 {std::tuple{iLink.fromNode, iLink.fromPin, true}, std::tuple{iLink.toNode, iLink.toPin, false}}) {
			const auto* node = next.findNode(nodeId);
			if (!isCall(node))
				continue;
			const auto pins = vs::getNodePins(next, *node);
			const auto& side = output ? pins.outputs : pins.inputs;
			if (std::ranges::find(side, pinName, &vs::PinSpec::name) == side.end())
				return true;
		}
		return false;
	});
	ioScript = std::move(next);
	return true;
}

auto setFunctionPure(vs::VisualScript& ioScript, const std::string& iName, const bool iPure) -> bool {
	auto next = ioScript;
	const auto found = std::ranges::find(next.functions, iName, &vs::GraphFunction::name);
	if (found == next.functions.end() || found->macro)
		return false;
	found->pure = iPure;
	std::set<uint64_t> calls;
	for (auto& node: next.nodes)
		if ((node.type == "func.call" || node.type == "func.pure") && valueOf(node, "function") == iName &&
			valueOf(node, "library").empty()) {
			node.type = iPure ? "func.pure" : "func.call";
			calls.insert(static_cast<uint64_t>(node.id));
		}
	// A pure call has no execution pins: the links of its old ones go.
	std::erase_if(next.links, [&](const vs::GraphLink& iLink) -> bool {
		const auto touches = [&](const core::UUID iNode, const std::string& iPin) -> bool {
			if (!calls.contains(static_cast<uint64_t>(iNode)))
				return false;
			const auto* node = next.findNode(iNode);
			const auto pins = vs::getNodePins(next, *node);
			const auto has = [&iPin](const std::vector<vs::PinSpec>& iPins) -> bool {
				return std::ranges::any_of(iPins,
										   [&iPin](const vs::PinSpec& iSpec) -> bool { return iSpec.name == iPin; });
			};
			return !has(pins.inputs) && !has(pins.outputs);
		};
		return touches(iLink.fromNode, iLink.fromPin) || touches(iLink.toNode, iLink.toPin);
	});
	ioScript = std::move(next);
	return true;
}

auto groupNodes(vs::VisualScript& ioScript, const std::span<const core::UUID> iNodes, const std::string& iTitle,
				const TextMeasure& iMeasure) -> core::UUID {
	constexpr float margin = 24.f;
	constexpr float header = 28.f;
	const auto box = boundsOf(ioScript, iNodes, iMeasure);
	if (!box.has_value())
		return core::UUID{0};
	auto next = ioScript;
	const core::UUID id{};
	next.groups.push_back(
			{.id = id,
			 .title = iTitle,
			 .position = {(*box)[0][0] - margin, (*box)[0][1] - margin - header},
			 .size = {(*box)[1][0] - (*box)[0][0] + 2.f * margin, (*box)[1][1] - (*box)[0][1] + 2.f * margin + header},
			 .color = {}});
	ioScript = std::move(next);
	return id;
}

auto straightenNodes(vs::VisualScript& ioScript, const std::span<const core::UUID> iNodes, const TextMeasure& iMeasure)
		-> size_t {
	auto next = ioScript;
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
		const auto otherPin = pinHeight(next, *other, leaving ? link->toPin : link->fromPin, !leaving, iMeasure);
		const auto ownPin = pinHeight(next, *node, leaving ? link->fromPin : link->toPin, leaving, iMeasure);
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
		ioScript = std::move(next);
	return moved;
}

auto groupEvents(vs::VisualScript& ioScript, const TextMeasure& iMeasure) -> size_t {
	constexpr float margin = 24.f;
	constexpr float header = 28.f;
	std::set<core::UUID> taken;
	for (const auto& node: ioScript.nodes)
		if (std::ranges::any_of(ioScript.groups,
								[&](const vs::GraphGroup& iGroup) -> bool { return iGroup.holds(node); }))
			taken.insert(node.id);
	std::vector<std::pair<vs::GraphGroup, std::vector<core::UUID>>> made;
	for (const auto& node: ioScript.nodes) {
		const auto* type = vs::findNodeType(node.type);
		if (type == nullptr || taken.contains(node.id) ||
			(type->kind != vs::NodeKind::Event && type->kind != vs::NodeKind::CustomEvent &&
			 type->kind != vs::NodeKind::FunctionEntry))
			continue;
		made.push_back({{.id = {}, .title = getNodeTitle(node, *type), .position = {}, .size = {}, .color = {}},
						collectChain(ioScript, node.id, taken)});
	}
	const auto fit = [&](std::pair<vs::GraphGroup, std::vector<core::UUID>>& ioGroup) -> void {
		const auto box = boundsOf(ioScript, ioGroup.second, iMeasure);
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
	auto next = ioScript;
	const auto colors = gui::widgets::getLinkColors();
	for (size_t i = 0; i < made.size(); ++i) {
		made[i].first.color = colors[(next.groups.size() + i) % colors.size()].name;
		next.groups.push_back(made[i].first);
	}
	ioScript = std::move(next);
	return made.size();
}

auto removeGroup(vs::VisualScript& ioScript, const core::UUID iGroup, const bool iWithNodes) -> bool {
	const auto found = std::ranges::find(ioScript.groups, iGroup, &vs::GraphGroup::id);
	if (found == ioScript.groups.end())
		return false;
	auto next = ioScript;
	if (iWithNodes)
		for (const auto& node: ioScript.nodes)
			if (found->holds(node))
				next.removeNode(node.id);
	std::erase_if(next.groups, [iGroup](const vs::GraphGroup& iEntry) -> bool { return iEntry.id == iGroup; });
	ioScript = std::move(next);
	return true;
}

auto collapseToFunction(vs::VisualScript& ioScript, const std::span<const core::UUID> iNodes,
						const TextMeasure& iMeasure) -> std::optional<std::pair<std::string, core::UUID>> {
	const std::set<uint64_t> inside(iNodes.begin(), iNodes.end());
	const auto isInside = [&inside](const core::UUID iNode) -> bool {
		return inside.contains(static_cast<uint64_t>(iNode));
	};
	const auto purity = collapsePurity(ioScript, iNodes);
	if (!purity.has_value())
		return {};
	const bool pure = *purity;
	const auto box = boundsOf(ioScript, iNodes, iMeasure);
	if (!box.has_value())
		return {};
	const auto pinType = [&ioScript](const core::UUID iNode, const std::string& iPin,
									 const bool iOutput) -> vs::PinType {
		return pinTypeOf(ioScript, iNode, iPin, iOutput);
	};
	using Pin = std::pair<uint64_t, std::string>;
	const auto [execTargets, execSources] = findExecBoundary(ioScript, inside, pinType);
	if ((!pure && execTargets.size() != 1) || execSources.size() > 1) {
		OWL_WARN("VisualScriptDocument: A function needs one execution entry and one exit at most.")
		return {};
	}
	std::string name = "new_function";
	for (int i = 2; ioScript.findFunction(name) != nullptr || !vs::isValidName(name); ++i)
		name = std::format("new_function_{}", i);

	auto next = ioScript;
	vs::GraphFunction function{.name = name,
							   .inputs = {},
							   .outputs = {},
							   .macro = false,
							   .exits = {"Then"},
							   .exported = false,
							   .category = {},
							   .pure = pure};
	float bottom = (*box)[1][1];
	for (const auto& node: ioScript.nodes)
		bottom = std::max(bottom, node.position[1] + layoutNode(ioScript, node, iMeasure).size[1]);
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
	for (const auto& link: ioScript.links) {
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
	ioScript = std::move(next);
	return std::pair{name, call.id};
}

auto moveFunctionToLibrary(vs::VisualScript& ioScript, const std::string& iName,
						   const std::filesystem::path& iAssetDirectory, const std::string& iLibrary) -> bool {
	const auto* function = ioScript.findFunction(iName);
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
	const auto body = findFunctionBody(ioScript, iName);
	const auto inBody = [&body](const core::UUID iNode) -> bool { return body.contains(static_cast<uint64_t>(iNode)); };
	auto next = ioScript;
	library.functions.push_back(*function);
	for (const auto& node: ioScript.nodes)
		if (inBody(node.id))
			library.nodes.push_back(node);
	for (const auto& link: ioScript.links)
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
	ioScript = std::move(next);
	return true;
}

auto setPinSplit(vs::VisualScript& ioScript, const core::UUID iNode, const std::string& iGroup, const bool iSplit)
		-> bool {
	auto next = ioScript;
	auto* node = next.findNode(iNode);
	if (node == nullptr)
		return false;
	const auto key = std::string{vs::g_SplitPrefix} + iGroup;
	const auto components = componentNames(ioScript, *ioScript.findNode(iNode), iGroup);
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
	ioScript = std::move(next);
	return true;
}

auto pasteNodes(vs::VisualScript& ioScript, const std::string& iText, const std::array<float, 2> iOffset)
		-> std::vector<core::UUID> {
	auto part = vs::deserialize(iText, "clipboard");
	if (!part || part->nodes.empty())
		return {};
	auto next = ioScript;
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
	ioScript = std::move(next);
	return pasted;
}

auto setListItemCount(vs::VisualScript& ioScript, const core::UUID iNode, const size_t iCount) -> bool {
	auto next = ioScript;
	auto* node = next.findNode(iNode);
	if (node == nullptr)
		return false;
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
	ioScript = std::move(next);
	return true;
}

auto insertReroute(vs::VisualScript& ioScript, const size_t iLink, const std::array<float, 2> iPosition) -> core::UUID {
	const core::UUID id{};
	ioScript.nodes.push_back({.id = id, .type = std::string{vs::g_RerouteNode}, .position = iPosition, .values = {}});
	const auto& link = ioScript.links[iLink];
	ioScript.links.push_back(
			{.fromNode = id, .fromPin = "Out", .toNode = link.toNode, .toPin = link.toPin, .waypoints = {}});
	auto& head = ioScript.links[iLink];
	head.toNode = id;
	head.toPin = "In";
	head.waypoints.clear();
	return id;
}

// Pins a grouped pin of the node stands for, whether it is split or not.
auto componentNames(const vs::VisualScript& iScript, const vs::GraphNode& iNode, const std::string& iGroup)
		-> std::vector<std::string> {
	std::vector<std::string> out;
	const auto pins = vs::getNodePins(iScript, iNode);
	for (const auto* side: {&pins.inputs, &pins.outputs})
		for (const auto& pin: *side) {
			if (pin.group != iGroup)
				continue;
			if (pin.name == iGroup)
				return pin.components;
			out.push_back(pin.name);
		}
	return out;
}

}// namespace owl::nest::vsedit
