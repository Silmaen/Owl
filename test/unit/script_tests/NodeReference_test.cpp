/**
 * @file NodeReference_test.cpp
 * @author Silmaen
 * @date 18/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <scene/ai/BehaviourTree.h>
#include <scene/pcg/PcgGraph.h>
#include <script/visual/VisualScript.h>
#if OWL_WITH_RENDER
#include <renderer/MaterialGraph.h>
#endif

#include <algorithm>
#include <array>
#include <cstddef>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <ios>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

// The node references of the graph editors, generated from their node catalogues like the Lua API reference.

struct ReferenceFile {
	std::string name;
	std::string content;
};

using Row = std::array<std::string, 4>;

auto readText(const std::filesystem::path& iPath) -> std::string {
	const std::ifstream file(iPath, std::ios::binary);
	std::ostringstream text;
	text << file.rdbuf();
	return text.str();
}

// Width of a cell as shown: one column per code point.
auto widthOf(const std::string_view iText) -> size_t {
	return static_cast<size_t>(
			std::ranges::count_if(iText, [](const char iChar) -> bool { return (iChar & 0xC0) != 0x80; }));
}

auto cell(const std::string_view iText) -> std::string {
	std::string out;
	for (const char character: iText) {
		// `@` would start a Doxygen command; the Markdown escape shows it as is everywhere.
		if (character == '|' || character == '@')
			out += std::format("\\{}", character);
		else if (character == '\n')
			out += ' ';
		else
			out += character;
	}
	return out.empty() ? std::string{"—"} : out;
}

auto markdownTable(const std::span<const Row> iRows, const size_t iColumns) -> std::string {
	std::array<size_t, 4> widths{};
	for (const auto& row: iRows)
		for (size_t c = 0; c < iColumns; ++c) widths[c] = std::max(widths[c], widthOf(row[c]));
	std::string out;
	const auto line = [&](const Row& iRow) -> void {
		out += '|';
		for (size_t c = 0; c < iColumns; ++c)
			out += ' ' + iRow[c] + std::string(widths[c] - widthOf(iRow[c]), ' ') + " |";
		out += '\n';
	};
	line(iRows.front());
	out += '|';
	for (size_t c = 0; c < iColumns; ++c) out += std::string(widths[c] + 2, '-') + '|';
	out += '\n';
	for (const auto& row: iRows.subspan(1)) line(row);
	return out;
}

auto header(const std::string_view iTitle, const std::string_view iFile, const std::string_view iReadFirst,
			const std::string_view iCatalogue) -> std::string {
	return std::format("# {} {{#page-{}}}\n\n[TOC]\n\n**Level:** Confirmed. **Read first:** {}.\n\n"
					   "Every node of the palette, by palette group. This page is generated from the node catalogue "
					   "({}): do not edit it by hand. When a node changes, `owl_script_tests_unit_test` fails and "
					   "writes the new pages to `node-reference/` in its working directory: copy them over "
					   "`doc/pages/`.\n",
					   iTitle, iFile.substr(0, iFile.find('.')), iReadFirst, iCatalogue);
}

auto join(const std::vector<std::string>& iParts) -> std::string {
	std::string out;
	for (const auto& part: iParts) out += (out.empty() ? "" : "; ") + part;
	return out;
}

// Groups in the order of their first node.
template<typename Node, typename GroupOf>
auto groupsOf(const std::vector<Node>& iNodes, const GroupOf& iGroupOf) -> std::vector<std::string> {
	std::vector<std::string> groups;
	for (const auto& node: iNodes)
		if (const std::string group{std::invoke(iGroupOf, node)}; std::ranges::find(groups, group) == groups.end())
			groups.push_back(group);
	return groups;
}

// ---- Visual scripts ----

constexpr std::array<std::string_view, 13> g_visualPinTypes{"exec",      "boolean", "integer", "number",  "text",
															"table",     "entity",  "vector2", "vector3", "colour",
															"transform", "matrix",  "any"};

auto visualPins(const std::vector<owl::script::visual::PinSpec>& iPins) -> std::string {
	std::vector<std::string> parts;
	for (const auto& pin: iPins) {
		if (!pin.group.empty() && pin.components.empty())
			continue;// A component pin shown through its grouped pin.
		std::string text = std::format("{} ({})", pin.name.empty() ? std::string{"then"} : pin.name,
									   g_visualPinTypes[static_cast<size_t>(pin.type)]);
		if (!pin.defaultValue.empty())
			text += std::format(" = {}", pin.defaultValue);
		if (pin.optional)
			text += ", optional";
		parts.push_back(text);
	}
	return join(parts);
}

auto visualScriptReference() -> ReferenceFile {
	using namespace owl::script::visual;
	std::vector<NodeType> nodes;
	for (const auto& type: getNodeTypes())
		if (type.kind != NodeKind::Call)
			nodes.push_back(type);
	std::string content =
			header("Visual script nodes", "nodes-visual-scripts.md", "[Visual scripts](visual-scripts.md)",
				   "`getNodeTypes()` of `script/visual/VisualScript.h`");
	content += "\nThe nodes that call the engine, one per function of the [Lua API](lua-api.md), are left out: their "
			   "pins are the parameters and the results of the function.\n";
	for (const auto& group: groupsOf(nodes, &NodeType::category)) {
		content += std::format("\n## {}\n\n", group);
		std::vector<Row> rows{{"Node", "Inputs", "Outputs", "Description"}};
		for (const auto& node: nodes)
			if (node.category == group)
				rows.push_back({std::format("**{}** (`{}`)", cell(node.title), node.id), cell(visualPins(node.inputs)),
								cell(visualPins(node.outputs)), cell(node.description)});
		content += markdownTable(rows, 4);
	}
	return {.name = "nodes-visual-scripts.md", .content = std::move(content)};
}

// ---- PCG graphs ----

auto pcgParams(const std::vector<owl::scene::pcg::ParamSpec>& iParams) -> std::string {
	std::vector<std::string> parts;
	for (const auto& param: iParams) {
		std::string text = param.name;
		switch (param.type) {
			case owl::scene::pcg::ParamType::Choice:
				text += std::format(" (one of {})", join(param.choices));
				break;
			case owl::scene::pcg::ParamType::Int:
				text += std::format(" (integer, {} to {})", param.min, param.max);
				break;
			case owl::scene::pcg::ParamType::Float:
				text += std::format(" (number, {} to {})", param.min, param.max);
				break;
		}
		if (!param.defaultValue.empty())
			text += std::format(" = {}", param.defaultValue);
		if (!param.description.empty())
			text += std::format(": {}", param.description);
		parts.push_back(text);
	}
	return join(parts);
}

auto pcgPins(const std::vector<owl::scene::pcg::PinSpec>& iPins) -> std::string {
	std::vector<std::string> parts;
	for (const auto& pin: iPins)
		parts.push_back(
				std::format("{} ({})", pin.name, pin.type == owl::scene::pcg::PinType::Field ? "field" : "points"));
	return join(parts);
}

auto pcgReference() -> ReferenceFile {
	using namespace owl::scene::pcg;
	const auto& nodes = getNodeTypes();
	std::string content = header("PCG graph nodes", "nodes-pcg.md", "[PCG graphs](pcg_graphs.md)",
								 "`getNodeTypes()` of `scene/pcg/PcgGraph.h`");
	for (const auto& group: groupsOf(nodes, &NodeType::category)) {
		content += std::format("\n## {}\n\n", group);
		std::vector<Row> rows{{"Node", "Pins", "Parameters", "Description"}};
		for (const auto& node: nodes)
			if (node.category == group)
				rows.push_back({std::format("**{}** (`{}`)", cell(node.title), node.id),
								cell(std::format("{}{}{}", pcgPins(node.inputs),
												 node.inputs.empty() || node.outputs.empty() ? "" : " → ",
												 pcgPins(node.outputs))),
								cell(pcgParams(node.params)), cell(node.description)});
		content += markdownTable(rows, 4);
	}
	return {.name = "nodes-pcg.md", .content = std::move(content)};
}

// ---- Behaviour trees ----

constexpr std::array<std::string_view, 5> g_treeKinds{"Root", "Composites", "Decorators", "Conditions", "Actions"};
constexpr std::array<std::string_view, 6> g_treeParamTypes{"number", "integer", "flag",
														   "text",   "choice",  "blackboard key"};

auto treeParams(const std::vector<owl::scene::ai::ParamSpec>& iParams) -> std::string {
	std::vector<std::string> parts;
	for (const auto& param: iParams) {
		std::string text = std::format("{} ({})", param.name, g_treeParamTypes[static_cast<size_t>(param.type)]);
		if (param.type == owl::scene::ai::ParamType::Choice)
			text = std::format("{} (one of {})", param.name, join(param.choices));
		if (!param.defaultValue.empty())
			text += std::format(" = {}", param.defaultValue);
		if (!param.description.empty())
			text += std::format(": {}", param.description);
		parts.push_back(text);
	}
	return join(parts);
}

auto behaviourTreeReference() -> ReferenceFile {
	using namespace owl::scene::ai;
	const auto& nodes = getNodeTypes();
	std::string content =
			header("Behaviour tree nodes", "nodes-behaviour-trees.md", "[AI: steering and behaviour trees](ai.md)",
				   "`getNodeTypes()` of `scene/ai/BehaviourTree.h`");
	const auto kindOf = [](const NodeType& iNode) -> std::string_view {
		return g_treeKinds[static_cast<size_t>(iNode.kind)];
	};
	for (const auto& group: groupsOf(nodes, kindOf)) {
		content += std::format("\n## {}\n\n", group);
		std::vector<Row> rows{{"Node", "Parameters", "Description", ""}};
		for (const auto& node: nodes)
			if (kindOf(node) == group)
				rows.push_back({std::format("**{}** (`{}`)", cell(node.title), node.id), cell(treeParams(node.params)),
								cell(node.description), ""});
		content += markdownTable(rows, 3);
	}
	return {.name = "nodes-behaviour-trees.md", .content = std::move(content)};
}

// ---- Material graphs ----

#if OWL_WITH_RENDER
constexpr std::array<std::string_view, 5> g_materialPinTypes{"float", "float2", "float3", "float4", "any"};
constexpr std::array<std::string_view, 5> g_materialValueTypes{"number", "vector", "colour", "choice", "name"};

auto materialPins(const std::vector<owl::renderer::MaterialPinSpec>& iPins) -> std::string {
	std::vector<std::string> parts;
	for (const auto& pin: iPins) {
		std::string text = std::format("{} ({})", pin.name, g_materialPinTypes[static_cast<size_t>(pin.type)]);
		if (!pin.defaultValue.empty())
			text += std::format(" = {}", pin.defaultValue);
		parts.push_back(text);
	}
	return join(parts);
}

auto materialSettings(const std::vector<owl::renderer::MaterialSettingSpec>& iSettings) -> std::string {
	std::vector<std::string> parts;
	for (const auto& setting: iSettings) {
		std::string text =
				setting.type == owl::renderer::MaterialValueType::Choice
						? std::format("{} (one of {})", setting.name, join(setting.choices))
						: std::format("{} ({})", setting.name, g_materialValueTypes[static_cast<size_t>(setting.type)]);
		if (!setting.defaultValue.empty())
			text += std::format(" = {}", setting.defaultValue);
		if (!setting.description.empty())
			text += std::format(": {}", setting.description);
		parts.push_back(text);
	}
	return join(parts);
}

auto materialReference() -> ReferenceFile {
	using namespace owl::renderer;
	const auto& nodes = getMaterialNodeTypes();
	std::string content = header("Material graph nodes", "nodes-materials.md", "[Material graphs](editor_documents.md)",
								 "`getMaterialNodeTypes()` of `renderer/MaterialGraph.h`");
	for (const auto& group: groupsOf(nodes, &MaterialNodeType::category)) {
		content += std::format("\n## {}\n\n", group);
		std::vector<Row> rows{{"Node", "Inputs → outputs", "Settings", "Description"}};
		for (const auto& node: nodes)
			if (node.category == group)
				rows.push_back({std::format("**{}** (`{}`)", cell(node.title), node.id),
								cell(std::format("{} → {}", materialPins(node.inputs), materialPins(node.outputs))),
								cell(materialSettings(node.settings)), cell(node.description)});
		content += markdownTable(rows, 4);
	}
	return {.name = "nodes-materials.md", .content = std::move(content)};
}
#endif

auto generateNodeReference() -> std::vector<ReferenceFile> {
	std::vector<ReferenceFile> files{visualScriptReference()};
#if OWL_WITH_RENDER
	files.push_back(materialReference());
#endif
	files.push_back(pcgReference());
	files.push_back(behaviourTreeReference());
	return files;
}

}// namespace

TEST(NodeReference, EveryNodeOfEveryGraphEditorIsDocumented) {
	const auto files = generateNodeReference();
	for (const auto& type: owl::script::visual::getNodeTypes()) {
		if (type.kind != owl::script::visual::NodeKind::Call) {
			EXPECT_NE(files[0].content.find(std::format("(`{}`)", type.id)), std::string::npos) << type.id;
		}
	}
	const auto pagesDir = owl::test::getRootPath() / "doc" / "pages";
	const auto toc = readText(owl::test::getRootPath() / "doc" / "help.yml");
	std::vector<std::string> stale;
	for (const auto& file: files) {
		EXPECT_NE(toc.find("- doc/pages/" + file.name + "\n"), std::string::npos)
				<< file.name << " not in doc/help.yml";
		if (readText(pagesDir / file.name) != file.content)
			stale.push_back(file.name);
	}
	if (stale.empty())
		return;
	const auto outDir = std::filesystem::current_path() / "node-reference";
	std::filesystem::create_directories(outDir);
	for (const auto& file: files) std::ofstream(outDir / file.name, std::ios::binary) << file.content;
	std::string list;
	for (const auto& name: stale) list += "\n  " + name;
	FAIL() << "The node reference is out of date:" << list << "\ncopy " << outDir.string() << "/*.md over doc/pages/.";
}
