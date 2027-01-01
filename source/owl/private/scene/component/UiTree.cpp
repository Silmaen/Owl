/**
 * @file UiTree.cpp
 * @author Silmaen
 * @date 31/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "scene/component/UiTree.h"

#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace owl::scene::component {

auto UiTree::hasChildren(const size_t iNode) const -> bool {
	return iNode < nodes.size() && iNode + 1 < nodes.size() && nodes[iNode + 1].depth > nodes[iNode].depth;
}

auto UiTree::parentOf(const size_t iNode) const -> std::optional<size_t> {
	if (iNode >= nodes.size())
		return std::nullopt;
	for (size_t previous = iNode; previous > 0; --previous)
		if (nodes[previous - 1].depth < nodes[iNode].depth)
			return previous - 1;
	return std::nullopt;
}

void UiTree::rebuildRows() {
	rows.clear();
	std::optional<int32_t> folded;
	for (size_t node = 0; node < nodes.size(); ++node) {
		const int32_t depth = nodes[node].depth;
		if (folded && depth <= *folded)
			folded.reset();
		if (folded)
			continue;
		rows.push_back(node);
		if (!nodes[node].expanded && hasChildren(node))
			folded = depth;
	}
}

auto UiTree::nodeOfRow(const size_t iRow) const -> std::optional<size_t> {
	if (iRow >= rows.size())
		return std::nullopt;
	return rows[iRow];
}

auto UiTree::rowOfNode(const size_t iNode) const -> std::optional<size_t> {
	for (size_t row = 0; row < rows.size(); ++row)
		if (rows[row] == iNode)
			return row;
	return std::nullopt;
}

auto UiTree::setExpanded(const size_t iNode, const bool iExpanded) -> bool {
	if (iNode >= nodes.size() || nodes[iNode].expanded == iExpanded)
		return false;
	nodes[iNode].expanded = iExpanded;
	return true;
}

auto UiTree::reveal(const size_t iNode) -> bool {
	bool changed = false;
	for (auto parent = parentOf(iNode); parent; parent = parentOf(*parent))
		changed = setExpanded(*parent, true) || changed;
	return changed;
}

namespace {

// The row of a shown node takes its texts, icon and colour; a changed icon drops the texture resolved for the old one.
void writeRow(const UiTree::Node& iNode, UiListRow& ioRow) {
	ioRow.text = iNode.text;
	ioRow.detail = iNode.detail;
	ioRow.color = iNode.color;
	ioRow.iconFrame = iNode.iconFrame;
	ioRow.iconColor = iNode.iconColor;
	ioRow.bound = true;
	if (ioRow.iconReference != iNode.icon) {
		ioRow.iconReference = iNode.icon;
		ioRow.icon = nullptr;
	}
}

}// namespace

void UiTree::updateRow(const size_t iNode, UiList& ioList) const {
	const auto row = rowOfNode(iNode);
	if (!row || *row >= ioList.rows.size())
		return;
	writeRow(nodes[iNode], ioList.rows[*row]);
}

void UiTree::rebuild(UiList& ioList) {
	const bool hadRows = !rows.empty();
	std::optional<size_t> selected;
	if (hadRows && ioList.selectedIndex >= 0)
		selected = nodeOfRow(static_cast<size_t>(ioList.selectedIndex));
	rebuildRows();
	ioList.setCount(static_cast<uint32_t>(rows.size()));
	ioList.rows.resize(rows.size());
	for (size_t row = 0; row < rows.size(); ++row) writeRow(nodes[rows[row]], ioList.rows[row]);
	if (!hadRows)
		return;
	ioList.selectedIndex = -1;
	auto target = selected;
	while (target && !rowOfNode(*target)) target = parentOf(*target);
	if (target)
		ioList.selectedIndex = static_cast<int32_t>(*rowOfNode(*target));
}

void UiTree::serialize(const core::Serializer& iOut) const {
	auto& emitter = iOut.getImpl()->emitter;
	emitter << core::yaml::Key << key();
	emitter << core::yaml::BeginMap;
	emitter << core::yaml::Key << "nodes" << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& node: nodes) {
		emitter << core::yaml::Flow << core::yaml::BeginMap;
		emitter << core::yaml::Key << "text" << core::yaml::Value << node.text;
		emitter << core::yaml::Key << "depth" << core::yaml::Value << node.depth;
		emitter << core::yaml::Key << "expanded" << core::yaml::Value << node.expanded;
		if (!node.detail.empty())
			emitter << core::yaml::Key << "detail" << core::yaml::Value << node.detail;
		if (!node.icon.empty())
			emitter << core::yaml::Key << "icon" << core::yaml::Value << node.icon;
		if (node.color) {
			const auto& color = *node.color;
			emitter << core::yaml::Key << "color" << core::yaml::Value << core::yaml::Flow << core::yaml::BeginSeq
					<< color.x() << color.y() << color.z() << color.w() << core::yaml::EndSeq;
		}
		if (node.iconFrame != 0)
			emitter << core::yaml::Key << "iconFrame" << core::yaml::Value << node.iconFrame;
		if (node.iconColor) {
			const auto& color = *node.iconColor;
			emitter << core::yaml::Key << "iconColor" << core::yaml::Value << core::yaml::Flow << core::yaml::BeginSeq
					<< color.x() << color.y() << color.z() << color.w() << core::yaml::EndSeq;
		}
		emitter << core::yaml::EndMap;
	}
	emitter << core::yaml::EndSeq;
	emitter << core::yaml::Key << "indent" << core::yaml::Value << indent;
	emitter << core::yaml::Key << "arrowColor" << core::yaml::Value << arrowColor;
	emitter << core::yaml::Key << "onToggleCallback" << core::yaml::Value << onToggleCallback;
	emitter << core::yaml::EndMap;
}

namespace {

template<typename Node, typename Value>
void readValue(const Node& iNode, const char* iKey, Value& oValue) {
	if (const auto field = iNode[iKey]; field)
		oValue = field.template as<Value>();
}

}// namespace

void UiTree::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	nodes.clear();
	if (const auto list = node["nodes"]; list && list.isSequence()) {
		for (const auto item: list) {
			Node entry;
			readValue(item, "text", entry.text);
			readValue(item, "depth", entry.depth);
			readValue(item, "expanded", entry.expanded);
			readValue(item, "detail", entry.detail);
			readValue(item, "icon", entry.icon);
			if (const auto color = item["color"]; color && color.isSequence())
				entry.color = color.as<math::vec4>();
			readValue(item, "iconFrame", entry.iconFrame);
			if (const auto iconColor = item["iconColor"]; iconColor && iconColor.isSequence())
				entry.iconColor = iconColor.as<math::vec4>();
			nodes.push_back(std::move(entry));
		}
	}
	readValue(node, "indent", indent);
	readValue(node, "arrowColor", arrowColor);
	readValue(node, "onToggleCallback", onToggleCallback);
	rows.clear();
}

}// namespace owl::scene::component
