/**
 * @file NodeCanvasSerializer.cpp
 * @author Silmaen
 * @date 24/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "gui/widgets/NodeCanvasSerializer.h"

#include "core/FormatVersionYaml.h"
#include "core/YamlEmitter.h"
#include "platform/AtomicFile.h"

#include <cstdint>
#include <fstream>
#include <span>
#include <sstream>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace owl::gui::widgets {

namespace {
constexpr std::array<core::MigrationStep, 0> g_nodeGraphMigrations{};
constexpr core::DocumentFormat g_nodeGraphFormat{.name = "NodeGraph", .migrations = g_nodeGraphMigrations};

void emitPin(core::YamlEmitter& ioOut, const NodePin& iPin) {
	ioOut << core::yaml::Flow << core::yaml::BeginMap;
	ioOut << core::yaml::Key << "id" << core::yaml::Value << static_cast<uint64_t>(iPin.id);
	ioOut << core::yaml::Key << "label" << core::yaml::Value << iPin.label;
	ioOut << core::yaml::Key << "typeTag" << core::yaml::Value << iPin.typeTag;
	ioOut << core::yaml::EndMap;
}

void emitNode(core::YamlEmitter& ioOut, const Node& iNode) {
	ioOut << core::yaml::BeginMap;
	ioOut << core::yaml::Key << "id" << core::yaml::Value << static_cast<uint64_t>(iNode.id);
	ioOut << core::yaml::Key << "title" << core::yaml::Value << iNode.title;
	ioOut << core::yaml::Key << "position" << core::yaml::Value << core::yaml::Flow << core::yaml::BeginSeq
		  << iNode.position.x() << iNode.position.y() << core::yaml::EndSeq;
	ioOut << core::yaml::Key << "titleColor" << core::yaml::Value << core::yaml::Flow << core::yaml::BeginSeq
		  << iNode.titleColor.x() << iNode.titleColor.y() << iNode.titleColor.z() << iNode.titleColor.w()
		  << core::yaml::EndSeq;
	ioOut << core::yaml::Key << "inputs" << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& pin: iNode.inputs) emitPin(ioOut, pin);
	ioOut << core::yaml::EndSeq;
	ioOut << core::yaml::Key << "outputs" << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& pin: iNode.outputs) emitPin(ioOut, pin);
	ioOut << core::yaml::EndSeq;
	if (!iNode.customData.empty())
		ioOut << core::yaml::Key << "customData" << core::yaml::Value << core::yaml::Literal << iNode.customData;
	ioOut << core::yaml::EndMap;
}

void emitLink(core::YamlEmitter& ioOut, const Link& iLink) {
	ioOut << core::yaml::Flow << core::yaml::BeginMap;
	ioOut << core::yaml::Key << "id" << core::yaml::Value << static_cast<uint64_t>(iLink.id);
	ioOut << core::yaml::Key << "from" << core::yaml::Value << static_cast<uint64_t>(iLink.fromPin);
	ioOut << core::yaml::Key << "to" << core::yaml::Value << static_cast<uint64_t>(iLink.toPin);
	if (!iLink.waypoints.empty()) {
		ioOut << core::yaml::Key << "waypoints" << core::yaml::Value << core::yaml::BeginSeq;
		for (const auto& point: iLink.waypoints)
			ioOut << core::yaml::BeginSeq << point.x() << point.y() << core::yaml::EndSeq;
		ioOut << core::yaml::EndSeq;
	}
	if (!iLink.color.empty())
		ioOut << core::yaml::Key << "color" << core::yaml::Value << iLink.color;
	ioOut << core::yaml::EndMap;
}

auto parseWaypoints(const core::YamlNode& iLink) -> std::vector<math::vec2f> {
	std::vector<math::vec2f> waypoints;
	for (const auto point: iLink["waypoints"])
		if (point.isSequence() && point.size() == 2)
			waypoints.emplace_back(point[0].as<float>(), point[1].as<float>());
	return waypoints;
}

auto parsePin(const core::YamlNode& iPin, PinKind iKind) -> std::optional<NodePin> {
	if (!iPin["id"])
		return std::nullopt;
	NodePin pin;
	pin.id = core::UUID{iPin["id"].as<uint64_t>()};
	pin.label = iPin["label"] ? iPin["label"].as<std::string>() : std::string{};
	pin.typeTag = iPin["typeTag"] ? iPin["typeTag"].as<std::string>() : std::string{};
	pin.kind = iKind;
	return pin;
}

auto parseNode(const core::YamlNode& iNode) -> std::optional<Node> {
	if (!iNode["id"])
		return std::nullopt;
	Node node;
	node.id = core::UUID{iNode["id"].as<uint64_t>()};
	node.title = iNode["title"] ? iNode["title"].as<std::string>() : std::string{};
	if (const auto pos = iNode["position"]; pos && pos.isSequence() && pos.size() >= 2)
		node.position = {pos[0].as<float>(), pos[1].as<float>()};
	if (const auto col = iNode["titleColor"]; col && col.isSequence() && col.size() >= 4)
		node.titleColor = {col[0].as<float>(), col[1].as<float>(), col[2].as<float>(), col[3].as<float>()};
	if (const auto ins = iNode["inputs"]; ins && ins.isSequence()) {
		for (const auto raw: ins)
			if (auto pin = parsePin(raw, PinKind::Input))
				node.inputs.push_back(std::move(*pin));
	}
	if (const auto outs = iNode["outputs"]; outs && outs.isSequence()) {
		for (const auto raw: outs)
			if (auto pin = parsePin(raw, PinKind::Output))
				node.outputs.push_back(std::move(*pin));
	}
	if (const auto cd = iNode["customData"]; cd)
		node.customData = cd.as<std::string>();
	return node;
}

void emitCanvas(core::YamlEmitter& ioOut, const NodeCanvas& iCanvas, std::string_view iName) {
	ioOut << core::yaml::BeginMap;
	ioOut << core::yaml::Key << "NodeGraph" << core::yaml::Value << std::string{iName};
	core::emitFormatVersion(ioOut, g_nodeGraphFormat);
	ioOut << core::yaml::Key << "Nodes" << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& node: iCanvas.nodes()) emitNode(ioOut, node);
	ioOut << core::yaml::EndSeq;
	ioOut << core::yaml::Key << "Links" << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& link: iCanvas.links()) emitLink(ioOut, link);
	ioOut << core::yaml::EndSeq;
	ioOut << core::yaml::EndMap;
}

}// namespace

auto NodeCanvasSerializer::serializeToString(const NodeCanvas& iCanvas, std::string_view iName) -> std::string {
	core::YamlEmitter out;
	emitCanvas(out, iCanvas, iName);
	return std::string{out.str()};
}

auto NodeCanvasSerializer::format() -> const core::DocumentFormat& { return g_nodeGraphFormat; }

auto NodeCanvasSerializer::deserializeFromString(NodeCanvas& ioCanvas, std::string_view iYaml) -> bool {
	uniq<core::YamlDocument> rootDocument;
	try {
		rootDocument = mkUniq<core::YamlDocument>(std::string{iYaml});
	} catch (const core::YamlError& ex) {
		OWL_CORE_ERROR("NodeCanvasSerializer: YAML parse error: {}.", ex.what())
		return false;
	}
	const auto root = rootDocument->getEditableRoot();
	if (!root || !root.isMap()) {
		OWL_CORE_ERROR("NodeCanvasSerializer: The top-level YAML is not a map.")
		return false;
	}
	if (!core::upgradeYamlDocument(g_nodeGraphFormat, root, "<buffer>")) {
		OWL_CORE_ERROR("NodeCanvasSerializer: The document cannot be read.")
		return false;
	}

	ioCanvas.clear();
	try {
		if (const auto nodes = root["Nodes"]; nodes && nodes.isSequence()) {
			for (const auto raw: nodes) {
				if (auto node = parseNode(raw))
					ioCanvas.addNode(std::move(*node));
			}
		}
		if (const auto links = root["Links"]; links && links.isSequence()) {
			for (const auto raw: links) {
				if (!raw["from"] || !raw["to"])
					continue;
				const core::UUID fromPin{raw["from"].as<uint64_t>()};
				const core::UUID toPin{raw["to"].as<uint64_t>()};
				const auto link = ioCanvas.addLink(fromPin, toPin, parseWaypoints(raw));
				if (const auto color = raw["color"]; color)
					std::ignore = ioCanvas.setLinkColor(link, color.as<std::string>(""));
			}
		}
	} catch (const core::YamlError& ex) {
		OWL_CORE_ERROR("NodeCanvasSerializer: Invalid value: {}.", ex.what())
		ioCanvas.clear();
		return false;
	}
	return true;
}

auto NodeCanvasSerializer::serializeToFile(const NodeCanvas& iCanvas, const std::filesystem::path& iPath,
										   std::string_view iName) -> bool {
	if (const auto written = platform::writeFileAtomic(iPath, serializeToString(iCanvas, iName)); !written) {
		OWL_CORE_ERROR("NodeCanvasSerializer: Cannot write '{}': {}.", iPath.string(), describe(written.error()))
		return false;
	}
	return true;
}

auto NodeCanvasSerializer::deserializeFromFile(NodeCanvas& ioCanvas, const std::filesystem::path& iPath) -> bool {
	const std::ifstream in(iPath);
	if (!in) {
		OWL_CORE_WARN("NodeCanvasSerializer: Cannot open '{}' for reading.", iPath.string())
		return false;
	}
	std::stringstream ss;
	ss << in.rdbuf();
	return deserializeFromString(ioCanvas, ss.str());
}

auto NodeCanvasSerializer::serializeSubset(const NodeCanvas& iCanvas, std::span<const core::UUID> iNodeIds)
		-> std::string {
	if (iNodeIds.empty())
		return {};

	NodeCanvas subset;
	std::unordered_map<uint64_t, bool> idSet;
	for (const auto id: iNodeIds) idSet.emplace(static_cast<uint64_t>(id), true);
	std::unordered_map<uint64_t, bool> pinsInSubset;

	for (const auto& node: iCanvas.nodes()) {
		if (!idSet.contains(static_cast<uint64_t>(node.id)))
			continue;
		subset.addNode(node);
		for (const auto& pin: node.inputs) pinsInSubset.emplace(static_cast<uint64_t>(pin.id), true);
		for (const auto& pin: node.outputs) pinsInSubset.emplace(static_cast<uint64_t>(pin.id), true);
	}
	for (const auto& link: iCanvas.links()) {
		if (pinsInSubset.contains(static_cast<uint64_t>(link.fromPin)) &&
			pinsInSubset.contains(static_cast<uint64_t>(link.toPin))) {
			std::ignore = subset.setLinkColor(subset.addLink(link.fromPin, link.toPin, link.waypoints), link.color);
		}
	}
	return serializeToString(subset);
}

auto NodeCanvasSerializer::pasteSubset(NodeCanvas& ioCanvas, std::string_view iYaml) -> std::vector<core::UUID> {
	uniq<core::YamlDocument> rootDocument;
	try {
		rootDocument = mkUniq<core::YamlDocument>(std::string{iYaml});
	} catch (const core::YamlError&) { return {}; }
	const auto root = rootDocument->getRoot();
	if (!root || !root.isMap())
		return {};

	std::unordered_map<uint64_t, core::UUID> pinIdMap;
	std::vector<core::UUID> createdNodeIds;

	if (const auto nodes = root["Nodes"]; nodes && nodes.isSequence()) {
		for (const auto raw: nodes) {
			auto parsed = parseNode(raw);
			if (!parsed)
				continue;
			// Fresh UUID for the node.
			parsed->id = core::UUID{};
			// Fresh UUIDs for every pin, keep the mapping for link rewriting.
			for (auto& pin: parsed->inputs) {
				const auto oldId = static_cast<uint64_t>(pin.id);
				pin.id = core::UUID{};
				pinIdMap.emplace(oldId, pin.id);
			}
			for (auto& pin: parsed->outputs) {
				const auto oldId = static_cast<uint64_t>(pin.id);
				pin.id = core::UUID{};
				pinIdMap.emplace(oldId, pin.id);
			}
			createdNodeIds.push_back(ioCanvas.addNode(std::move(*parsed)));
		}
	}

	if (const auto links = root["Links"]; links && links.isSequence()) {
		for (const auto raw: links) {
			if (!raw["from"] || !raw["to"])
				continue;
			const auto oldFrom = raw["from"].as<uint64_t>();
			const auto oldTo = raw["to"].as<uint64_t>();
			const auto fromIt = pinIdMap.find(oldFrom);
			const auto toIt = pinIdMap.find(oldTo);
			if (fromIt == pinIdMap.end() || toIt == pinIdMap.end())
				continue;
			const auto link = ioCanvas.addLink(fromIt->second, toIt->second, parseWaypoints(raw));
			if (const auto color = raw["color"]; color)
				std::ignore = ioCanvas.setLinkColor(link, color.as<std::string>(""));
		}
	}
	return createdNodeIds;
}

}// namespace owl::gui::widgets
