/**
 * @file PcgGraphCommands.cpp
 * @author Silmaen
 * @date 26/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "PcgGraphCommands.h"

#include "CommandRegistry.h"
#include "DocumentCommands.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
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

PcgGraphEditor::~PcgGraphEditor() = default;

auto pcgStarterGraph() -> scene::pcg::Graph {
	scene::pcg::Graph graph;
	const core::UUID noise;
	const core::UUID threshold;
	const core::UUID output;
	graph.nodes.push_back({.id = noise, .type = "source.noise", .position = {0.f, 0.f}, .values = {}});
	graph.nodes.push_back({.id = threshold, .type = "field.threshold", .position = {220.f, 0.f}, .values = {}});
	graph.nodes.push_back({.id = output, .type = "output.tiles", .position = {440.f, 0.f}, .values = {}});
	graph.links.push_back(
			{.fromNode = noise, .fromPin = "Field", .toNode = threshold, .toPin = "Field", .waypoints = {}});
	graph.links.push_back(
			{.fromNode = threshold, .fromPin = "Mask", .toNode = output, .toPin = "Mask", .waypoints = {}});
	return graph;
}

namespace {

namespace pcg = scene::pcg;

// What a command does to the graph: the description of its undo entry, or why it cannot.
struct Edit {
	// Description of the undo entry.
	std::string description;
	// Whether it merges with the previous entry of the same description.
	bool merge{false};
	// Fields given back to the caller (`node`).
	ResultData data{};// NOLINT(readability-redundant-member-init) most edits give nothing back
};

using GraphEdit = auto (*)(pcg::Graph&, const CommandArgs&) -> expected<Edit, CommandFailure>;

auto fail(const CommandError iError, std::string iMessage) -> unexpected<CommandFailure> {
	return unexpected<CommandFailure>{CommandFailure{.error = iError, .message = std::move(iMessage)}};
}

auto parseId(std::string_view iText) -> std::optional<core::UUID> {
	while (!iText.empty() && iText.front() == ' ') iText.remove_prefix(1);
	while (!iText.empty() && iText.back() == ' ') iText.remove_suffix(1);
	uint64_t value = 0;
	if (const auto [end, error] = std::from_chars(iText.data(), iText.data() + iText.size(), value);
		iText.empty() || error != std::errc{} || end != iText.data() + iText.size())
		return std::nullopt;
	return core::UUID{value};
}

auto idText(const core::UUID iId) -> std::string { return std::format("{}", static_cast<uint64_t>(iId)); }

auto nodeArg(const pcg::Graph& iGraph, const CommandArgs& iArgs, const std::string& iName)
		-> expected<core::UUID, CommandFailure> {
	const auto text = iArgs.getText(iName);
	const auto id = parseId(text);
	if (!id || iGraph.findNode(*id) == nullptr)
		return fail(CommandError::InvalidArgument, std::format("no node `{}`", text));
	return *id;
}

auto nodesArg(const pcg::Graph& iGraph, const CommandArgs& iArgs) -> expected<std::vector<core::UUID>, CommandFailure> {
	std::vector<core::UUID> nodes;
	for (const auto part: std::string_view{iArgs.getText("nodes")} | std::views::split(',')) {
		const std::string_view text{part.begin(), part.end()};
		if (text.find_first_not_of(' ') == std::string_view::npos)
			continue;
		const auto id = parseId(text);
		if (!id || iGraph.findNode(*id) == nullptr)
			return fail(CommandError::InvalidArgument, std::format("no node `{}`", text));
		if (!std::ranges::contains(nodes, *id))
			nodes.push_back(*id);
	}
	if (nodes.empty())
		return fail(CommandError::InvalidArgument, "`nodes` names no node");
	return nodes;
}

auto typeOf(const pcg::Graph& iGraph, const core::UUID iNode) -> const pcg::NodeType* {
	return pcg::findNodeType(iGraph.findNode(iNode)->type);
}

auto findPin(const pcg::Graph& iGraph, const core::UUID iNode, const std::string& iName, const bool iOutput)
		-> std::optional<pcg::PinSpec> {
	const auto* type = typeOf(iGraph, iNode);
	if (type == nullptr)
		return std::nullopt;
	const auto& side = iOutput ? type->outputs : type->inputs;
	const auto found = std::ranges::find(side, iName, &pcg::PinSpec::name);
	return found == side.end() ? std::nullopt : std::optional{*found};
}

auto text(const char* iName, const char* iDescription, const bool iRequired = false) -> ArgSpec {
	return {.name = iName, .type = ArgType::Text, .required = iRequired, .description = iDescription};
}

auto pathSpec() -> ArgSpec {
	return {.name = "path",
			.type = ArgType::Text,
			.required = true,
			.description = "The `.owlpcg` file, opened in a tab when it is not.",
			.projectPath = true};
}

auto isGraphPath(const std::filesystem::path& iPath) -> bool { return iPath.extension() == ".owlpcg"; }

// Find the document of `path`, edit a copy of its graph, then hand it the result as one undo entry.
auto graphRunner(GraphEdit iEdit) -> CommandSpec::Runner {
	return [edit = iEdit](const CommandContext& iContext,
						  const CommandArgs& iArgs) -> expected<CommandResult, CommandFailure> {
		const std::filesystem::path path{iArgs.getText("path")};
		if (!isGraphPath(path))
			return fail(CommandError::InvalidArgument, "`path` must end with `.owlpcg`");
		auto* editor = iContext.documents != nullptr ? iContext.documents->openPcgGraph(path) : nullptr;
		if (editor == nullptr)
			return fail(CommandError::NotApplicable, std::format("cannot open {} in an editor tab", path.string()));
		auto next = editor->pcgGraph();
		auto done = edit(next, iArgs);
		if (!done)
			return unexpected<CommandFailure>{done.error()};
		if (!editor->applyPcgGraph(std::move(next), done->description, done->merge))
			return fail(CommandError::NotApplicable, "nothing changes");
		done->data.emplace("path", path.generic_string());
		return CommandResult{.entity = core::UUID{0}, .description = done->description, .data = std::move(done->data)};
	};
}

auto createGraph(const CommandContext& /*iContext*/, const CommandArgs& iArgs)
		-> expected<CommandResult, CommandFailure> {
	const std::filesystem::path path{iArgs.getText("path")};
	if (!isGraphPath(path))
		return fail(CommandError::InvalidArgument, "`path` must end with `.owlpcg`");
	std::error_code error;
	if (std::filesystem::exists(path, error))
		return fail(CommandError::InvalidArgument, std::format("{} exists already", path.string()));
	if (path.has_parent_path())
		std::filesystem::create_directories(path.parent_path(), error);
	const auto graph = iArgs.getBool("empty") ? pcg::Graph{} : pcgStarterGraph();
	if (!pcg::saveToFile(graph, path))
		return fail(CommandError::NotApplicable, std::format("cannot write {}", path.string()));
	return CommandResult{.entity = core::UUID{0},
						 .description = "Create PCG graph",
						 .data = {{"path", path.generic_string()}}};
}

