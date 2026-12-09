/**
 * @file MaterialGraphYaml.cpp
 * @author Silmaen
 * @date 09/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "MaterialGraphYaml.h"

#include <magic_enum/magic_enum.hpp>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace owl::renderer {

namespace {

void emitPins(core::YamlEmitter& ioOut, const char* iKey, const std::vector<MaterialPinSpec>& iPins) {
	ioOut << core::yaml::Key << iKey << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& pin: iPins) {
		ioOut << core::yaml::Flow << core::yaml::BeginMap;
		ioOut << core::yaml::Key << "name" << core::yaml::Value << pin.name;
		ioOut << core::yaml::Key << "type" << core::yaml::Value << std::string{magic_enum::enum_name(pin.type)};
		if (!pin.defaultValue.empty())
			ioOut << core::yaml::Key << "default" << core::yaml::Value << pin.defaultValue;
		ioOut << core::yaml::EndMap;
	}
	ioOut << core::yaml::EndSeq;
}

void emitNodes(core::YamlEmitter& ioOut, const std::vector<MaterialGraphNode>& iNodes,
			   const std::vector<MaterialGraphLink>& iLinks) {
	ioOut << core::yaml::Key << "nodes" << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& node: iNodes) {
		ioOut << core::yaml::BeginMap;
		ioOut << core::yaml::Key << "id" << core::yaml::Value << static_cast<uint64_t>(node.id);
		ioOut << core::yaml::Key << "type" << core::yaml::Value << node.type;
		ioOut << core::yaml::Key << "position" << core::yaml::Value << core::yaml::Flow << core::yaml::BeginSeq
			  << node.position[0] << node.position[1] << core::yaml::EndSeq;
		if (!node.values.empty()) {
			ioOut << core::yaml::Key << "values" << core::yaml::Value << core::yaml::BeginMap;
			for (const auto& [key, value]: node.values) ioOut << core::yaml::Key << key << core::yaml::Value << value;
			ioOut << core::yaml::EndMap;
		}
		ioOut << core::yaml::EndMap;
	}
	ioOut << core::yaml::EndSeq;
	ioOut << core::yaml::Key << "links" << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& link: iLinks) {
		ioOut << core::yaml::Flow << core::yaml::BeginMap;
		ioOut << core::yaml::Key << "from" << core::yaml::Value << static_cast<uint64_t>(link.fromNode);
		ioOut << core::yaml::Key << "fromPin" << core::yaml::Value << link.fromPin;
		ioOut << core::yaml::Key << "to" << core::yaml::Value << static_cast<uint64_t>(link.toNode);
		ioOut << core::yaml::Key << "toPin" << core::yaml::Value << link.toPin;
		ioOut << core::yaml::EndMap;
	}
	ioOut << core::yaml::EndSeq;
}

auto parsePins(const core::YamlNode& iPins) -> std::vector<MaterialPinSpec> {
	std::vector<MaterialPinSpec> pins;
	if (!iPins || !iPins.isSequence())
		return pins;
	for (const auto entry: iPins) {
		MaterialPinSpec pin{.name = entry["name"].as<std::string>(),
							.type = magic_enum::enum_cast<MaterialPinType>(entry["type"].as<std::string>())
											.value_or(MaterialPinType::Float),
							.defaultValue = {}};
		if (const auto value = entry["default"]; value)
			pin.defaultValue = value.as<std::string>();
		pins.push_back(std::move(pin));
	}
	return pins;
}

void parseNodes(const core::YamlNode& iNode, std::vector<MaterialGraphNode>& oNodes,
				std::vector<MaterialGraphLink>& oLinks) {
	if (const auto nodes = iNode["nodes"]; nodes && nodes.isSequence()) {
		for (const auto entry: nodes) {
			MaterialGraphNode node{.id = core::UUID{entry["id"].as<uint64_t>()},
								   .type = entry["type"].as<std::string>(),
								   .position = {0.f, 0.f},
								   .values = {}};
			if (const auto pos = entry["position"]; pos && pos.isSequence() && pos.size() >= 2)
				node.position = {pos[0].as<float>(), pos[1].as<float>()};
			if (const auto values = entry["values"]; values && values.isMap()) {
				for (const auto item: values) node.values[std::string{item.getKey()}] = item.as<std::string>();
			}
			oNodes.push_back(std::move(node));
		}
	}
	if (const auto links = iNode["links"]; links && links.isSequence()) {
		for (const auto entry: links)
			oLinks.push_back({.fromNode = core::UUID{entry["from"].as<uint64_t>()},
							  .fromPin = entry["fromPin"].as<std::string>(),
							  .toNode = core::UUID{entry["to"].as<uint64_t>()},
							  .toPin = entry["toPin"].as<std::string>()});
	}
}

}// namespace

void emitMaterialGraph(core::YamlEmitter& ioOut, const MaterialGraph& iGraph) {
	ioOut << core::yaml::BeginMap;
	if (!iGraph.parameters.empty()) {
		ioOut << core::yaml::Key << "parameters" << core::yaml::Value << core::yaml::BeginSeq;
		for (const auto& parameter: iGraph.parameters) {
			ioOut << core::yaml::Flow << core::yaml::BeginMap;
			ioOut << core::yaml::Key << "name" << core::yaml::Value << parameter.name;
			ioOut << core::yaml::Key << "type" << core::yaml::Value
				  << std::string{magic_enum::enum_name(parameter.type)};
			ioOut << core::yaml::Key << "default" << core::yaml::Value << parameter.defaultValue;
			ioOut << core::yaml::EndMap;
		}
		ioOut << core::yaml::EndSeq;
	}
	if (!iGraph.customNodes.empty()) {
		ioOut << core::yaml::Key << "customNodes" << core::yaml::Value << core::yaml::BeginSeq;
		for (const auto& custom: iGraph.customNodes) {
			ioOut << core::yaml::BeginMap;
			ioOut << core::yaml::Key << "name" << core::yaml::Value << custom.name;
			if (!custom.title.empty())
				ioOut << core::yaml::Key << "title" << core::yaml::Value << custom.title;
			emitPins(ioOut, "inputs", custom.inputs);
			emitPins(ioOut, "outputs", custom.outputs);
			ioOut << core::yaml::Key << "code" << core::yaml::Value << core::yaml::Literal << custom.code;
			ioOut << core::yaml::EndMap;
		}
		ioOut << core::yaml::EndSeq;
	}
	if (!iGraph.functions.empty()) {
		ioOut << core::yaml::Key << "functions" << core::yaml::Value << core::yaml::BeginSeq;
		for (const auto& function: iGraph.functions) {
			ioOut << core::yaml::BeginMap;
			ioOut << core::yaml::Key << "name" << core::yaml::Value << function.name;
			emitPins(ioOut, "inputs", function.inputs);
			emitPins(ioOut, "outputs", function.outputs);
			emitNodes(ioOut, function.nodes, function.links);
			ioOut << core::yaml::EndMap;
		}
		ioOut << core::yaml::EndSeq;
	}
	emitNodes(ioOut, iGraph.nodes, iGraph.links);
	ioOut << core::yaml::EndMap;
}

auto parseMaterialGraph(const core::YamlNode& iNode) -> MaterialGraph {
	MaterialGraph graph;
	if (const auto parameters = iNode["parameters"]; parameters && parameters.isSequence()) {
		for (const auto entry: parameters)
			graph.parameters.push_back(
					{.name = entry["name"].as<std::string>(),
					 .type = magic_enum::enum_cast<MaterialParameterType>(entry["type"].as<std::string>())
									 .value_or(MaterialParameterType::Float),
					 .defaultValue = entry["default"] ? entry["default"].as<std::string>() : std::string{}});
	}
	if (const auto customs = iNode["customNodes"]; customs && customs.isSequence()) {
		for (const auto entry: customs) {
			auto code = entry["code"] ? entry["code"].as<std::string>() : std::string{};
			while (code.ends_with('\n')) code.pop_back();
			graph.customNodes.push_back({.name = entry["name"].as<std::string>(),
										 .title = entry["title"] ? entry["title"].as<std::string>() : std::string{},
										 .inputs = parsePins(entry["inputs"]),
										 .outputs = parsePins(entry["outputs"]),
										 .code = std::move(code)});
		}
	}
	if (const auto functions = iNode["functions"]; functions && functions.isSequence()) {
		for (const auto entry: functions) {
			MaterialFunction function{.name = entry["name"].as<std::string>(),
									  .inputs = parsePins(entry["inputs"]),
									  .outputs = parsePins(entry["outputs"]),
									  .nodes = {},
									  .links = {}};
			parseNodes(entry, function.nodes, function.links);
			graph.functions.push_back(std::move(function));
		}
	}
	parseNodes(iNode, graph.nodes, graph.links);
	return graph;
}

}// namespace owl::renderer
