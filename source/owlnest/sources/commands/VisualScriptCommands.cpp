/**
 * @file VisualScriptCommands.cpp
 * @author Silmaen
 * @date 23/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "VisualScriptCommands.h"
#include "VisualScriptCommandsInternal.h"

#include "CommandRegistry.h"
#include "DocumentCommands.h"

#include <platform/AtomicFile.h>
#include <script/ScriptEngine.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace owl::nest::commands {

VisualScriptEditor::~VisualScriptEditor() = default;

namespace vsc {

auto fail(const CommandError iError, std::string iMessage) -> unexpected<CommandFailure> {
	return unexpected<CommandFailure>{CommandFailure{.error = iError, .message = std::move(iMessage)}};
}

auto unchanged() -> unexpected<CommandFailure> { return fail(CommandError::NotApplicable, "nothing changes"); }

auto parseId(std::string_view iText) -> std::optional<core::UUID> {
	while (!iText.empty() && iText.front() == ' ') iText.remove_prefix(1);
	while (!iText.empty() && iText.back() == ' ') iText.remove_suffix(1);
	uint64_t value = 0;
	if (const auto [end, error] = std::from_chars(iText.data(), iText.data() + iText.size(), value);
		error != std::errc{} || end != iText.data() + iText.size() || iText.empty())
		return std::nullopt;
	return core::UUID{value};
}

auto idText(const core::UUID iId) -> std::string { return std::format("{}", static_cast<uint64_t>(iId)); }

auto nodeArg(const vs::VisualScript& iScript, const CommandArgs& iArgs, const std::string& iName)
		-> expected<core::UUID, CommandFailure> {
	const auto text = iArgs.getText(iName);
	const auto id = parseId(text);
	if (!id || iScript.findNode(*id) == nullptr)
		return fail(CommandError::InvalidArgument, std::format("no node `{}`", text));
	return *id;
}

auto nodesArg(const vs::VisualScript& iScript, const CommandArgs& iArgs, const bool iRequired)
		-> expected<std::vector<core::UUID>, CommandFailure> {
	std::vector<core::UUID> nodes;
	for (const auto part: std::string_view{iArgs.getText("nodes")} | std::views::split(',')) {
		const std::string_view text{part.begin(), part.end()};
		if (text.find_first_not_of(' ') == std::string_view::npos)
			continue;
		const auto id = parseId(text);
		if (!id || iScript.findNode(*id) == nullptr)
			return fail(CommandError::InvalidArgument, std::format("no node `{}`", text));
		if (!std::ranges::contains(nodes, *id))
			nodes.push_back(*id);
	}
	if (nodes.empty() && iRequired)
		return fail(CommandError::InvalidArgument, "`nodes` names no node");
	return nodes;
}

// The pin `iName` of a node, on its outputs or its inputs.
auto findPin(const vs::VisualScript& iScript, const core::UUID iNode, const std::string& iName, const bool iOutput)
		-> std::optional<vs::PinSpec> {
	const auto pins = vs::getNodePins(iScript, *iScript.findNode(iNode));
	const auto& side = iOutput ? pins.outputs : pins.inputs;
	const auto found = std::ranges::find(side, iName, &vs::PinSpec::name);
	return found == side.end() ? std::nullopt : std::optional{*found};
}

auto text(const char* iName, const char* iDescription, const bool iRequired) -> ArgSpec {
	return {.name = iName, .type = ArgType::Text, .required = iRequired, .description = iDescription};
}

auto vec2(const char* iName, const char* iDescription) -> ArgSpec {
	return {.name = iName, .type = ArgType::Vec2, .description = iDescription};
}

auto flag(const char* iName, const char* iDescription) -> ArgSpec {
	return {.name = iName, .type = ArgType::Bool, .description = iDescription, .defaultValue = ArgValue{false}};
}

}// namespace vsc

namespace {

using vsc::Edit;
using vsc::fail;
using vsc::findPin;
using vsc::flag;
using vsc::GraphEdit;
using vsc::idText;
using vsc::nodeArg;
using vsc::nodesArg;
using vsc::parseId;
using vsc::text;
using vsc::unchanged;
using vsc::vec2;
namespace vs = script::visual;

// The node values that are settings of the node, not values of its input pins.
constexpr std::array<std::string_view, 7> g_settings{"variable", "function", "library", "exit",
													 "custom",   "module",   "count"};

auto isScriptPath(const std::filesystem::path& iPath) -> bool {
	return iPath.extension() == vs::g_VisualScriptExtension;
}

// Find the document of `path`, edit a copy of its graph, then hand it the result as one undo entry.
auto graphRunner(GraphEdit iEdit) -> CommandSpec::Runner {
	return [edit = iEdit](const CommandContext& iContext,
						  const CommandArgs& iArgs) -> expected<CommandResult, CommandFailure> {
		const std::filesystem::path path{iArgs.getText("path")};
		if (!isScriptPath(path))
			return fail(CommandError::InvalidArgument, "`path` must end with `.owlvs`");
		auto* editor = iContext.documents != nullptr ? iContext.documents->openVisualScript(path) : nullptr;
		if (editor == nullptr)
			return fail(CommandError::NotApplicable, std::format("cannot open {} in an editor tab", path.string()));
		auto next = editor->visualScript();
		auto done = edit(next, iArgs, *editor);
		if (!done)
			return unexpected<CommandFailure>{done.error()};
		if (!editor->applyGraph(std::move(next), done->description, done->merge))
			return unchanged();
		done->data.emplace("path", path.generic_string());
		return CommandResult{.entity = core::UUID{0}, .description = done->description, .data = std::move(done->data)};
	};
}

// Link an output to an input: an execution output and a data input keep a single link, the former one goes.
void connect(vs::VisualScript& ioScript, const core::UUID iFrom, const std::string& iFromPin, const core::UUID iTo,
			 const std::string& iToPin, const bool iExec) {
	std::erase_if(ioScript.links, [&](const vs::GraphLink& iLink) -> bool {
		if (iExec)
			return iLink.fromNode == iFrom && iLink.fromPin == iFromPin;
		return iLink.toNode == iTo && iLink.toPin == iToPin;
	});
	ioScript.links.push_back({.fromNode = iFrom, .fromPin = iFromPin, .toNode = iTo, .toPin = iToPin, .waypoints = {}});
}

// A node from its palette name: its type, then its variable, function, custom node or module after a `|`.
auto makeNode(const vs::VisualScript& iScript, const std::string& iSpec, const std::array<float, 2> iPosition)
		-> expected<vs::GraphNode, CommandFailure> {
	const auto separator = iSpec.find('|');
	const auto typeId = iSpec.substr(0, separator);
	const auto* type = vs::findNodeType(typeId);
	if (type == nullptr)
		return fail(CommandError::InvalidArgument, std::format("no node type `{}`", typeId));
	const auto rest = separator == std::string::npos ? std::string{} : iSpec.substr(separator + 1);
	vs::GraphNode node{.id = core::UUID{}, .type = typeId, .position = iPosition, .values = {}};
	switch (type->kind) {
		case vs::NodeKind::GetVariable:
		case vs::NodeKind::SetVariable:
			if (!rest.empty())
				node.values["variable"] = rest;
			else if (!iScript.variables.empty())
				node.values["variable"] = iScript.variables.front().name;
			break;
		case vs::NodeKind::CustomEvent:
			node.values["function"] = rest.empty() ? "my_event" : rest;
			break;
		case vs::NodeKind::FunctionEntry:
		case vs::NodeKind::FunctionReturn:
		case vs::NodeKind::FunctionCall:
			{
				const auto split = rest.find('|');
				node.values["function"] = rest.substr(0, split);
				if (split != std::string::npos)
					node.values["library"] = rest.substr(split + 1);
				if (const auto* function = vs::findNodeFunction(iScript, node);
					function != nullptr && function->exits.size() > 1 && type->kind == vs::NodeKind::FunctionReturn)
					node.values["exit"] = function->exits.front();
				break;
			}
		case vs::NodeKind::CustomCall:
			if (!rest.empty())
				node.values["custom"] = rest;
			break;
		case vs::NodeKind::LuaCall:
			if (!rest.empty()) {
				const auto split = rest.find('|');
				node.values["module"] = rest.substr(0, split);
				if (split != std::string::npos)
					node.values["function"] = rest.substr(split + 1);
			}
			break;
		case vs::NodeKind::Event:
		case vs::NodeKind::Call:
		case vs::NodeKind::Operator:
		case vs::NodeKind::Branch:
		case vs::NodeKind::Sequence:
		case vs::NodeKind::ForLoop:
		case vs::NodeKind::ForEach:
		case vs::NodeKind::Statement:
			break;
	}
	return node;
}

auto createScript(const CommandContext& /*iContext*/, const CommandArgs& iArgs)
		-> expected<CommandResult, CommandFailure> {
	const std::filesystem::path path{iArgs.getText("path")};
	if (!isScriptPath(path))
		return fail(CommandError::InvalidArgument, "`path` must end with `.owlvs`");
	if (exists(path))
		return fail(CommandError::InvalidArgument, std::format("{} exists already", path.string()));
	vs::VisualScript script;
	script.nodes.push_back({.id = core::UUID{}, .type = "event.on_create", .position = {0.f, 0.f}, .values = {}});
	script.nodes.push_back({.id = core::UUID{}, .type = "event.on_update", .position = {0.f, 160.f}, .values = {}});
	std::error_code error;
	if (path.has_parent_path())
		std::filesystem::create_directories(path.parent_path(), error);
	if (!platform::writeFileAtomic(path, vs::serialize(script)))
		return fail(CommandError::NotApplicable, std::format("cannot write {}", path.string()));
	return CommandResult{.entity = core::UUID{0},
						 .description = "Create visual script",
						 .data = {{"path", path.generic_string()}}};
}