auto addNode(pcg::Graph& ioGraph, const CommandArgs& iArgs) -> expected<Edit, CommandFailure> {
	const auto typeId = iArgs.getText("type");
	const auto* type = pcg::findNodeType(typeId);
	if (type == nullptr)
		return fail(CommandError::InvalidArgument, std::format("no node type `{}`", typeId));
	const auto position = iArgs.get<math::vec2>("position").value_or(math::vec2{0.f, 0.f});
	const core::UUID id;
	ioGraph.nodes.push_back({.id = id, .type = typeId, .position = {position.x(), position.y()}, .values = {}});
	return Edit{.description = std::format("Add {}", type->title), .merge = false, .data = {{"node", idText(id)}}};
}

auto removeNodes(pcg::Graph& ioGraph, const CommandArgs& iArgs) -> expected<Edit, CommandFailure> {
	const auto nodes = nodesArg(ioGraph, iArgs);
	if (!nodes)
		return unexpected<CommandFailure>{nodes.error()};
	for (const auto id: *nodes) ioGraph.removeNode(id);
	return Edit{.description = nodes->size() == 1 ? "Delete node" : std::format("Delete {} nodes", nodes->size())};
}

auto moveNodes(pcg::Graph& ioGraph, const CommandArgs& iArgs) -> expected<Edit, CommandFailure> {
	const auto nodes = nodesArg(ioGraph, iArgs);
	if (!nodes)
		return unexpected<CommandFailure>{nodes.error()};
	const auto offset = iArgs.get<math::vec2>("offset").value_or(math::vec2{0.f, 0.f});
	const auto moved = [&nodes](const core::UUID iId) -> bool { return std::ranges::contains(*nodes, iId); };
	for (auto& node: ioGraph.nodes)
		if (moved(node.id))
			node.position = {node.position[0] + offset.x(), node.position[1] + offset.y()};
	// The bends of a link between two moved nodes move with them.
	for (auto& link: ioGraph.links)
		if (moved(link.fromNode) && moved(link.toNode))
			for (auto& [x, y]: link.waypoints) {
				x += offset.x();
				y += offset.y();
			}
	return Edit{.description = "Move nodes", .merge = iArgs.getBool("merge")};
}

