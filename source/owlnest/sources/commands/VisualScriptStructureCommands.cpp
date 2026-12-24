/**
 * @file VisualScriptStructureCommands.cpp
 * @author Silmaen
 * @date 23/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "VisualScriptCommandsInternal.h"

#include "VisualScriptEdits.h"

#include <app/Application.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace owl::nest::commands::vsc {

namespace {

auto trimmed(std::string_view iText) -> std::string_view {
	while (!iText.empty() && iText.front() == ' ') iText.remove_prefix(1);
	while (!iText.empty() && iText.back() == ' ') iText.remove_suffix(1);
	return iText;
}

// The items of a comma list, trimmed; an empty text is an empty list.
auto listItems(const std::string& iText) -> std::vector<std::string> {
	std::vector<std::string> items;
	if (trimmed(iText).empty())
		return items;
	for (const auto part: std::string_view{iText} | std::views::split(','))
		items.emplace_back(trimmed(std::string_view{part.begin(), part.end()}));
	return items;
}

auto joined(const std::vector<std::string>& iItems) -> std::string {
	std::string text;
	for (const auto& item: iItems) text += (text.empty() ? "" : ",") + item;
	return text;
}

// Typed parameters written `name:type`, separated by commas.
auto parametersArg(const CommandArgs& iArgs, const std::string& iName)
		-> expected<std::vector<vs::GraphParameter>, CommandFailure> {
	std::vector<vs::GraphParameter> parameters;
	for (const auto& item: listItems(iArgs.getText(iName))) {
		const auto colon = item.rfind(':');
		const auto type = colon == std::string::npos ? std::nullopt : vs::parsePinTypeKey(item.substr(colon + 1));
		if (!type)
			return fail(CommandError::InvalidArgument, std::format("`{}` is not `name:type`", item));
		parameters.push_back({.name = item.substr(0, colon), .type = *type});
	}
	return parameters;
}

auto measure(const VisualScriptEditor& iEditor) -> TextMeasure {
	return [&iEditor](const std::string_view iText) -> float { return iEditor.measureText(iText); };
}

auto position(const CommandArgs& iArgs, const std::string& iName) -> std::array<float, 2> {
	const auto value = iArgs.get<math::vec2>(iName).value_or(math::vec2{0.f, 0.f});
	return {value.x(), value.y()};
}

auto groupArg(vs::VisualScript& ioScript, const CommandArgs& iArgs) -> expected<vs::GraphGroup*, CommandFailure> {
	const auto text = iArgs.getText("group");
	const auto id = parseId(text);
	const auto found = std::ranges::find(ioScript.groups, id.value_or(core::UUID{0}), &vs::GraphGroup::id);
	if (!id || found == ioScript.groups.end())
		return fail(CommandError::InvalidArgument, std::format("no group `{}`", text));
	return &*found;
}

// The link named by its four ends.
auto linkArg(const vs::VisualScript& iScript, const CommandArgs& iArgs) -> expected<size_t, CommandFailure> {
	const auto from = nodeArg(iScript, iArgs, "from_node");
	if (!from)
		return unexpected<CommandFailure>{from.error()};
	const auto to = nodeArg(iScript, iArgs, "to_node");
	if (!to)
		return unexpected<CommandFailure>{to.error()};
	for (size_t i = 0; i < iScript.links.size(); ++i) {
		const auto& link = iScript.links[i];
		if (link.fromNode == *from && link.fromPin == iArgs.getText("from_pin") && link.toNode == *to &&
			link.toPin == iArgs.getText("to_pin"))
			return i;
	}
	return fail(CommandError::InvalidArgument, "no such link");
}

// Waypoints written `x y`, separated by `;`.
auto waypointsArg(const CommandArgs& iArgs) -> expected<std::vector<std::array<float, 2>>, CommandFailure> {
	std::vector<std::array<float, 2>> points;
	const auto text = iArgs.getText("waypoints");
	if (trimmed(text).empty())
		return points;
	for (const auto part: std::string_view{text} | std::views::split(';')) {
		const auto point = trimmed(std::string_view{part.begin(), part.end()});
		std::array<float, 2> value{};
		const auto [middle, first] = std::from_chars(point.data(), point.data() + point.size(), value[0]);
		const auto rest = trimmed(std::string_view{middle, point.data() + point.size()});
		const auto [end, second] = std::from_chars(rest.data(), rest.data() + rest.size(), value[1]);
		if (first != std::errc{} || second != std::errc{} || end != rest.data() + rest.size())
			return fail(CommandError::InvalidArgument, std::format("`{}` is not `x y`", point));
		points.push_back(value);
	}
	return points;
}

// --- Functions -------------------------------------------------------------

auto addFunction(vs::VisualScript& ioScript, const CommandArgs& iArgs, const VisualScriptEditor& /*iEditor*/)
		-> expected<Edit, CommandFailure> {
	const bool macro = iArgs.getBool("macro");
	const auto [name, entry] = vsedit::addFunction(ioScript, macro, position(iArgs, "position"));
	return Edit{.description = macro ? "Add Macro" : "Add Function",
				.merge = false,
				.data = {{"name", name}, {"node", idText(entry)}}};
}