auto addNode(vs::VisualScript& ioScript, const CommandArgs& iArgs, const VisualScriptEditor& /*iEditor*/)
		-> expected<Edit, CommandFailure> {
	const auto position = iArgs.get<math::vec2>("position").value_or(math::vec2{0.f, 0.f});
	auto node = makeNode(ioScript, iArgs.getText("type"), {position.x(), position.y()});
	if (!node)
		return unexpected<CommandFailure>{node.error()};
	const auto id = node->id;
	ioScript.nodes.push_back(std::move(*node));
	if (iArgs.has("link_node")) {
		// The new node takes the first pin of the other side that fits the pin it is dragged from, the same type first.
		const auto other = nodeArg(ioScript, iArgs, "link_node");
		if (!other)
			return unexpected<CommandFailure>{other.error()};
		const bool fromOutput = iArgs.getBool("link_output");
		const auto pinName = iArgs.getText("link_pin");
		const auto from = findPin(ioScript, *other, pinName, fromOutput);
		if (!from)
			return fail(CommandError::InvalidArgument,
						std::format("the node has no {} pin `{}`", fromOutput ? "output" : "input", pinName));
		const auto fromType = from->type;
		const auto pins = vs::getNodePins(ioScript, *ioScript.findNode(id));
		const vs::PinSpec* found = nullptr;
		for (const auto& pin: fromOutput ? pins.inputs : pins.outputs) {
			if (fromOutput ? !vs::canConnect(fromType, pin.type) : !vs::canConnect(pin.type, fromType))
				continue;
			if (pin.type == fromType) {
				found = &pin;
				break;
			}
			if (found == nullptr)
				found = &pin;
		}
		if (found != nullptr) {
			if (fromOutput)
				connect(ioScript, *other, pinName, id, found->name, fromType == vs::PinType::Exec);
			else
				connect(ioScript, id, found->name, *other, pinName, fromType == vs::PinType::Exec);
		}
	}
	return Edit{.description = "Add Node", .merge = false, .data = {{"node", idText(id)}}};
}