auto link(pcg::Graph& ioGraph, const CommandArgs& iArgs) -> expected<Edit, CommandFailure> {
	const auto from = nodeArg(ioGraph, iArgs, "from_node");
	if (!from)
		return unexpected<CommandFailure>{from.error()};
	const auto to = nodeArg(ioGraph, iArgs, "to_node");
	if (!to)
		return unexpected<CommandFailure>{to.error()};
	if (*from == *to)
		return fail(CommandError::NotApplicable, "a node cannot feed itself");
	const auto fromPin = iArgs.getText("from_pin");
	const auto toPin = iArgs.getText("to_pin");
	const auto output = findPin(ioGraph, *from, fromPin, true);
	if (!output)
		return fail(CommandError::InvalidArgument, std::format("the node has no output `{}`", fromPin));
	const auto input = findPin(ioGraph, *to, toPin, false);
	if (!input)
		return fail(CommandError::InvalidArgument, std::format("the node has no input `{}`", toPin));
	if (!pcg::canConnect(output->type, input->type))
		return fail(CommandError::NotApplicable, std::format("`{}` cannot feed `{}`", fromPin, toPin));
	// An input takes one link: the former one goes.
	std::erase_if(ioGraph.links,
				  [&](const pcg::GraphLink& iLink) -> bool { return iLink.toNode == *to && iLink.toPin == toPin; });
	ioGraph.links.push_back({.fromNode = *from, .fromPin = fromPin, .toNode = *to, .toPin = toPin, .waypoints = {}});
	if (pcg::evaluate(ioGraph, {.size = {1, 1}, .seed = 0}).error_or(pcg::PcgError::EmptyRegion) ==
		pcg::PcgError::Cycle)
		return fail(CommandError::NotApplicable, "the link would make a node depend on itself");
	return Edit{.description = "Link pins"};
}

auto unlink(pcg::Graph& ioGraph, const CommandArgs& iArgs) -> expected<Edit, CommandFailure> {
	if (!iArgs.has("from_node") && !iArgs.has("to_node"))
		return fail(CommandError::MissingArgument, "`from_node` or `to_node` is needed");
	std::optional<core::UUID> from;
	std::optional<core::UUID> to;
	if (iArgs.has("from_node")) {
		const auto found = nodeArg(ioGraph, iArgs, "from_node");
		if (!found)
			return unexpected<CommandFailure>{found.error()};
		from = *found;
	}
	if (iArgs.has("to_node")) {
		const auto found = nodeArg(ioGraph, iArgs, "to_node");
		if (!found)
			return unexpected<CommandFailure>{found.error()};
		to = *found;
	}
	const auto fromPin = iArgs.getText("from_pin");
	const auto toPin = iArgs.getText("to_pin");
	const auto removed = std::erase_if(ioGraph.links, [&](const pcg::GraphLink& iLink) -> bool {
		return (!from || iLink.fromNode == *from) && (fromPin.empty() || iLink.fromPin == fromPin) &&
			   (!to || iLink.toNode == *to) && (toPin.empty() || iLink.toPin == toPin);
	});
	if (removed == 0)
		return fail(CommandError::NotApplicable, "no link matches");
	return Edit{.description = removed > 1 ? "Delete links" : "Delete link"};
}