auto removeFunction(vs::VisualScript& ioScript, const CommandArgs& iArgs, const VisualScriptEditor& /*iEditor*/)
		-> expected<Edit, CommandFailure> {
	if (!vsedit::removeFunction(ioScript, iArgs.getText("name")))
		return fail(CommandError::InvalidArgument, std::format("no function `{}`", iArgs.getText("name")));
	return Edit{.description = "Remove Function"};
}

auto setFunction(vs::VisualScript& ioScript, const CommandArgs& iArgs, const VisualScriptEditor& /*iEditor*/)
		-> expected<Edit, CommandFailure> {
	auto name = iArgs.getText("name");
	const auto* found = ioScript.findFunction(name);
	if (found == nullptr)
		return fail(CommandError::InvalidArgument, std::format("no function `{}`", name));
	std::string description = "Edit Function";
	auto function = *found;
	for (const auto& [arg, parameters]:
		 {std::pair{"inputs", &function.inputs}, std::pair{"outputs", &function.outputs}})
		if (iArgs.has(arg)) {
			auto read = parametersArg(iArgs, arg);
			if (!read)
				return unexpected<CommandFailure>{read.error()};
			*parameters = std::move(*read);
		}
	if (iArgs.has("exits"))
		function.exits = listItems(iArgs.getText("exits"));
	if (iArgs.has("exported"))
		function.exported = iArgs.getBool("exported");
	if (iArgs.has("category"))
		function.category = iArgs.getText("category");
	if (function != *found)
		vsedit::setFunction(ioScript, name, std::move(function));
	if (iArgs.has("pure") && iArgs.getBool("pure") != ioScript.findFunction(name)->pure) {
		if (ioScript.findFunction(name)->macro)
			return fail(CommandError::NotApplicable, "a macro cannot be pure");
		vsedit::setFunctionPure(ioScript, name, iArgs.getBool("pure"));
		description = iArgs.getBool("pure") ? "Make Function Pure" : "Make Function Not Pure";
	}
	if (iArgs.has("rename") && iArgs.getText("rename") != name) {
		if (!vsedit::renameFunction(ioScript, name, iArgs.getText("rename")))
			return fail(CommandError::InvalidArgument, std::format("`{}` is taken", iArgs.getText("rename")));
		name = iArgs.getText("rename");
		description = "Rename Function";
	}
	return Edit{.description = std::move(description), .merge = iArgs.getBool("merge"), .data = {{"name", name}}};
}

auto addCustomNode(vs::VisualScript& ioScript, const CommandArgs& iArgs, const VisualScriptEditor& /*iEditor*/)
		-> expected<Edit, CommandFailure> {
	const auto [name, call] = vsedit::addCustomNode(ioScript, position(iArgs, "position"));
	return Edit{.description = "Add Custom Node", .merge = false, .data = {{"name", name}, {"node", idText(call)}}};
}