auto removeNodes(vs::VisualScript& ioScript, const CommandArgs& iArgs, const VisualScriptEditor& /*iEditor*/)
		-> expected<Edit, CommandFailure> {
	const auto nodes = nodesArg(ioScript, iArgs);
	if (!nodes)
		return unexpected<CommandFailure>{nodes.error()};
	for (const auto id: *nodes) ioScript.removeNode(id);
	return Edit{.description = nodes->size() > 1 ? "Delete Nodes" : "Delete Node"};
}

auto moveNodes(vs::VisualScript& ioScript, const CommandArgs& iArgs, const VisualScriptEditor& /*iEditor*/)
		-> expected<Edit, CommandFailure> {
	const auto nodes = nodesArg(ioScript, iArgs, !iArgs.has("group"));
	if (!nodes)
		return unexpected<CommandFailure>{nodes.error()};
	const auto offset = iArgs.get<math::vec2>("offset").value_or(math::vec2{0.f, 0.f});
	const auto step = static_cast<float>(
			iArgs.get<double>("round").value_or(static_cast<double>(iArgs.get<int64_t>("round").value_or(0))));
	const auto round = [step](const float iValue) -> float {
		return step > 0.f ? std::round(iValue / step) * step : iValue;
	};
	const auto moved = [&nodes](const core::UUID iId) -> bool { return std::ranges::contains(*nodes, iId); };
	for (auto& node: ioScript.nodes)
		if (moved(node.id))
			node.position = {round(node.position[0] + offset.x()), round(node.position[1] + offset.y())};
	// The bends of a link between two moved nodes move with them.
	for (auto& link: ioScript.links)
		if (moved(link.fromNode) && moved(link.toNode))
			for (auto& [x, y]: link.waypoints) {
				x += round(offset.x());
				y += round(offset.y());
			}
	std::string description = nodes->size() > 1 ? "Move Nodes" : "Move Node";
	if (iArgs.has("group")) {
		const auto text = iArgs.getText("group");
		const auto id = parseId(text);
		const auto group = std::ranges::find(ioScript.groups, id.value_or(core::UUID{0}), &vs::GraphGroup::id);
		if (!id || group == ioScript.groups.end())
			return fail(CommandError::InvalidArgument, std::format("no group `{}`", text));
		group->position = {round(group->position[0] + offset.x()), round(group->position[1] + offset.y())};
		description = "Move Group";
	}
	return Edit{.description = std::move(description), .merge = iArgs.getBool("merge")};
}