auto setValue(pcg::Graph& ioGraph, const CommandArgs& iArgs) -> expected<Edit, CommandFailure> {
	const auto id = nodeArg(ioGraph, iArgs, "node");
	if (!id)
		return unexpected<CommandFailure>{id.error()};
	const auto key = iArgs.getText("key");
	const auto* type = typeOf(ioGraph, *id);
	const auto* param = type == nullptr ? nullptr : [&]() -> const pcg::ParamSpec* {
		const auto found = std::ranges::find(type->params, key, &pcg::ParamSpec::name);
		return found == type->params.end() ? nullptr : &*found;
	}();
	if (param == nullptr)
		return fail(CommandError::InvalidArgument, std::format("the node has no parameter `{}`", key));
	const auto value = iArgs.getText("value");
	if (param->type == pcg::ParamType::Choice && !value.empty() && !std::ranges::contains(param->choices, value))
		return fail(CommandError::InvalidArgument, std::format("`{}` is not a choice of `{}`", value, key));
	if ((param->type == pcg::ParamType::Float || param->type == pcg::ParamType::Int) && !value.empty()) {
		double number = 0.;
		if (const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), number);
			error != std::errc{} || end != value.data() + value.size() || !std::isfinite(number))
			return fail(CommandError::InvalidArgument, std::format("`{}` is not a number", value));
		if (number < static_cast<double>(param->min) || number > static_cast<double>(param->max))
			return fail(CommandError::InvalidArgument,
						std::format("`{}` lies outside {} to {}", value, param->min, param->max));
	}
	auto* node = ioGraph.findNode(*id);
	if (value.empty())
		node->values.erase(key);
	else
		node->values[key] = value;
	return Edit{.description = std::format("Set {}", key), .merge = iArgs.getBool("merge")};
}

// Points written `x,y; x,y`; nothing when one does not read.
auto parsePoints(const std::string_view iText) -> std::optional<std::vector<std::array<float, 2>>> {
	std::vector<std::array<float, 2>> points;
	for (const auto part: iText | std::views::split(';')) {
		const std::string_view item{part.begin(), part.end()};
		if (item.find_first_not_of(' ') == std::string_view::npos)
			continue;
		const auto comma = item.find(',');
		if (comma == std::string_view::npos)
			return std::nullopt;
		const auto number = [](std::string_view iPart) -> std::optional<float> {
			while (!iPart.empty() && iPart.front() == ' ') iPart.remove_prefix(1);
			while (!iPart.empty() && iPart.back() == ' ') iPart.remove_suffix(1);
			float value = 0.f;
			if (const auto [end, error] = std::from_chars(iPart.data(), iPart.data() + iPart.size(), value);
				iPart.empty() || error != std::errc{} || end != iPart.data() + iPart.size())
				return std::nullopt;
			return value;
		};
		const auto x = number(item.substr(0, comma));
		const auto y = number(item.substr(comma + 1));
		if (!x || !y)
			return std::nullopt;
		points.push_back({*x, *y});
	}
	return points;
}