auto removeCustomNode(vs::VisualScript& ioScript, const CommandArgs& iArgs, const VisualScriptEditor& /*iEditor*/)
		-> expected<Edit, CommandFailure> {
	if (!vsedit::removeCustomNode(ioScript, iArgs.getText("name")))
		return fail(CommandError::InvalidArgument, std::format("no custom node `{}`", iArgs.getText("name")));
	return Edit{.description = "Remove Custom Node"};
}

auto setCustomNode(vs::VisualScript& ioScript, const CommandArgs& iArgs, const VisualScriptEditor& /*iEditor*/)
		-> expected<Edit, CommandFailure> {
	auto name = iArgs.getText("name");
	const auto* found = ioScript.findCustomNode(name);
	if (found == nullptr)
		return fail(CommandError::InvalidArgument, std::format("no custom node `{}`", name));
	auto custom = *found;
	for (const auto& [arg, parameters]: {std::pair{"inputs", &custom.inputs}, std::pair{"outputs", &custom.outputs}})
		if (iArgs.has(arg)) {
			auto read = parametersArg(iArgs, arg);
			if (!read)
				return unexpected<CommandFailure>{read.error()};
			*parameters = std::move(*read);
		}
	if (iArgs.has("title"))
		custom.title = iArgs.getText("title");
	if (iArgs.has("code"))
		custom.code = iArgs.getText("code");
	if (iArgs.has("pure"))
		custom.pure = iArgs.getBool("pure");
	std::string description = "Edit Custom Node";
	if (custom != *found)
		vsedit::setCustomNode(ioScript, name, std::move(custom));
	if (iArgs.has("rename") && iArgs.getText("rename") != name) {
		if (!vsedit::renameCustomNode(ioScript, name, iArgs.getText("rename")))
			return fail(CommandError::InvalidArgument, std::format("`{}` is taken", iArgs.getText("rename")));
		name = iArgs.getText("rename");
		description = "Rename Custom Node";
	}
	return Edit{.description = std::move(description), .merge = iArgs.getBool("merge"), .data = {{"name", name}}};
}

auto collapseToFunction(vs::VisualScript& ioScript, const CommandArgs& iArgs, const VisualScriptEditor& iEditor)
		-> expected<Edit, CommandFailure> {
	const auto nodes = nodesArg(ioScript, iArgs);
	if (!nodes)
		return unexpected<CommandFailure>{nodes.error()};
	const auto made = vsedit::collapseToFunction(ioScript, *nodes, measure(iEditor));
	if (!made)
		return fail(CommandError::NotApplicable,
					"the nodes hold an event or a function marker, or more than one execution entry or exit");
	return Edit{.description = "Set as Function",
				.merge = false,
				.data = {{"name", made->first}, {"node", idText(made->second)}}};
}

auto moveToLibrary(vs::VisualScript& ioScript, const CommandArgs& iArgs, const VisualScriptEditor& /*iEditor*/)
		-> expected<Edit, CommandFailure> {
	std::filesystem::path folder{iArgs.getText("folder")};
	if (folder.empty()) {
		const std::filesystem::path path{iArgs.getText("path")};
		if (!app::Application::instanced())
			return fail(CommandError::MissingArgument, "`folder` is needed without a project");
		const auto& directories = app::Application::get().getAssetDirectories();
		const auto holding = std::ranges::find_if(directories, [&path](const auto& iDirectory) -> bool {
			const auto relative = path.lexically_relative(iDirectory.assetsPath);
			return !relative.empty() && *relative.begin() != "..";
		});
		if (holding == directories.end())
			return fail(CommandError::MissingArgument, "the script is in no asset folder: `folder` is needed");
		folder = holding->assetsPath;
	}
	if (!vsedit::moveFunctionToLibrary(ioScript, iArgs.getText("name"), folder, iArgs.getText("library")))
		return fail(CommandError::NotApplicable,
					std::format("`{}` cannot move to `{}`", iArgs.getText("name"), iArgs.getText("library")));
	return Edit{.description = "Move Function to Library"};
}

// --- Groups ----------------------------------------------------------------