auto link(vs::VisualScript& ioScript, const CommandArgs& iArgs, const VisualScriptEditor& /*iEditor*/)
		-> expected<Edit, CommandFailure> {
	const auto from = nodeArg(ioScript, iArgs, "from_node");
	if (!from)
		return unexpected<CommandFailure>{from.error()};
	const auto to = nodeArg(ioScript, iArgs, "to_node");
	if (!to)
		return unexpected<CommandFailure>{to.error()};
	const auto fromPin = iArgs.getText("from_pin");
	const auto toPin = iArgs.getText("to_pin");
	const auto output = findPin(ioScript, *from, fromPin, true);
	if (!output)
		return fail(CommandError::InvalidArgument, std::format("the node has no output `{}`", fromPin));
	const auto outputType = output->type;
	const auto input = findPin(ioScript, *to, toPin, false);
	if (!input)
		return fail(CommandError::InvalidArgument, std::format("the node has no input `{}`", toPin));
	if (!vs::canConnect(outputType, input->type))
		return fail(CommandError::NotApplicable, std::format("`{}` cannot feed `{}`", fromPin, toPin));
	connect(ioScript, *from, fromPin, *to, toPin, outputType == vs::PinType::Exec);
	return Edit{.description = "Add Link"};
}

auto unlink(vs::VisualScript& ioScript, const CommandArgs& iArgs, const VisualScriptEditor& /*iEditor*/)
		-> expected<Edit, CommandFailure> {
	if (!iArgs.has("from_node") && !iArgs.has("to_node"))
		return fail(CommandError::MissingArgument, "`from_node` or `to_node` is needed");
	std::optional<core::UUID> from;
	std::optional<core::UUID> to;
	if (iArgs.has("from_node")) {
		const auto found = nodeArg(ioScript, iArgs, "from_node");
		if (!found)
			return unexpected<CommandFailure>{found.error()};
		from = *found;
	}
	if (iArgs.has("to_node")) {
		const auto found = nodeArg(ioScript, iArgs, "to_node");
		if (!found)
			return unexpected<CommandFailure>{found.error()};
		to = *found;
	}
	const auto fromPin = iArgs.getText("from_pin");
	const auto toPin = iArgs.getText("to_pin");
	const auto removed = std::erase_if(ioScript.links, [&](const vs::GraphLink& iLink) -> bool {
		return (!from || iLink.fromNode == *from) && (fromPin.empty() || iLink.fromPin == fromPin) &&
			   (!to || iLink.toNode == *to) && (toPin.empty() || iLink.toPin == toPin);
	});
	if (removed == 0)
		return unchanged();
	return Edit{.description = removed > 1 ? "Break Links" : "Remove Link"};
}