auto setWaypoints(pcg::Graph& ioGraph, const CommandArgs& iArgs) -> expected<Edit, CommandFailure> {
	const auto to = nodeArg(ioGraph, iArgs, "to_node");
	if (!to)
		return unexpected<CommandFailure>{to.error()};
	const auto toPin = iArgs.getText("to_pin");
	const auto found = std::ranges::find_if(ioGraph.links, [&](const pcg::GraphLink& iLink) -> bool {
		return iLink.toNode == *to && iLink.toPin == toPin;
	});
	if (found == ioGraph.links.end())
		return fail(CommandError::InvalidArgument, std::format("no link reaches `{}`", toPin));
	const auto points = parsePoints(iArgs.getText("points"));
	if (!points)
		return fail(CommandError::InvalidArgument, "`points` must be written `x,y; x,y`");
	found->waypoints = *points;
	return Edit{.description = "Edit link waypoints"};
}

auto flag(const char* iName, const char* iDescription) -> ArgSpec {
	return {.name = iName, .type = ArgType::Bool, .description = iDescription, .defaultValue = ArgValue{false}};
}

auto vec2(const char* iName, const char* iDescription) -> ArgSpec {
	return {.name = iName, .type = ArgType::Vec2, .description = iDescription};
}

}// namespace

void addPcgGraphCommands(CommandRegistry& ioRegistry) {
	const auto add = [&ioRegistry](const char* iName, const char* iDescription, std::vector<ArgSpec> iArgs,
								   GraphEdit iEdit) -> void {
		iArgs.insert(iArgs.begin(), pathSpec());
		ioRegistry.add({.name = iName,
						.description = iDescription,
						.args = std::move(iArgs),
						.factory = {},
						.run = graphRunner(iEdit),
						.allowedInPlay = true,
						.needsScene = false});
	};
	ioRegistry.add({.name = "pcg.create",
					.description = "Create a `.owlpcg` PCG graph: a noise, a threshold and a tile output, or empty.",
					.args = {{.name = "path",
							  .type = ArgType::Text,
							  .required = true,
							  .description = "Graph file to write (`.owlpcg`, must not exist), its folders created.",
							  .projectPath = true},
							 flag("empty", "Write a graph without node.")},
					.factory = {},
					.run = createGraph,
					.allowedInPlay = true,
					.needsScene = false});
	const auto nodes = text("nodes", "Identifiers of the nodes (`12,34`).", true);
	add("pcg.add_node", "Add a node to a PCG graph; gives its identifier back as `node`.",
		{text("type", "Node type (`source.noise`, `field.threshold`, `output.tiles`...).", true),
		 vec2("position", "Top-left corner on the canvas (the origin when absent).")},
		addNode);
	add("pcg.remove_nodes", "Remove nodes of a PCG graph and their links.", {nodes}, removeNodes);
	add("pcg.move_nodes", "Move nodes of a PCG graph on the canvas by an offset.",
		{nodes, vec2("offset", "Offset in canvas units."), flag("merge", "Merge with the previous move (a drag).")},
		moveNodes);
	add("pcg.link", "Link an output pin to an input pin of the same type; the former link of the input goes.",
		{text("from_node", "Identifier of the node of the output.", true), text("from_pin", "The output pin.", true),
		 text("to_node", "Identifier of the node of the input.", true), text("to_pin", "The input pin.", true)},
		link);
	add("pcg.unlink", "Remove every link matching the ends given: a whole pin, or one link.",
		{text("from_node", "Node of the output."), text("from_pin", "The output pin; any when absent."),
		 text("to_node", "Node of the input."), text("to_pin", "The input pin; any when absent.")},
		unlink);
	add("pcg.set_value", "Set a parameter of a node; empty gives it its default back.",
		{text("node", "Identifier of the node.", true), text("key", "Parameter name.", true),
		 text("value", "Value, as text; empty clears it."), flag("merge", "Merge with the previous edit (a drag).")},
		setValue);
	add("pcg.set_link_waypoints", "Set the points the link of an input passes through on the canvas.",
		{text("to_node", "Identifier of the node of the input.", true), text("to_pin", "The input pin.", true),
		 text("points", "Points `x,y; x,y` in canvas units, from the output to the input; empty for none.")},
		setWaypoints);
}

}// namespace owl::nest::commands