auto group(vs::VisualScript& ioScript, const CommandArgs& iArgs, const VisualScriptEditor& iEditor)
		-> expected<Edit, CommandFailure> {
	const auto nodes = nodesArg(ioScript, iArgs);
	if (!nodes)
		return unexpected<CommandFailure>{nodes.error()};
	const auto id = vsedit::groupNodes(ioScript, *nodes, iArgs.getText("title", "Group"), measure(iEditor));
	return Edit{.description = "Group Nodes", .merge = false, .data = {{"group", idText(id)}}};
}

auto setGroup(vs::VisualScript& ioScript, const CommandArgs& iArgs, const VisualScriptEditor& /*iEditor*/)
		-> expected<Edit, CommandFailure> {
	const auto found = groupArg(ioScript, iArgs);
	if (!found)
		return unexpected<CommandFailure>{found.error()};
	auto& target = **found;
	if (iArgs.has("title"))
		target.title = iArgs.getText("title");
	if (iArgs.has("color"))
		target.color = iArgs.getText("color");
	if (iArgs.has("position"))
		target.position = position(iArgs, "position");
	if (iArgs.has("size"))
		target.size = position(iArgs, "size");
	const bool resized = iArgs.has("size") && !iArgs.has("title") && !iArgs.has("color") && !iArgs.has("position");
	return Edit{.description = resized ? "Resize Group" : "Edit Group", .merge = iArgs.getBool("merge")};
}

auto ungroup(vs::VisualScript& ioScript, const CommandArgs& iArgs, const VisualScriptEditor& /*iEditor*/)
		-> expected<Edit, CommandFailure> {
	const auto found = groupArg(ioScript, iArgs);
	if (!found)
		return unexpected<CommandFailure>{found.error()};
	const bool withNodes = iArgs.getBool("with_nodes");
	vsedit::removeGroup(ioScript, (*found)->id, withNodes);
	return Edit{.description = withNodes ? "Delete Group" : "Ungroup"};
}

auto groupEvents(vs::VisualScript& ioScript, const CommandArgs& /*iArgs*/, const VisualScriptEditor& iEditor)
		-> expected<Edit, CommandFailure> {
	const auto made = vsedit::groupEvents(ioScript, measure(iEditor));
	if (made == 0)
		return unchanged();
	return Edit{.description = "Group by Events", .merge = false, .data = {{"count", static_cast<int64_t>(made)}}};
}

auto straighten(vs::VisualScript& ioScript, const CommandArgs& iArgs, const VisualScriptEditor& iEditor)
		-> expected<Edit, CommandFailure> {
	const auto nodes = nodesArg(ioScript, iArgs);
	if (!nodes)
		return unexpected<CommandFailure>{nodes.error()};
	const auto moved = vsedit::straightenNodes(ioScript, *nodes, measure(iEditor));
	if (moved == 0)
		return unchanged();
	return Edit{.description = "Straighten Links", .merge = false, .data = {{"count", static_cast<int64_t>(moved)}}};
}

// --- Links and pins --------------------------------------------------------

auto setLink(vs::VisualScript& ioScript, const CommandArgs& iArgs, const VisualScriptEditor& /*iEditor*/)
		-> expected<Edit, CommandFailure> {
	const auto index = linkArg(ioScript, iArgs);
	if (!index)
		return unexpected<CommandFailure>{index.error()};
	auto& target = ioScript.links[*index];
	std::string description = "Edit Link";
	if (iArgs.has("color")) {
		target.color = iArgs.getText("color");
		description = "Set Link Colour";
	}
	if (iArgs.has("waypoints")) {
		auto points = waypointsArg(iArgs);
		if (!points)
			return unexpected<CommandFailure>{points.error()};
		if (points->size() > target.waypoints.size())
			description = "Add Link Waypoint";
		else if (points->size() < target.waypoints.size())
			description = "Remove Link Waypoint";
		else
			description = "Move Link Waypoint";
		target.waypoints = std::move(*points);
	}
	return Edit{.description = std::move(description)};
}

auto addReroute(vs::VisualScript& ioScript, const CommandArgs& iArgs, const VisualScriptEditor& /*iEditor*/)
		-> expected<Edit, CommandFailure> {
	const auto index = linkArg(ioScript, iArgs);
	if (!index)
		return unexpected<CommandFailure>{index.error()};
	const auto id = vsedit::insertReroute(ioScript, *index, position(iArgs, "position"));
	return Edit{.description = "Add Reroute Node", .merge = false, .data = {{"node", idText(id)}}};
}

