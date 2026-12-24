/**
 * @file VisualScriptLayout.cpp
 * @author Silmaen
 * @date 23/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "VisualScriptLayout.h"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <format>
#include <set>
#include <string>
#include <string_view>

namespace owl::nest {

namespace vs = script::visual;

namespace vslayout {

auto humanize(const std::string_view iName) -> std::string {
	std::string out;
	bool upper = true;
	for (const char c: iName) {
		if (c == '_') {
			out += ' ';
			upper = true;
			continue;
		}
		out += upper ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c;
		upper = false;
	}
	return out;
}

auto isDefaultExec(const vs::PinSpec& iPin) -> bool {
	return iPin.type == vs::PinType::Exec && (iPin.name == "Exec" || iPin.name == "Then");
}

auto fieldWidth(const vs::PinType iType) -> float {
	switch (iType) {
		case vs::PinType::Boolean:
			return 18.f;
		case vs::PinType::Integer:
		case vs::PinType::Number:
		case vs::PinType::Entity:
			return 56.f;
		case vs::PinType::String:
		case vs::PinType::Table:
			return 96.f;
		case vs::PinType::Color:
			return 36.f;
		case vs::PinType::Vector2:
			return 104.f;
		case vs::PinType::Vector3:
			return 156.f;
		case vs::PinType::Any:
			return 64.f;
		case vs::PinType::Exec:
		case vs::PinType::Transform:
		case vs::PinType::Matrix:
			break;
	}
	return 0.f;
}

}// namespace vslayout

namespace {

using vslayout::fieldWidth;
using vslayout::g_bodyBottom;
using vslayout::g_bodyTop;
using vslayout::g_columnGap;
using vslayout::g_fieldGap;
using vslayout::g_glyphWidth;
using vslayout::g_headerHeight;
using vslayout::g_minWidth;
using vslayout::g_padding;
using vslayout::g_pinRadius;
using vslayout::g_pinSpace;
using vslayout::g_rerouteSize;
using vslayout::g_rowHeight;
using vslayout::humanize;
using vslayout::isDefaultExec;

auto valueOf(const vs::GraphNode& iNode, const std::string& iKey) -> std::string {
	const auto it = iNode.values.find(iKey);
	return it == iNode.values.end() ? std::string{} : it->second;
}

}// namespace

auto getNodeTitle(const vs::GraphNode& iNode, const vs::NodeType& iType) -> std::string {
	switch (iType.kind) {
		case vs::NodeKind::GetVariable:
			return std::format("Get {}", valueOf(iNode, "variable"));
		case vs::NodeKind::SetVariable:
			return std::format("Set {}", valueOf(iNode, "variable"));
		case vs::NodeKind::CustomEvent:
		case vs::NodeKind::FunctionEntry:
		case vs::NodeKind::FunctionCall:
			return valueOf(iNode, "function");
		case vs::NodeKind::FunctionReturn:
			return iNode.values.contains("exit") ? std::format("Exit {}", valueOf(iNode, "exit")) : "Return";
		case vs::NodeKind::CustomCall:
			return humanize(valueOf(iNode, "custom"));
		case vs::NodeKind::LuaCall:
			return humanize(valueOf(iNode, "function"));
		case vs::NodeKind::Call:
			{
				const auto dot = iType.title.find('.');
				return humanize(dot == std::string::npos ? iType.title : iType.title.substr(dot + 1));
			}
		case vs::NodeKind::Event:
		case vs::NodeKind::Operator:
		case vs::NodeKind::Statement:
		case vs::NodeKind::Branch:
		case vs::NodeKind::Sequence:
		case vs::NodeKind::ForLoop:
		case vs::NodeKind::ForEach:
			break;
	}
	return iType.title;
}

auto getNodeSubtitle(const vs::NodeType& iType) -> std::string {
	switch (iType.kind) {
		case vs::NodeKind::Call:
			return iType.category;
		case vs::NodeKind::CustomEvent:
			return "Custom Event";
		case vs::NodeKind::GetVariable:
		case vs::NodeKind::SetVariable:
			return "Variable";
		case vs::NodeKind::FunctionEntry:
			return "Function Entry";
		case vs::NodeKind::FunctionCall:
			return "Function";
		case vs::NodeKind::CustomCall:
			return "Custom Node";
		case vs::NodeKind::LuaCall:
			return "Lua";
		case vs::NodeKind::FunctionReturn:
		case vs::NodeKind::Event:
		case vs::NodeKind::Operator:
		case vs::NodeKind::Statement:
		case vs::NodeKind::Branch:
		case vs::NodeKind::Sequence:
		case vs::NodeKind::ForLoop:
		case vs::NodeKind::ForEach:
			break;
	}
	return {};
}

auto layoutNode(const vs::VisualScript& iScript, const vs::GraphNode& iNode, const TextMeasure& iMeasure)
		-> VisualScriptNodeLayout {
	VisualScriptNodeLayout layout;
	const auto* type = vs::findNodeType(iNode.type);
	if (type == nullptr) {
		layout.size = {g_minWidth, g_headerHeight + g_bodyTop + g_bodyBottom};
		layout.headerHeight = g_headerHeight;
		return layout;
	}
	if (iNode.type == vs::g_RerouteNode) {
		layout.size = {g_rerouteSize[0], g_rerouteSize[1]};
		layout.inputs.push_back({g_pinRadius + 3.f, g_rerouteSize[1] * 0.5f});
		layout.outputs.push_back({g_rerouteSize[0] - g_pinRadius - 3.f, g_rerouteSize[1] * 0.5f});
		layout.fields.push_back({0.f, 0.f});
		return layout;
	}
	if (iNode.type == "var.get") {
		const float height = g_rowHeight + g_bodyTop;
		const float width = std::max(72.f, g_padding + iMeasure(valueOf(iNode, "variable")) + g_columnGap + g_pinSpace);
		layout.size = {width, height};
		layout.outputs.push_back({width - g_padding - g_pinRadius * 1.6f + 4.f, height * 0.5f});
		return layout;
	}
	const auto pins = vs::getNodePins(iScript, iNode);
	std::set<std::string> linked;
	for (const auto& link: iScript.links)
		if (link.toNode == iNode.id)
			linked.insert(link.toPin);
	float inputWidth = 0.f;
	for (const auto& pin: pins.inputs) {
		float width = pin.field ? -g_fieldGap : g_pinSpace;
		if (!isDefaultExec(pin) && !pin.field)
			width += iMeasure(pin.name);
		float field = 0.f;
		if (pin.type != vs::PinType::Exec && !linked.contains(pin.name))
			field = fieldWidth(pin.type);
		layout.fields.push_back({g_padding + width + g_fieldGap, field});
		if (field > 0.f)
			width += g_fieldGap + field;
		inputWidth = std::max(inputWidth, width);
	}
	float outputWidth = 0.f;
	for (const auto& pin: pins.outputs)
		outputWidth = std::max(outputWidth, g_pinSpace + (isDefaultExec(pin) ? 0.f : iMeasure(pin.name)));
	const auto subtitle = getNodeSubtitle(*type);
	const float titleWidth = g_glyphWidth + std::max(iMeasure(getNodeTitle(iNode, *type)), iMeasure(subtitle) * 0.8f);
	const float headerHeight = subtitle.empty() ? g_headerHeight : g_headerHeight + 10.f;
	const float body = inputWidth + outputWidth + (inputWidth > 0.f && outputWidth > 0.f ? g_columnGap : 0.f);
	const float width = std::max({g_minWidth, body + 2.f * g_padding, titleWidth + 2.f * g_padding});
	const auto rows = std::max(pins.inputs.size(), pins.outputs.size());
	layout.headerHeight = headerHeight;
	layout.size = {width, headerHeight + g_bodyTop + static_cast<float>(rows) * g_rowHeight + g_bodyBottom};
	const auto rowCenter = [&](const size_t iRow) -> float {
		return headerHeight + g_bodyTop + (static_cast<float>(iRow) + 0.5f) * g_rowHeight;
	};
	for (size_t i = 0; i < pins.inputs.size(); ++i) layout.inputs.push_back({g_padding + g_pinRadius, rowCenter(i)});
	for (size_t i = 0; i < pins.outputs.size(); ++i)
		layout.outputs.push_back({width - g_padding - g_pinRadius * 1.6f, rowCenter(i)});
	return layout;
}

}// namespace owl::nest