auto setValue(vs::VisualScript& ioScript, const CommandArgs& iArgs, const VisualScriptEditor& /*iEditor*/)
		-> expected<Edit, CommandFailure> {
	const auto id = nodeArg(ioScript, iArgs, "node");
	if (!id)
		return unexpected<CommandFailure>{id.error()};
	const auto key = iArgs.getText("key");
	const bool known = std::ranges::contains(g_settings, key) || key.starts_with(vs::g_SplitPrefix) ||
					   findPin(ioScript, *id, key, false).has_value();
	if (!known)
		return fail(CommandError::InvalidArgument, std::format("the node has no input or setting `{}`", key));
	auto* node = ioScript.findNode(*id);
	if (const auto value = iArgs.getText("value"); value.empty())
		node->values.erase(key);
	else
		node->values[key] = value;
	return Edit{.description = "Edit Node Value", .merge = iArgs.getBool("merge")};
}

auto variableType(const CommandArgs& iArgs) -> expected<std::optional<script::ScriptPropertyType>, CommandFailure> {
	if (!iArgs.has("type"))
		return std::optional<script::ScriptPropertyType>{};
	const auto type = script::ScriptEngine::parsePropertyType(iArgs.getText("type"));
	if (!type)
		return fail(CommandError::InvalidArgument, std::format("no variable type `{}`", iArgs.getText("type")));
	return type;
}

// A bound of a number variable: empty text drops it.
auto setBound(std::optional<float>& ioBound, const CommandArgs& iArgs, const std::string& iName)
		-> expected<void, CommandFailure> {
	if (!iArgs.has(iName))
		return {};
	const auto text = iArgs.getText(iName);
	if (text.empty()) {
		ioBound.reset();
		return {};
	}
	float value = 0.f;
	if (const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
		error != std::errc{} || end != text.data() + text.size())
		return fail(CommandError::InvalidArgument, std::format("`{}` is not a number", text));
	ioBound = value;
	return {};
}

auto setVariableFields(vs::GraphVariable& ioVariable, const CommandArgs& iArgs) -> expected<void, CommandFailure> {
	const auto type = variableType(iArgs);
	if (!type)
		return unexpected<CommandFailure>{type.error()};
	if (*type && **type != ioVariable.type) {
		ioVariable.type = **type;
		ioVariable.defaultValue.clear();
	}
	if (iArgs.has("default"))
		ioVariable.defaultValue = iArgs.getText("default");
	if (iArgs.has("exposed"))
		ioVariable.exposed = iArgs.getBool("exposed");
	for (const auto& [name, bound]:
		 {std::pair{"min", &ioVariable.min}, std::pair{"max", &ioVariable.max}, std::pair{"step", &ioVariable.step}})
		if (const auto set = setBound(*bound, iArgs, name); !set)
			return set;
	return {};
}

auto addVariable(vs::VisualScript& ioScript, const CommandArgs& iArgs, const VisualScriptEditor& /*iEditor*/)
		-> expected<Edit, CommandFailure> {
	std::string name = iArgs.getText("name");
	if (name.empty()) {
		name = "variable";
		for (uint32_t counter = 2; ioScript.findVariable(name) != nullptr; ++counter)
			name = std::format("variable_{}", counter);
	}
	if (!vs::isValidName(name) || ioScript.findVariable(name) != nullptr)
		return fail(CommandError::InvalidArgument, std::format("`{}` is not a free Lua name", name));
	vs::GraphVariable variable{.name = name,
							   .type = script::ScriptPropertyType::Float,
							   .defaultValue = "0",
							   .min = {},
							   .max = {},
							   .step = {},
							   .exposed = true};
	if (const auto set = setVariableFields(variable, iArgs); !set)
		return unexpected<CommandFailure>{set.error()};
	ioScript.variables.push_back(std::move(variable));
	return Edit{.description = "Add Variable", .merge = false, .data = {{"name", name}}};
}