auto splitPin(vs::VisualScript& ioScript, const CommandArgs& iArgs, const VisualScriptEditor& /*iEditor*/)
		-> expected<Edit, CommandFailure> {
	const auto node = nodeArg(ioScript, iArgs, "node");
	if (!node)
		return unexpected<CommandFailure>{node.error()};
	const auto pin = iArgs.getText("pin");
	const auto pins = vs::getNodePins(ioScript, *ioScript.findNode(*node));
	const auto grouped = [&pin](const vs::PinSpec& iSpec) -> bool { return iSpec.group == pin; };
	if (std::ranges::none_of(pins.inputs, grouped) && std::ranges::none_of(pins.outputs, grouped))
		return fail(CommandError::InvalidArgument, std::format("the node has no grouped pin `{}`", pin));
	const bool split = iArgs.getBool("split");
	vsedit::setPinSplit(ioScript, *node, pin, split);
	return Edit{.description = split ? "Split Pin" : "Recombine Pin"};
}

auto setListItems(vs::VisualScript& ioScript, const CommandArgs& iArgs, const VisualScriptEditor& /*iEditor*/)
		-> expected<Edit, CommandFailure> {
	const auto node = nodeArg(ioScript, iArgs, "node");
	if (!node)
		return unexpected<CommandFailure>{node.error()};
	if (const auto& type = ioScript.findNode(*node)->type; type != "table.make_list" && type != "table.break_list")
		return fail(CommandError::NotApplicable, "the node is no Make List nor Break List");
	const auto count = iArgs.get<int64_t>("count").value_or(1);
	vsedit::setListItemCount(ioScript, *node, static_cast<size_t>(std::max<int64_t>(count, 1)));
	return Edit{.description = "Change List Items", .merge = iArgs.getBool("merge")};
}

auto paste(vs::VisualScript& ioScript, const CommandArgs& iArgs, const VisualScriptEditor& /*iEditor*/)
		-> expected<Edit, CommandFailure> {
	const auto pasted = vsedit::pasteNodes(ioScript, iArgs.getText("text"), position(iArgs, "offset"));
	if (pasted.empty())
		return fail(CommandError::InvalidArgument, "`text` holds no node");
	std::vector<std::string> ids;
	ids.reserve(pasted.size());
	for (const auto id: pasted) ids.push_back(idText(id));
	return Edit{.description = "Paste Nodes", .merge = false, .data = {{"nodes", joined(ids)}}};
}

}// namespace

