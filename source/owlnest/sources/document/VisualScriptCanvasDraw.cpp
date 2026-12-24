/**
 * @file VisualScriptCanvasDraw.cpp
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
#include <cstdint>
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

using vscdetail::editField;
using vscdetail::g_fieldZoom;
using vscdetail::g_glyphWidth;
using vscdetail::g_padding;
using vscdetail::idText;
using vscdetail::isCompactNode;
using vscdetail::lighter;
using vscdetail::rgb;
using vscdetail::scaled;
using vscdetail::toU32;
using vscdetail::valueOf;

namespace {

auto toIm(const math::vec2f& iPoint) -> ImVec2 { return {iPoint.x(), iPoint.y()}; }

}// namespace

auto VisualScriptCanvas::drawNode(const gui::widgets::NodeDrawState& iState) const -> bool {
	const auto found = m_nodes.find(static_cast<uint64_t>(iState.id));
	if (found == m_nodes.end())
		return false;
	const auto& info = found->second;
	if (info.type != nullptr && isCompactNode(*info.node)) {
		drawCompactNode(info, iState);
		return true;
	}
	auto* draw = ImGui::GetWindowDrawList();
	const float zoom = iState.zoom;
	ImFont* font = ImGui::GetFont();
	const float fontSize = ImGui::GetFontSize() * zoom;
	const auto& node = *info.node;
	const ImVec2 min = toIm(iState.min);
	const ImVec2 max = toIm(iState.max);
	gui::UiLayer::pushTextStyle(gui::TextStyle::Strong);
	ImFont* strong = ImGui::GetFont();
	gui::UiLayer::popTextStyle();
	const auto& theme = gui::UiLayer::getTheme();
	const float header = info.layout.headerHeight * zoom;
	const bool faulty = !info.error.empty() || info.type == nullptr;
	const bool event = info.type != nullptr &&
					   (info.type->kind == vs::NodeKind::Event || info.type->kind == vs::NodeKind::CustomEvent);
	if (event) {
		const auto color = getNodeColor(*mp_script, node, *info.type);
		const float halo = 5.f * zoom;
		draw->AddRectFilled({min.x - halo, min.y - halo}, {max.x + halo, max.y + halo}, toU32(color, 0.28f),
							13.f * zoom);
	}
	gui::widgets::drawNodeFrame(
			draw, iState.min, iState.max,
			{.header = info.type == nullptr ? rgb(0.4f, 0.1f, 0.1f) : getNodeColor(*mp_script, node, *info.type),
			 .headerHeight = info.layout.headerHeight,
			 .selected = iState.selected,
			 .hovered = iState.hovered,
			 .faulty = faulty},
			zoom);
	if (event)
		draw->AddRect(min, max, toU32(lighter(getNodeColor(*mp_script, node, *info.type), 0.25f)), 8.f * zoom, 0,
					  2.5f * zoom);
	if (m_debug.stopped == node.id) {
		const float grow = 4.f * zoom;
		draw->AddRect({min.x - grow, min.y - grow}, {max.x + grow, max.y + grow}, IM_COL32(240, 190, 70, 255),
					  10.f * zoom, 0, 3.f * zoom);
	}
	if (m_debug.breakpoints.contains(node.id)) {
		const float radius = 6.f * zoom;
		const ImVec2 center{min.x + radius * 0.4f, min.y + radius * 0.4f};
		draw->AddCircleFilled(center, radius, IM_COL32(229, 72, 77, 255));
		draw->AddCircle(center, radius, IM_COL32(255, 255, 255, 200), 0, 1.5f * zoom);
	}
	if (zoom <= 0.3f)
		return true;
	const auto title = info.type == nullptr ? std::format("Unknown {}", node.type) : getNodeTitle(node, *info.type);
	const auto subtitle = info.type == nullptr ? std::string{} : getNodeSubtitle(*info.type);
	const float textX = min.x + g_padding * zoom;
	const float titleY = min.y + (subtitle.empty() ? (header - fontSize) * 0.5f : 5.f * zoom);
	const char* glyph = info.type == nullptr ? gui::icon::triangleAlert : getNodeGlyph(*info.type);
	draw->AddText(font, fontSize, {textX, titleY}, IM_COL32(255, 255, 255, 230), glyph);
	draw->AddText(strong, fontSize, {textX + g_glyphWidth * zoom, titleY}, IM_COL32(255, 255, 255, 255), title.c_str());
	if (!subtitle.empty())
		draw->AddText(font, fontSize * 0.8f, {textX + g_glyphWidth * zoom, titleY + fontSize},
					  IM_COL32(255, 255, 255, 150), subtitle.c_str());
	if (faulty)
		draw->AddText(font, fontSize, {max.x - (g_padding + 14.f) * zoom, titleY}, toU32(theme.error),
					  gui::icon::triangleAlert);
	return true;
}

void VisualScriptCanvas::drawCompactNode(const NodeInfo& iInfo, const gui::widgets::NodeDrawState& iState) const {
	auto* draw = ImGui::GetWindowDrawList();
	const float zoom = iState.zoom;
	const auto& node = *iInfo.node;
	const auto& theme = gui::UiLayer::getTheme();
	const ImVec2 min = toIm(iState.min);
	const ImVec2 max = toIm(iState.max);
	const auto& outputs = iInfo.pins.outputs;
	const auto color = getPinColor(outputs.empty() ? vs::PinType::Any : outputs.front().type);
	const float rounding = (max.y - min.y) * 0.5f;
	const ImU32 border = iState.selected ? toU32(theme.accent)
										 : toU32(iState.hovered ? lighter(color, 0.3f) : color,
												 node.type == "var.get" ? 0.9f : 0.6f);
	if (node.type == vs::g_RerouteNode) {
		draw->AddRectFilled(min, max, IM_COL32(20, 22, 26, 200), rounding);
		draw->AddRect(min, max, border, rounding, 0, (iState.selected ? 2.f : 1.2f) * zoom);
		return;
	}
	const float shadow = 3.f * zoom;
	draw->AddRectFilled({min.x + shadow, min.y + shadow}, {max.x + shadow, max.y + shadow}, IM_COL32(0, 0, 0, 70),
						rounding);
	draw->AddRectFilled(min, max, toU32(scaled(color, 0.42f), 0.95f), rounding);
	draw->AddRect(min, max, border, rounding, 0, (iState.selected ? 2.5f : 1.5f) * zoom);
	if (!iInfo.error.empty())
		draw->AddRect(min, max, toU32(theme.error), rounding, 0, 2.f * zoom);
	if (zoom <= 0.3f)
		return;
	gui::UiLayer::pushTextStyle(gui::TextStyle::Strong);
	ImFont* strong = ImGui::GetFont();
	gui::UiLayer::popTextStyle();
	const float fontSize = ImGui::GetFontSize() * zoom;
	const auto name = valueOf(node, "variable");
	draw->AddText(strong, fontSize, {min.x + g_padding * zoom, (min.y + max.y - fontSize) * 0.5f},
				  IM_COL32(255, 255, 255, 255), name.c_str());
}

void VisualScriptCanvas::drawField(const core::UUID iNode, const core::UUID iPin, const math::vec2f& iLeft,
								   const float iWidth, const float iZoom) {
	const auto info = m_nodes.find(static_cast<uint64_t>(iNode));
	const auto ref = m_pins.find(static_cast<uint64_t>(iPin));
	if (info == m_nodes.end() || ref == m_pins.end())
		return;
	const auto& inputs = info->second.pins.inputs;
	const auto spec = std::ranges::find(inputs, ref->second.pin, &vs::PinSpec::name);
	if (spec == inputs.end())
		return;
	const auto& node = *info->second.node;
	const auto value = valueOf(node, spec->name);
	const float fontSize = ImGui::GetFontSize() * iZoom;
	if (iZoom < g_fieldZoom) {
		if (iZoom > vscdetail::g_labelZoom && !value.empty())
			ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(), fontSize, {iLeft.x(), iLeft.y() - fontSize * 0.5f},
												IM_COL32(170, 175, 182, 255), value.c_str());
		return;
	}
	ImGui::PushID(std::format("{}:{}", static_cast<uint64_t>(node.id), spec->name).c_str());
	ImGui::PushFont(nullptr, ImGui::GetFontSize() * iZoom);
	ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {4.f * iZoom, 1.f * iZoom});
	ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 3.f * iZoom);
	ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(10, 11, 13, 230));
	ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, IM_COL32(40, 43, 50, 255));
	ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(230, 232, 236, 255));
	ImGui::PushStyleColor(ImGuiCol_TextDisabled, IM_COL32(120, 125, 132, 255));
	const float frameHeight = ImGui::GetFrameHeight();
	ImGui::SetCursorScreenPos({iLeft.x(), iLeft.y() - frameHeight * 0.5f});
	ImGui::SetNextItemWidth(iWidth);
	const auto edited = editField(*spec, value);
	ImGui::PopStyleColor(4);
	ImGui::PopStyleVar(2);
	ImGui::PopFont();
	ImGui::PopID();
	if (!edited.has_value())
		return;
	setCommand("vs.set_value", {{"node", idText(node.id)}, {"key", spec->name}, {"value", *edited}, {"merge", true}});
}

void VisualScriptCanvas::drawLinkValue(const core::UUID iLink, const math::vec2f& iFrom, const math::vec2f& iTo,
									   const std::span<const math::vec2f> iWaypoints, const float iZoom) const {
	if (m_debug.values.empty())
		return;
	const auto ends = m_links.find(static_cast<uint64_t>(iLink));
	if (ends == m_links.end() || ends->second.exec)
		return;
	const auto value = m_debug.values.find(vs::getProbeKey(ends->second.fromNode, ends->second.fromPin));
	if (value == m_debug.values.end())
		return;
	const auto* link = m_canvas.findLink(iLink);
	const auto from = link == nullptr ? m_pins.end() : m_pins.find(static_cast<uint64_t>(link->fromPin));
	const auto type = from == m_pins.end() ? vs::PinType::Any : from->second.type;
	const auto segments = gui::widgets::getNodeLinkSegments(iFrom, iTo, iWaypoints, iZoom);
	const auto& middle = segments[segments.size() / 2];
	const auto entries = m_debug.entries.find(value->first);
	drawWireValue(middle[0], middle[3], value->second, type,
				  entries == m_debug.entries.end()
						  ? std::span<const std::pair<std::string, std::string>>{}
						  : std::span<const std::pair<std::string, std::string>>{entries->second},
				  iZoom);
}

void VisualScriptCanvas::drawWireValue(const math::vec2f& iFrom, const math::vec2f& iTo, const std::string& iValue,
									   const vs::PinType iType,
									   const std::span<const std::pair<std::string, std::string>> iEntries,
									   const float iZoom) const {
	if (iZoom < 0.4f)
		return;
	auto* draw = ImGui::GetWindowDrawList();
	const auto curve = gui::widgets::getNodeLinkCurve(iFrom, iTo, iZoom);
	const ImVec2 middle{(curve[0].x() + 3.f * curve[1].x() + 3.f * curve[2].x() + curve[3].x()) / 8.f,
						(curve[0].y() + 3.f * curve[1].y() + 3.f * curve[2].y() + curve[3].y()) / 8.f};
	const std::string text = iValue.size() > 18 ? iValue.substr(0, 17) + "…" : iValue;
	const float fontSize = ImGui::GetFontSize() * std::min(iZoom, 1.2f) * 0.85f;
	const ImVec2 size = ImGui::GetFont()->CalcTextSizeA(fontSize, FLT_MAX, 0.f, text.c_str());
	const ImVec2 pad{5.f * iZoom, 2.f * iZoom};
	const ImVec2 min{middle.x - size.x * 0.5f - pad.x, middle.y - size.y * 0.5f - pad.y};
	const ImVec2 max{middle.x + size.x * 0.5f + pad.x, middle.y + size.y * 0.5f + pad.y};
	draw->AddRectFilled(min, max, IM_COL32(24, 26, 31, 230), size.y);
	draw->AddRect(min, max, IM_COL32(240, 190, 70, 200), size.y, 0, 1.f);
	draw->AddText(ImGui::GetFont(), fontSize, {min.x + pad.x, min.y + pad.y}, IM_COL32(240, 220, 160, 255),
				  text.c_str());
	if (iEntries.empty() || m_canvas.isInteracting() || !ImGui::IsWindowHovered() ||
		!ImGui::IsMouseHoveringRect(min, max))
		return;
	ImGui::BeginTooltip();
	const bool grid = iType == vs::PinType::Matrix && iEntries.size() == 16;
	if (ImGui::BeginTable("##wireEntries", grid ? 4 : 2, ImGuiTableFlags_Borders | ImGuiTableFlags_SizingFixedFit)) {
		for (const auto& [key, entry]: iEntries) {
			if (grid) {
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(entry.c_str());
				continue;
			}
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			ImGui::TextDisabled("%s", key.c_str());
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(entry.c_str());
		}
		ImGui::EndTable();
	}
	ImGui::EndTooltip();
}

void VisualScriptCanvas::showNodeTooltip(const core::UUID iNode, const bool iOverHeader) const {
	const auto found = m_nodes.find(static_cast<uint64_t>(iNode));
	if (!iOverHeader || found == m_nodes.end() || found->second.type == nullptr ||
		found->second.layout.headerHeight <= 0.f)
		return;
	const auto& info = found->second;
	if (!ImGui::BeginTooltip())
		return;
	ImGui::TextUnformatted(info.type->title.c_str());
	ImGui::PushTextWrapPos(ImGui::GetFontSize() * 24.f);
	ImGui::TextDisabled("%s", info.type->description.c_str());
	if (!info.error.empty())
		ImGui::TextColored(gui::vec(gui::UiLayer::getTheme().error), "%s", info.error.c_str());
	ImGui::PopTextWrapPos();
	ImGui::EndTooltip();
}

void VisualScriptCanvas::extendLinkMenu(const core::UUID iLink, const math::vec2f& iPoint) {
	const auto index = findLinkIndex(iLink);
	const auto ends = m_links.find(static_cast<uint64_t>(iLink));
	if (!index.has_value() || ends == m_links.end())
		return;
	if (!ends->second.exec) {
		if (gui::widgets::menuItem({.glyph = gui::icon::circleDot, .label = "Add Reroute Node"}))
			insertReroute(*index, iPoint);
		return;
	}
	ImGui::SeparatorText("Colour");
	const auto& current = mp_script->links[*index].color;
	if (const auto chosen = gui::widgets::linkColorSwatches(current); chosen.has_value() && *chosen != current) {
		const auto& link = mp_script->links[*index];
		setCommand("vs.set_link", {{"from_node", idText(link.fromNode)},
								   {"from_pin", link.fromPin},
								   {"to_node", idText(link.toNode)},
								   {"to_pin", link.toPin},
								   {"color", *chosen}});
		ImGui::CloseCurrentPopup();
	}
}

}// namespace owl::nest