auto setVariable(vs::VisualScript& ioScript, const CommandArgs& iArgs, const VisualScriptEditor& /*iEditor*/)
		-> expected<Edit, CommandFailure> {
	const auto name = iArgs.getText("name");
	const auto found = std::ranges::find(ioScript.variables, name, &vs::GraphVariable::name);
	if (found == ioScript.variables.end())
		return fail(CommandError::InvalidArgument, std::format("no variable `{}`", name));
	if (const auto set = setVariableFields(*found, iArgs); !set)
		return unexpected<CommandFailure>{set.error()};
	// The undo entry names the field edited, so that typing in one field merges with itself only.
	std::string description = "Edit Variable";
	const std::array<std::pair<std::vector<std::string_view>, std::string_view>, 4> fields{
			{{{"type"}, "Change Variable Type"},
			 {{"default"}, "Edit Variable Default"},
			 {{"exposed"}, "Expose Variable"},
			 {{"min", "max", "step"}, "Edit Variable Bounds"}}};
	size_t given = 0;
	for (const auto& [names, text]: fields)
		if (std::ranges::any_of(
					names, [&iArgs](const std::string_view iName) -> bool { return iArgs.has(std::string{iName}); })) {
			description = text;
			++given;
		}
	if (given > 1)
		description = "Edit Variable";
	if (iArgs.has("rename")) {
		const auto newName = iArgs.getText("rename");
		if (newName != name && ioScript.findVariable(newName) != nullptr)
			return fail(CommandError::InvalidArgument, std::format("the variable `{}` exists", newName));
		found->name = newName;
		// The nodes reading or writing the variable follow it.
		for (auto& node: ioScript.nodes)
			if (const auto it = node.values.find("variable"); it != node.values.end() && it->second == name)
				it->second = newName;
		description = "Rename Variable";
	}
	return Edit{.description = std::move(description), .merge = iArgs.getBool("merge")};
}

auto removeVariable(vs::VisualScript& ioScript, const CommandArgs& iArgs, const VisualScriptEditor& /*iEditor*/)
		-> expected<Edit, CommandFailure> {
	const auto name = iArgs.getText("name");
	if (std::erase_if(ioScript.variables,
					  [&name](const vs::GraphVariable& iVariable) -> bool { return iVariable.name == name; }) == 0)
		return fail(CommandError::InvalidArgument, std::format("no variable `{}`", name));
	return Edit{.description = "Remove Variable"};
}

auto pathSpec() -> ArgSpec {
	return {.name = "path",
			.type = ArgType::Text,
			.required = true,
			.description = "The `.owlvs` file, opened in a tab when it is not.",
			.projectPath = true};
}

auto variableArgs() -> std::vector<ArgSpec> {
	std::vector<std::string> types;
	for (const auto type:
		 {script::ScriptPropertyType::Float, script::ScriptPropertyType::Int, script::ScriptPropertyType::String,
		  script::ScriptPropertyType::Bool, script::ScriptPropertyType::Entity, script::ScriptPropertyType::Vec2,
		  script::ScriptPropertyType::Vec3, script::ScriptPropertyType::Color, script::ScriptPropertyType::Numbers,
		  script::ScriptPropertyType::Strings})
		types.emplace_back(script::ScriptEngine::propertyTypeName(type));
	return {{.name = "type",
			 .type = ArgType::Enum,
			 .description = "Type of the property.",
			 .choices = std::move(types)},
			text("default", "Value until the inspector sets another, as text."),
			{.name = "exposed",
			 .type = ArgType::Bool,
			 .description = "A property the inspector shows; otherwise internal state of the script."},
			text("min", "Lowest value of a number; empty for none."),
			text("max", "Highest value of a number; empty for none."),
			text("step", "Step of the inspector field of a number; empty for none.")};
}

}// namespace