void addStructureCommands(CommandRegistry& ioRegistry) {
	const auto add = [&ioRegistry](const char* iName, const char* iDescription, std::vector<ArgSpec> iArgs,
								   GraphEdit iEdit) -> void {
		addGraphCommand(ioRegistry, iName, iDescription, std::move(iArgs), iEdit);
	};
	const auto nodes = text("nodes", "Identifiers of the nodes (`12,34`).", true);
	const auto merge = flag("merge", "Merge with the previous edit (typing, dragging).");
	const std::vector linkEnds{text("from_node", "Node of the output.", true),
							   text("from_pin", "The output pin.", true), text("to_node", "Node of the input.", true),
							   text("to_pin", "The input pin.", true)};
	const auto parameters = [](const char* iName) -> ArgSpec {
		return text(iName, "Typed pins, `name:type` separated by commas (`speed:number,target:entity`).");
	};
	add("vs.add_function", "Add a function, or a macro, to a visual script: its entry linked to its return.",
		{flag("macro", "A macro: several execution exits."), vec2("position", "Canvas point the two nodes surround.")},
		addFunction);
	add("vs.remove_function", "Remove a function of a visual script, its body markers and its calls.",
		{text("name", "The function.", true)}, removeFunction);
	add("vs.set_function",
		"Edit a function of a visual script: name, parameters, results, exits; a pin renamed in place keeps its links.",
		{text("name", "The function.", true),
		 text("rename", "New name; its nodes follow it."),
		 parameters("inputs"),
		 parameters("outputs"),
		 text("exits", "Execution exits of a macro, separated by commas."),
		 {.name = "exported", .type = ArgType::Bool, .description = "Whether a library offers it to other scripts."},
		 text("category", "Palette category of an exported function."),
		 {.name = "pure", .type = ArgType::Bool, .description = "A call with no execution pins."},
		 merge},
		setFunction);
	add("vs.add_custom_node", "Add a Lua custom node to a visual script, with one call of it.",
		{vec2("position", "Canvas point of the call.")}, addCustomNode);
	add("vs.remove_custom_node", "Remove a custom node of a visual script and its calls.",
		{text("name", "The custom node.", true)}, removeCustomNode);
	add("vs.set_custom_node", "Edit a custom node of a visual script: name, title, typed pins, Lua body.",
		{text("name", "The custom node.", true),
		 text("rename", "New name; its calls follow it."),
		 text("title", "Title shown on its calls."),
		 parameters("inputs"),
		 parameters("outputs"),
		 text("code", "Lua body, returning its outputs."),
		 {.name = "pure", .type = ArgType::Bool, .description = "A call with no execution pins."},
		 merge},
		setCustomNode);
	add("vs.collapse_to_function", "Move nodes of a visual script into a new function, called where they were.",
		{nodes}, collapseToFunction);
	add("vs.move_function_to_library",
		"Move a function of a visual script and its body to a library script, which its calls then name.",
		{text("name", "The function, not a macro.", true),
		 text("library", "Library script, relative to the asset folder (`scripts/lib/shared.owlvs`).", true),
		 text("folder", "The asset folder; the one holding the script when absent.")},
		moveToLibrary);
	add("vs.group", "Frame nodes of a visual script in a new group.", {nodes, text("title", "Title of the group.")},
		group);
	add("vs.set_group", "Edit a group of a visual script: title, colour, corner, size.",
		{text("group", "Identifier of the group.", true), text("title", "Title."),
		 text("color", "Colour name (`Red`, `Green`...); empty for the default one."),
		 vec2("position", "Top-left corner on the canvas."), vec2("size", "Width and height."), merge},
		setGroup);
	add("vs.ungroup", "Remove a group of a visual script, its nodes staying or going with it.",
		{text("group", "Identifier of the group.", true), flag("with_nodes", "Remove the nodes it frames too.")},
		ungroup);
	add("vs.group_events", "Frame each event, custom event and function entry outside a group with the nodes it runs.",
		{}, groupEvents);
	add("vs.straighten", "Move nodes of a visual script up or down to straighten their first link.", {nodes},
		straighten);
	auto linkArgs = linkEnds;
	linkArgs.push_back(text("color", "Colour of an execution link (`Red`, `Green`...); empty for the default one."));
	linkArgs.push_back(text("waypoints", "Bends of the link, `x y` separated by `;`; empty for none."));
	add("vs.set_link", "Set the colour or the bends of a link of a visual script.", std::move(linkArgs), setLink);
	auto rerouteArgs = linkEnds;
	rerouteArgs.push_back(vec2("position", "Top-left corner of the reroute node."));
	add("vs.add_reroute", "Cut a value link of a visual script with a reroute node.", std::move(rerouteArgs),
		addReroute);
	add("vs.split_pin", "Split a grouped pin of a node (a vector, a colour) into its components, or recombine them.",
		{text("node", "Identifier of the node.", true), text("pin", "The grouped pin.", true),
		 flag("split", "Split it; recombine it otherwise.")},
		splitPin);
	add("vs.set_list_items", "Set the number of items of a list node; the links of the items gone go.",
		{text("node", "Identifier of the node.", true),
		 {.name = "count", .type = ArgType::Integer, .required = true, .description = "Number of items, 1 to 16."},
		 merge},
		setListItems);
	add("vs.paste", "Paste nodes copied from a visual script, with fresh identifiers.",
		{text("text", "The copied graph, as a `.owlvs` text.", true), vec2("offset", "Shift of the pasted nodes.")},
		paste);
}

}// namespace owl::nest::commands::vsc
