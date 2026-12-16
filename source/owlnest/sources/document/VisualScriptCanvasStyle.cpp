/**
 * @file VisualScriptCanvasStyle.cpp
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "VisualScriptCanvas.h"
#include "VisualScriptCanvasInternal.h"

#include <gui/IconFont.h>
#include <gui/UiLayer.h>
#include <gui/utils.h>
#include <gui/widgets/Menu.h>
#include <gui/widgets/NodeStyle.h>

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wreserved-identifier")
#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_stdlib.h>
OWL_DIAG_POP

#include <algorithm>
#include <array>
#include <cctype>
#include <cfloat>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <format>
#include <iterator>
#include <limits>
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

namespace owl::nest {

using vscdetail::fieldWidth;
using vscdetail::g_bodyBottom;
using vscdetail::g_bodyTop;
using vscdetail::g_columnGap;
using vscdetail::g_fieldGap;
using vscdetail::g_glyphWidth;
using vscdetail::g_headerHeight;
using vscdetail::g_minWidth;
using vscdetail::g_padding;
using vscdetail::g_pinRadius;
using vscdetail::g_pinSpace;
using vscdetail::g_rerouteSize;
using vscdetail::g_rowHeight;
using vscdetail::humanize;
using vscdetail::isDefaultExec;
using vscdetail::rgb;
using vscdetail::scaled;
using vscdetail::valueOf;

auto getCategoryGlyph(const std::string_view iCategory) -> const char* {
	static const std::unordered_map<std::string_view, const char*> categories{
			{"transform", gui::icon::move3d},   {"physics", gui::icon::atom},       {"input", gui::icon::keyboard},
			{"sound", gui::icon::volume2},      {"scene", gui::icon::clapperboard}, {"time", gui::icon::timer},
			{"log", gui::icon::scrollText},     {"entity", gui::icon::box},         {"ui", gui::icon::layoutDashboard},
			{"gamestate", gui::icon::flag},     {"save", gui::icon::save},          {"settings", gui::icon::settings},
			{"trigger", gui::icon::scan},       {"door", gui::icon::doorOpen},      {"pushwall", gui::icon::brickWall},
			{"isometric", gui::icon::grid3x3},  {"path", gui::icon::route},         {"engine", gui::icon::settings2},
			{"locale", gui::icon::languages},   {"walk", gui::icon::footprints},    {"nav", gui::icon::navigation},
			{"animator", gui::icon::film},      {"socket", gui::icon::plug},        {"spline", gui::icon::spline},
			{"datatable", gui::icon::table},    {"math", gui::icon::calculator},    {"table", gui::icon::list},
			{"Math", gui::icon::calculator},    {"Compare", gui::icon::equal},      {"Logic", gui::icon::binary},
			{"Text", gui::icon::type},          {"Vector", gui::icon::axis3d},      {"Color", gui::icon::palette},
			{"Variables", gui::icon::variable}, {"Events", gui::icon::zap},         {"Table", gui::icon::list},
			{"Flow", gui::icon::workflow},      {"Constant", gui::icon::braces},    {"Matrix", gui::icon::grid3x3},
			{"Functions", gui::icon::component}};
	const auto it = categories.find(iCategory);
	return it == categories.end() ? gui::icon::squareFunction : it->second;
}

auto getNodeGlyph(const vs::NodeType& iType) -> const char* {
	static const std::unordered_map<std::string_view, const char*> nodes{
			{"event.on_create", gui::icon::sparkles},
			{"event.on_update", gui::icon::refreshCw},
			{"event.on_tick", gui::icon::timer},
			{"event.on_destroy", gui::icon::trash2},
			{"event.on_collision", gui::icon::boxes},
			{"event.on_collision_exit", gui::icon::boxes},
			{"event.on_trigger_enter", gui::icon::logIn},
			{"event.on_trigger_exit", gui::icon::logOut},
			{"event.on_triggered", gui::icon::scan},
			{"event.on_interact", gui::icon::hand},
			{"event.on_timer", gui::icon::alarmClock},
			{"event.custom", gui::icon::radio},
			{"flow.reroute", gui::icon::circleDot},
			{"flow.for_each", gui::icon::repeat2},
			{"var.set", gui::icon::pencil},
			{"value.self", gui::icon::userRound},
			{"value.nil", gui::icon::ban},
			{"math.add", gui::icon::plus},
			{"math.subtract", gui::icon::minus},
			{"math.multiply", gui::icon::x},
			{"math.divide", gui::icon::divide},
			{"math.modulo", gui::icon::percent},
			{"math.negate", gui::icon::circleMinus},
			{"math.abs", gui::icon::moveHorizontal},
			{"math.power", gui::icon::superscript},
			{"math.square", gui::icon::superscript},
			{"math.sqrt", gui::icon::radical},
			{"math.exp", gui::icon::trendingUp},
			{"math.log", gui::icon::trendingDown},
			{"math.log10", gui::icon::trendingDown},
			{"math.log_base", gui::icon::trendingDown},
			{"math.sin", gui::icon::triangleRight},
			{"math.cos", gui::icon::triangleRight},
			{"math.tan", gui::icon::triangleRight},
			{"math.asin", gui::icon::triangleRight},
			{"math.acos", gui::icon::triangleRight},
			{"math.atan", gui::icon::triangleRight},
			{"math.atan2", gui::icon::triangleRight},
			{"math.deg", gui::icon::compass},
			{"math.rad", gui::icon::compass},
			{"math.degrees", gui::icon::compass},
			{"math.radians", gui::icon::compass},
			{"math.pi", gui::icon::pi},
			{"math.random", gui::icon::dices},
			{"math.random_integer", gui::icon::dices},
			{"math.floor", gui::icon::arrowDownToLine},
			{"math.ceil", gui::icon::arrowUpToLine},
			{"math.round", gui::icon::circle},
			{"math.fraction", gui::icon::percent},
			{"math.sign", gui::icon::diff},
			{"math.min", gui::icon::chevronDown},
			{"math.max", gui::icon::chevronUp},
			{"math.clamp", gui::icon::chevronsDownUp},
			{"math.lerp", gui::icon::moveHorizontal},
			{"math.distance", gui::icon::ruler},
			{"math.vector2_add", gui::icon::plus},
			{"math.vector3_add", gui::icon::plus},
			{"math.vector2_subtract", gui::icon::minus},
			{"math.vector3_subtract", gui::icon::minus},
			{"math.vector2_scale", gui::icon::scaling},
			{"math.vector3_scale", gui::icon::scaling},
			{"math.vector2_dot", gui::icon::dot},
			{"math.vector3_dot", gui::icon::dot},
			{"math.vector2_length", gui::icon::ruler},
			{"math.vector3_length", gui::icon::ruler},
			{"math.vector2_normalize", gui::icon::arrowUpRight},
			{"math.vector3_normalize", gui::icon::arrowUpRight},
			{"math.vector3_cross", gui::icon::x},
			{"compare.equal", gui::icon::equal},
			{"compare.not_equal", gui::icon::equalNot},
			{"compare.greater", gui::icon::chevronRight},
			{"compare.greater_equal", gui::icon::chevronRight},
			{"compare.less", gui::icon::chevronLeft},
			{"compare.less_equal", gui::icon::chevronLeft},
			{"logic.and", gui::icon::ampersand},
			{"logic.or", gui::icon::gitMerge},
			{"logic.not", gui::icon::ban},
			{"logic.select", gui::icon::listFilter},
			{"logic.default", gui::icon::shield},
			{"logic.is_set", gui::icon::circleCheck},
			{"text.concat", gui::icon::link2},
			{"text.join", gui::icon::combine},
			{"text.format", gui::icon::textCursorInput},
			{"text.length", gui::icon::ruler},
			{"text.split", gui::icon::scissors},
			{"text.to_number", gui::icon::hash},
			{"text.to_text", gui::icon::type},
			{"text.contains", gui::icon::search},
			{"text.substring", gui::icon::textSelect},
			{"text.upper", gui::icon::caseUpper},
			{"text.lower", gui::icon::caseLower},
			{"table.get", gui::icon::keyRound},
			{"table.has_key", gui::icon::key},
			{"table.set", gui::icon::pencil},
			{"table.get_item", gui::icon::brackets},
			{"table.length", gui::icon::ruler},
			{"table.contains", gui::icon::search},
			{"table.make_list", gui::icon::listPlus},
			{"table.break_list", gui::icon::listTree},
			{"table.append", gui::icon::listPlus},
			{"table.remove", gui::icon::listX},
			{"matrix.multiply", gui::icon::x},
			{"matrix.transpose", gui::icon::flipVertical2},
			{"matrix.inverse", gui::icon::flipHorizontal2},
			{"matrix.transform_point", gui::icon::locate},
			{"matrix.transform_direction", gui::icon::navigation},
			{"matrix.from_transform", gui::icon::move3d}};
	if (const auto it = nodes.find(iType.id); it != nodes.end())
		return it->second;
	switch (iType.kind) {
		case vs::NodeKind::Branch:
			return gui::icon::gitBranch;
		case vs::NodeKind::Sequence:
			return gui::icon::listOrdered;
		case vs::NodeKind::ForLoop:
		case vs::NodeKind::ForEach:
			return gui::icon::repeat;
		case vs::NodeKind::FunctionEntry:
			return gui::icon::logOut;
		case vs::NodeKind::FunctionReturn:
			return gui::icon::undo2;
		case vs::NodeKind::FunctionCall:
			return gui::icon::component;
		case vs::NodeKind::CustomCall:
		case vs::NodeKind::LuaCall:
			return gui::icon::code;
		case vs::NodeKind::Event:
		case vs::NodeKind::CustomEvent:
		case vs::NodeKind::Call:
		case vs::NodeKind::Operator:
		case vs::NodeKind::Statement:
		case vs::NodeKind::GetVariable:
		case vs::NodeKind::SetVariable:
			break;
	}
	// A constant shows the glyph of the type it gives.
	if (iType.category == "Constant" && !iType.outputs.empty())
		return getPinGlyph(iType.outputs.front().type);
	return getCategoryGlyph(iType.category);
}

auto getPinGlyph(const vs::PinType iType) -> const char* {
	switch (iType) {
		case vs::PinType::Exec:
			return gui::icon::play;
		case vs::PinType::Boolean:
			return gui::icon::toggleLeft;
		case vs::PinType::Integer:
			return gui::icon::hash;
		case vs::PinType::Number:
			return gui::icon::sigma;
		case vs::PinType::String:
			return gui::icon::type;
		case vs::PinType::Entity:
			return gui::icon::box;
		case vs::PinType::Vector2:
			return gui::icon::move;
		case vs::PinType::Vector3:
			return gui::icon::axis3d;
		case vs::PinType::Color:
			return gui::icon::palette;
		case vs::PinType::Table:
			return gui::icon::braces;
		case vs::PinType::Transform:
			return gui::icon::move3d;
		case vs::PinType::Matrix:
			return gui::icon::grid3x3;
		case vs::PinType::Any:
			break;
	}
	return gui::icon::circle;
}

auto getPinTypeIcon(const vs::PinType iType) -> const char* {
	switch (iType) {
		case vs::PinType::Boolean:
			return "vs_type_bool";
		case vs::PinType::Integer:
			return "vs_type_int";
		case vs::PinType::Number:
			return "vs_type_float";
		case vs::PinType::String:
			return "vs_type_string";
		case vs::PinType::Entity:
			return "vs_type_entity";
		case vs::PinType::Vector2:
			return "vs_type_vec2";
		case vs::PinType::Vector3:
			return "vs_type_vec3";
		case vs::PinType::Color:
			return "vs_type_color";
		case vs::PinType::Exec:
		case vs::PinType::Table:
		case vs::PinType::Transform:
		case vs::PinType::Matrix:
		case vs::PinType::Any:
			break;
	}
	return "vs_node_constant";
}

auto getNodeIcon(const vs::NodeType& iType) -> const char* {
	switch (iType.kind) {
		case vs::NodeKind::Event:
		case vs::NodeKind::CustomEvent:
			return "vs_node_event";
		case vs::NodeKind::Branch:
		case vs::NodeKind::Sequence:
		case vs::NodeKind::ForLoop:
		case vs::NodeKind::ForEach:
			return "vs_node_flow";
		case vs::NodeKind::GetVariable:
		case vs::NodeKind::SetVariable:
			return "vs_node_variable";
		case vs::NodeKind::Call:
		case vs::NodeKind::FunctionCall:
		case vs::NodeKind::CustomCall:
		case vs::NodeKind::LuaCall:
			return "vs_node_call";
		case vs::NodeKind::FunctionEntry:
		case vs::NodeKind::FunctionReturn:
			return "vs_node_flow";
		case vs::NodeKind::Operator:
		case vs::NodeKind::Statement:
			break;
	}
	return iType.category == "Constant" ? "vs_node_constant" : "vs_node_math";
}

auto getPinColor(const vs::PinType iType) -> math::vec4 {
	switch (iType) {
		case vs::PinType::Exec:
			return rgb(0.95f, 0.95f, 0.95f);
		case vs::PinType::Boolean:
			return rgb(0.85f, 0.2f, 0.2f);
		case vs::PinType::Integer:
			return rgb(0.12f, 0.87f, 0.62f);
		case vs::PinType::Number:
			return rgb(0.62f, 0.93f, 0.25f);
		case vs::PinType::String:
			return rgb(0.98f, 0.27f, 0.74f);
		case vs::PinType::Entity:
			return rgb(0.2f, 0.65f, 1.f);
		case vs::PinType::Vector2:
			return rgb(0.95f, 0.6f, 0.25f);
		case vs::PinType::Vector3:
			return rgb(0.99f, 0.78f, 0.15f);
		case vs::PinType::Color:
			return rgb(0.35f, 0.45f, 1.f);
		case vs::PinType::Table:
			return rgb(0.62f, 0.48f, 0.9f);
		case vs::PinType::Transform:
			return rgb(0.96f, 0.45f, 0.2f);
		case vs::PinType::Matrix:
			return rgb(0.3f, 0.78f, 0.85f);
		case vs::PinType::Any:
			break;
	}
	return rgb(0.62f, 0.64f, 0.68f);
}

auto getPinTypeName(const vs::PinType iType) -> std::string_view {
	switch (iType) {
		case vs::PinType::Exec:
			return "execution";
		case vs::PinType::Boolean:
			return "boolean";
		case vs::PinType::Integer:
			return "integer";
		case vs::PinType::Number:
			return "number";
		case vs::PinType::String:
			return "string";
		case vs::PinType::Table:
			return "table";
		case vs::PinType::Entity:
			return "entity";
		case vs::PinType::Vector2:
			return "vector 2";
		case vs::PinType::Vector3:
			return "vector 3";
		case vs::PinType::Color:
			return "color";
		case vs::PinType::Transform:
			return "transform";
		case vs::PinType::Matrix:
			return "matrix";
		case vs::PinType::Any:
			break;
	}
	return "any";
}

auto getNodeColor(const vs::VisualScript& iScript, const vs::GraphNode& iNode, const vs::NodeType& iType)
		-> math::vec4 {
	switch (iType.kind) {
		case vs::NodeKind::Event:
		case vs::NodeKind::CustomEvent:
			return rgb(0.74f, 0.13f, 0.13f);
		case vs::NodeKind::Call:
			return iType.pure ? rgb(0.17f, 0.45f, 0.26f) : rgb(0.15f, 0.33f, 0.6f);
		case vs::NodeKind::GetVariable:
		case vs::NodeKind::SetVariable:
			{
				const auto pins = vs::getNodePins(iScript, iNode);
				const auto value = std::ranges::find_if(
						pins.outputs, [](const vs::PinSpec& iPin) -> bool { return iPin.type != vs::PinType::Exec; });
				return scaled(getPinColor(value == pins.outputs.end() ? vs::PinType::Any : value->type), 0.5f);
			}
		case vs::NodeKind::Operator:
		case vs::NodeKind::Statement:
			if (iType.category == "Constant" && !iType.outputs.empty())
				return scaled(getPinColor(iType.outputs.front().type), 0.5f);
			return rgb(0.16f, 0.42f, 0.4f);
		case vs::NodeKind::FunctionEntry:
		case vs::NodeKind::FunctionReturn:
		case vs::NodeKind::FunctionCall:
			return rgb(0.42f, 0.24f, 0.62f);
		case vs::NodeKind::CustomCall:
		case vs::NodeKind::LuaCall:
			return iType.pure ? rgb(0.45f, 0.4f, 0.15f) : rgb(0.55f, 0.33f, 0.12f);
		case vs::NodeKind::Branch:
		case vs::NodeKind::Sequence:
		case vs::NodeKind::ForLoop:
		case vs::NodeKind::ForEach:
			break;
	}
	return rgb(0.3f, 0.31f, 0.35f);
}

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