void vsc::addGraphCommand(CommandRegistry& ioRegistry, const char* iName, const char* iDescription,
						  std::vector<ArgSpec> iArgs, GraphEdit iEdit) {
	iArgs.insert(iArgs.begin(), pathSpec());
	ioRegistry.add({.name = iName,
					.description = iDescription,
					.args = std::move(iArgs),
					.factory = {},
					.run = graphRunner(iEdit),
					.allowedInPlay = true,
					.needsScene = false});
}

void addVisualScriptCommands(CommandRegistry& ioRegistry) {
	const auto add = [&ioRegistry](const char* iName, const char* iDescription, std::vector<ArgSpec> iArgs,
								   GraphEdit iEdit) -> void {
		vsc::addGraphCommand(ioRegistry, iName, iDescription, std::move(iArgs), iEdit);
	};
	ioRegistry.add({.name = "vs.create",
					.description = "Create a `.owlvs` visual script with its `on_create` and `on_update` events.",
					.args = {{.name = "path",
							  .type = ArgType::Text,
							  .required = true,
							  .description = "Script file to write (`.owlvs`, must not exist).",
							  .projectPath = true}},
					.factory = {},
					.run = createScript,
					.allowedInPlay = true,
					.needsScene = false});
	const auto nodes = text("nodes", "Identifiers of the nodes (`12,34`).", true);
	add("vs.add_node", "Add a node to a visual script, linked to a pin when one is given.",
		{text("type",
			  "Node type, then its variable, function (and library), custom node or module (and function) after `|`: "
			  "`flow.branch`, `var.get|speed`, `function.call|jump`.",
			  true),
		 vec2("position", "Top-left corner on the canvas."), text("link_node", "Node whose pin the new node links to."),
		 text("link_pin", "That pin."),
		 flag("link_output", "Whether that pin is an output (the new node takes its input).")},
		addNode);
	add("vs.remove_nodes", "Remove nodes of a visual script and their links.", {nodes}, removeNodes);
	add("vs.move_nodes", "Move nodes of a visual script, the bends of the links between them, and a group.",
		{text("nodes", "Identifiers of the nodes (`12,34`)."),
		 vec2("offset", "Shift on the canvas."),
		 {.name = "round", .type = ArgType::Number, .description = "Grid the moved positions round to; 0 for none."},
		 text("group", "Identifier of a group moved with them."),
		 flag("merge", "Merge with the previous move (dragging).")},
		moveNodes);
	add("vs.link",
		"Link an output pin to an input pin; an execution output or a data input keeps one link, the old one goes.",
		{text("from_node", "Identifier of the node of the output.", true), text("from_pin", "The output pin.", true),
		 text("to_node", "Identifier of the node of the input.", true), text("to_pin", "The input pin.", true)},
		link);
	add("vs.unlink", "Remove every link matching the ends given: a whole pin, or one link.",
		{text("from_node", "Node of the output."), text("from_pin", "The output pin; any when absent."),
		 text("to_node", "Node of the input."), text("to_pin", "The input pin; any when absent.")},
		unlink);
	add("vs.set_value", "Set the value of an unlinked input of a node, or a setting (`variable`, `function`...).",
		{text("node", "Identifier of the node.", true), text("key", "Input pin or setting.", true),
		 text("value", "Value, as text; empty clears it."), flag("merge", "Merge with the previous edit (typing).")},
		setValue);
	auto variable = variableArgs();
	variable.insert(variable.begin(), text("name", "Lua name of the property; a free `variable_<n>` when absent."));
	add("vs.add_variable", "Declare a variable of a visual script: a script property or internal state.",
		std::move(variable), addVariable);
	auto edited = variableArgs();
	edited.insert(edited.begin(), text("rename", "New name; the nodes of the variable follow it."));
	edited.insert(edited.begin(), text("name", "Name of the variable.", true));
	edited.push_back(flag("merge", "Merge with the previous edit (typing)."));
	add("vs.set_variable", "Edit a variable of a visual script; a new type clears the default.", std::move(edited),
		setVariable);
	add("vs.remove_variable", "Remove a variable of a visual script.", {text("name", "Name of the variable.", true)},
		removeVariable);
	vsc::addStructureCommands(ioRegistry);
}

}// namespace owl::nest::commands
