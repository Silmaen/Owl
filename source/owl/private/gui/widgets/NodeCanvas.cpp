/**
 * @file NodeCanvas.cpp
 * @author Silmaen
 * @date 23/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "gui/widgets/NodeCanvas.h"

#include "gui/IconFont.h"
#include "gui/UiLayer.h"
#include "gui/utils.h"
#include "gui/widgets/CanvasView.h"
#include "gui/widgets/Menu.h"
#include "gui/widgets/NodeStyle.h"

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wreserved-identifier")
#include <imgui.h>
#include <imgui_internal.h>
OWL_DIAG_POP

#include <algorithm>
#include <array>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace owl::gui::widgets {

namespace {

constexpr float g_headerHeight = 30.f;
constexpr float g_rowHeight = 26.f;
constexpr float g_bodyTop = 6.f;
constexpr float g_bodyBottom = 8.f;
constexpr float g_padding = 12.f;
constexpr float g_pinRadius = 5.f;
constexpr float g_pinSpace = 20.f;
constexpr float g_columnGap = 28.f;
constexpr float g_minWidth = 160.f;
constexpr float g_dragThreshold = 4.f;
constexpr float g_pinLabelLodZoom = 0.6f;
constexpr float g_titleLodZoom = 0.3f;
constexpr float g_groupHeader = 28.f;
constexpr float g_groupCorner = 14.f;
constexpr float g_minGroupSize = 80.f;
constexpr float g_groupTitleZoom = 0.35f;
constexpr math::vec4 g_groupColor{0.45f, 0.55f, 0.7f, 1.f};
constexpr auto g_doubleClickInterval = std::chrono::milliseconds{300};
constexpr math::vec4 g_headerColor{0.16f, 0.33f, 0.55f, 1.f};

// Text width at the base size; a fixed width per character without an ImGui context (tests, batch layout).
auto measure(const std::string_view iText) -> float {
	if (ImGui::GetCurrentContext() == nullptr)
		return 7.f * static_cast<float>(iText.size());
	return ImGui::CalcTextSize(iText.data(), iText.data() + iText.size()).x;
}

auto headerOf(const Node& iNode) -> float { return iNode.headerHeight > 0.f ? iNode.headerHeight : g_headerHeight; }

auto rowCenter(const Node& iNode, const size_t iRow) -> float {
	return headerOf(iNode) + g_bodyTop + (static_cast<float>(iRow) + 0.5f) * g_rowHeight;
}

auto computeNodeSize(const Node& iNode) -> math::vec2f {
	if (iNode.size.x() > 0.f && iNode.size.y() > 0.f)
		return iNode.size;
	float inputs = 0.f;
	for (const auto& pin: iNode.inputs) inputs = std::max(inputs, g_pinSpace + measure(pin.label));
	float outputs = 0.f;
	for (const auto& pin: iNode.outputs) outputs = std::max(outputs, g_pinSpace + measure(pin.label));
	const float body = inputs + outputs + (inputs > 0.f && outputs > 0.f ? g_columnGap : 0.f);
	const float glyph = iNode.glyph.empty() ? 0.f : measure(iNode.glyph) + g_padding * 0.5f;
	const float width = std::max({g_minWidth, body + 2.f * g_padding, glyph + measure(iNode.title) + 2.f * g_padding});
	const auto rows = std::max(iNode.inputs.size(), iNode.outputs.size());
	return {width,
			headerOf(iNode) + g_bodyTop + static_cast<float>(rows) * g_rowHeight + g_bodyBottom + iNode.footerHeight};
}

auto toIm(const math::vec2f& iPoint) -> ImVec2 { return {iPoint.x(), iPoint.y()}; }

auto toVec(const ImVec2& iPoint) -> math::vec2f { return {iPoint.x, iPoint.y}; }

auto lighter(const math::vec4& iColor, const float iAmount) -> math::vec4 {
	return {iColor.x() + (1.f - iColor.x()) * iAmount, iColor.y() + (1.f - iColor.y()) * iAmount,
			iColor.z() + (1.f - iColor.z()) * iAmount, iColor.w()};
}

auto toU32(const math::vec4& iColor) -> ImU32 {
	return ImGui::ColorConvertFloat4ToU32({iColor.x(), iColor.y(), iColor.z(), iColor.w()});
}

}// namespace

auto shouldDrawPinLabels(const float iZoomFactor) -> bool { return iZoomFactor > g_pinLabelLodZoom; }

auto shouldDrawNodeTitles(const float iZoomFactor) -> bool { return iZoomFactor > g_titleLodZoom; }

struct NodeCanvas::Impl final {
	enum struct Gesture : uint8_t { None, Pan, Select, Move, Link, Waypoint, Resize };

	struct WaypointRef {
		size_t link{0};
		size_t index{0};
	};

	struct PinView {
		math::vec2f position;
		math::vec4 color;
		bool output{false};
		bool exec{false};
		size_t node{0};
	};

	explicit Impl(NodeCanvas& ioOwner) : m_owner{ioOwner} {}

	NodeCanvas& m_owner;
	std::vector<core::UUID> m_selection;
	CanvasView m_view;
	bool m_enabled{true};
	bool m_fitPending{false};
	Gesture m_gesture{Gesture::None};
	std::array<float, 2> m_gestureStart{0.f, 0.f};
	std::array<float, 2> m_lastMouse{0.f, 0.f};
	std::optional<core::UUID> m_pressedNode;
	bool m_moved{false};
	core::UUID m_linkStart{0};
	core::UUID m_lastClickedNode{0};
	std::chrono::steady_clock::time_point m_lastClickTime;
	ImVec2 m_origin{0.f, 0.f};
	ImVec2 m_size{0.f, 0.f};
	std::function<bool(core::UUID, core::UUID)> m_linkValidator{[](auto, auto) -> bool { return true; }};
	std::function<void(core::UUID, core::UUID, core::UUID)> m_onLinkCreated;
	std::function<void(core::UUID)> m_onLinkDeleted;
	std::function<void(core::UUID, const std::vector<math::vec2f>&)> m_onLinkWaypointsChanged;
	std::function<void(core::UUID, const std::string&)> m_onLinkColorChanged;
	bool m_linkColors{false};
	// Link of the open link menu and the canvas point it was opened at.
	core::UUID m_menuLink{0};
	std::array<float, 2> m_menuPoint{0.f, 0.f};
	bool m_openLinkMenu{false};
	bool m_snap{false};
	// Node under the press of a move and its position then: with the snap, it lands on the grid and the others follow.
	core::UUID m_anchorNode{0};
	math::vec2f m_anchorStart{0.f, 0.f};
	// Group moved by its header or resized by its corner during the gesture, and its size at the press.
	core::UUID m_gestureGroup{0};
	math::vec2f m_groupSizeBefore{0.f, 0.f};
	std::optional<core::UUID> m_focus;
	NodeCanvasStyle m_style;
	std::function<void(math::vec2f, std::optional<core::UUID>)> m_onMoveFinished;
	std::function<void(core::UUID, math::vec2f)> m_onGroupResized;
	std::function<void(core::UUID)> m_onGroupContextMenu;
	std::function<void(core::UUID)> m_onLinkDropped;
	std::function<void(core::UUID)> m_onPinLinksBroken;
	std::function<bool(const NodeDrawState&)> m_nodeRenderer;
	std::function<void(core::UUID, core::UUID, math::vec2f, float, float)> m_fieldRenderer;
	std::function<void(core::UUID, math::vec2f, math::vec2f, std::span<const math::vec2f>, float)> m_linkOverlay;
	std::function<void(core::UUID, bool)> m_tooltipRenderer;
	std::function<void(core::UUID, math::vec2f)> m_linkMenuExtension;
	core::UUID m_draggedLink{0};
	size_t m_draggedWaypoint{0};
	std::vector<math::vec2f> m_waypointsBefore;
	std::vector<std::pair<core::UUID, std::vector<math::vec2f>>> m_movedLinks;
	std::function<void(core::UUID, math::vec2f)> m_onNodeMoved;
	std::function<void(core::UUID)> m_onNodeSelected;
	std::function<void(core::UUID)> m_onNodeDoubleClicked;
	std::function<void(std::optional<core::UUID>)> m_onContextMenu;
	std::function<void(core::UUID, math::vec2f, math::vec2f, float)> m_footerRenderer;
	// Per frame.
	std::unordered_map<uint64_t, PinView> m_pins;
	std::unordered_map<uint64_t, std::optional<math::vec4>> m_linkedPins;
	std::vector<std::pair<ImVec2, ImVec2>> m_rects;
	core::UUID m_hoveredPin{0};
	std::optional<size_t> m_hoveredNode;
	std::optional<size_t> m_hoveredLink;
	std::optional<WaypointRef> m_hoveredWaypoint;
	std::optional<size_t> m_hoveredGroup;
	bool m_hoveredGroupCorner{false};
	bool m_hovered{false};
	bool m_usedDelete{false};

	[[nodiscard]] auto toCanvas(const ImVec2& iScreen) const -> std::array<float, 2> {
		return m_view.toCanvas({m_origin.x, m_origin.y}, {iScreen.x, iScreen.y});
	}

	[[nodiscard]] auto toScreen(const math::vec2f& iCanvas) const -> ImVec2 {
		const auto screen = m_view.toScreen({m_origin.x, m_origin.y}, {iCanvas.x(), iCanvas.y()});
		return {screen[0], screen[1]};
	}

	[[nodiscard]] auto toScreenPoints(const std::vector<math::vec2f>& iCanvas) const -> std::vector<math::vec2f> {
		std::vector<math::vec2f> points;
		points.reserve(iCanvas.size());
		for (const auto& point: iCanvas) points.push_back(toVec(toScreen(point)));
		return points;
	}

	[[nodiscard]] auto isInnerLink(const Link& iLink) const -> bool {
		const auto* from = m_owner.findNodeByPin(iLink.fromPin);
		const auto* to = m_owner.findNodeByPin(iLink.toPin);
		return from != nullptr && to != nullptr && isSelected(from->id) && isSelected(to->id);
	}

	[[nodiscard]] auto findNodeIndex(const core::UUID iId) const -> std::optional<size_t> {
		for (size_t i = 0; i < m_owner.m_nodes.size(); ++i)
			if (m_owner.m_nodes[i].id == iId)
				return i;
		return std::nullopt;
	}

	[[nodiscard]] auto isSelected(const core::UUID iId) const -> bool {
		return std::ranges::find(m_selection, iId) != m_selection.end();
	}

	void applyViewRequests() {
		if (m_size.x < 1.f || m_size.y < 1.f)
			return;
		if (m_focus.has_value()) {
			if (const auto* node = m_owner.findNode(*m_focus); node != nullptr) {
				const auto size = computeNodeSize(*node);
				m_view.centerOn({node->position.x(), node->position.y(), node->position.x() + size.x(),
								 node->position.y() + size.y()},
								{m_size.x, m_size.y});
			}
			m_focus.reset();
		}
		if (m_fitPending)
			fitToContent();
	}

	void fitToContent() {
		m_fitPending = false;
		if (m_owner.m_nodes.empty())
			return;
		std::array bounds{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(),
						  std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest()};
		for (const auto& node: m_owner.m_nodes) {
			const auto size = computeNodeSize(node);
			bounds = {std::min(bounds[0], node.position.x()), std::min(bounds[1], node.position.y()),
					  std::max(bounds[2], node.position.x() + size.x()),
					  std::max(bounds[3], node.position.y() + size.y())};
		}
		m_view.fitTo(bounds, {m_size.x, m_size.y});
	}

	void placeNodes() {
		m_pins.clear();
		m_rects.clear();
		m_hoveredPin = core::UUID{0};
		m_hoveredNode.reset();
		const ImVec2 mouse = ImGui::GetMousePos();
		const float pick = std::max(8.f, g_pinRadius * m_view.zoom * 1.8f);
		float best = pick * pick;
		for (size_t index = 0; index < m_owner.m_nodes.size(); ++index) {
			const auto& node = m_owner.m_nodes[index];
			const auto size = computeNodeSize(node);
			const ImVec2 min = toScreen(node.position);
			const ImVec2 max{min.x + size.x() * m_view.zoom, min.y + size.y() * m_view.zoom};
			m_rects.emplace_back(min, max);
			if (mouse.x >= min.x && mouse.x <= max.x && mouse.y >= min.y && mouse.y <= max.y)
				m_hoveredNode = index;
			const auto place = [&](const std::vector<NodePin>& iPins, const bool iOutput) -> void {
				for (size_t i = 0; i < iPins.size(); ++i) {
					if (!iPins[i].connector)
						continue;
					const float x = iOutput ? size.x() - g_padding - g_pinRadius * 1.6f : g_padding + g_pinRadius;
					const auto anchor = iPins[i].anchor.value_or(math::vec2f{x, rowCenter(node, i)});
					const math::vec2f at{min.x + anchor.x() * m_view.zoom, min.y + anchor.y() * m_view.zoom};
					m_pins[static_cast<uint64_t>(iPins[i].id)] = {.position = at,
																  .color = iPins[i].labelColor,
																  .output = iOutput,
																  .exec = iPins[i].exec,
																  .node = index};
					const float dx = mouse.x - at.x();
					const float dy = mouse.y - at.y();
					if (const float distance = dx * dx + dy * dy; distance < best) {
						best = distance;
						m_hoveredPin = iPins[i].id;
					}
				}
			};
			place(node.inputs, false);
			place(node.outputs, true);
		}
	}

	void drawLinks(ImDrawList* ioDraw) {
		m_hoveredLink.reset();
		m_hoveredWaypoint.reset();
		const ImVec2 mouse = ImGui::GetMousePos();
		const bool free = m_hovered && m_hoveredPin == 0 && !m_hoveredNode.has_value();
		const float handle = std::max(4.f, g_pinRadius * 0.9f * m_view.zoom);
		const float pick = std::max(8.f, handle * 1.8f);
		float best = 6.f;
		float bestWaypoint = pick * pick;
		std::vector<std::vector<math::vec2f>> screen(m_owner.m_links.size());
		for (size_t i = 0; i < m_owner.m_links.size(); ++i) {
			const auto& link = m_owner.m_links[i];
			const auto from = m_pins.find(static_cast<uint64_t>(link.fromPin));
			const auto to = m_pins.find(static_cast<uint64_t>(link.toPin));
			if (from == m_pins.end() || to == m_pins.end())
				continue;
			screen[i] = toScreenPoints(link.waypoints);
			if (!free)
				continue;
			for (size_t w = 0; w < screen[i].size(); ++w) {
				const float dx = mouse.x - screen[i][w].x();
				const float dy = mouse.y - screen[i][w].y();
				if (const float distance = dx * dx + dy * dy; distance < bestWaypoint) {
					bestWaypoint = distance;
					m_hoveredWaypoint = WaypointRef{.link = i, .index = w};
				}
			}
			if (const float distance = getNodeLinkDistance(from->second.position, to->second.position, screen[i],
														   toVec(mouse), m_view.zoom);
				distance < best) {
				best = distance;
				m_hoveredLink = i;
			}
		}
		if (m_hoveredWaypoint.has_value())
			m_hoveredLink = m_hoveredWaypoint->link;
		for (size_t i = 0; i < m_owner.m_links.size(); ++i) {
			const auto& link = m_owner.m_links[i];
			const auto from = m_pins.find(static_cast<uint64_t>(link.fromPin));
			const auto to = m_pins.find(static_cast<uint64_t>(link.toPin));
			if (from == m_pins.end() || to == m_pins.end())
				continue;
			const bool highlighted = m_hoveredLink == i || link.fromPin == m_hoveredPin || link.toPin == m_hoveredPin ||
									 isSelected(m_owner.m_nodes[from->second.node].id) ||
									 isSelected(m_owner.m_nodes[to->second.node].id);
			const auto base = findLinkColor(link.color).value_or(from->second.color);
			const auto color = highlighted ? lighter(base, 0.35f) : base;
			drawNodeLink(ioDraw, from->second.position, to->second.position, screen[i], color,
						 linkThickness(from->second.exec) * m_view.zoom * (highlighted ? 1.5f : 1.f), m_view.zoom);
			for (size_t w = 0; w < screen[i].size(); ++w)
				drawNodeLinkWaypoint(ioDraw, screen[i][w], handle, color,
									 m_hoveredWaypoint.has_value() && m_hoveredWaypoint->link == i &&
											 m_hoveredWaypoint->index == w);
			if (m_linkOverlay)
				m_linkOverlay(link.id, from->second.position, to->second.position, screen[i], m_view.zoom);
		}
	}

	[[nodiscard]] auto linkThickness(const bool iExec) const -> float {
		return iExec ? m_style.execLinkThickness : m_style.linkThickness;
	}

	[[nodiscard]] auto groupRect(const NodeGroup& iGroup) const -> std::pair<ImVec2, ImVec2> {
		const ImVec2 min = toScreen(iGroup.position);
		const float width = std::max(g_minGroupSize, iGroup.size.x());
		const float height = std::max(g_minGroupSize, iGroup.size.y());
		return {min, {min.x + width * m_view.zoom, min.y + height * m_view.zoom}};
	}

	void drawGroups(ImDrawList* ioDraw) {
		m_hoveredGroup.reset();
		m_hoveredGroupCorner = false;
		const float header = g_groupHeader * m_view.zoom;
		const float corner = g_groupCorner * m_view.zoom;
		const ImVec2 mouse = ImGui::GetMousePos();
		const bool free = m_hoveredPin == 0 && !m_hoveredNode.has_value();
		for (size_t i = 0; i < m_owner.m_groups.size(); ++i) {
			const auto& group = m_owner.m_groups[i];
			const auto [min, max] = groupRect(group);
			const auto color = findLinkColor(group.color).value_or(g_groupColor);
			const auto tint = [&color](const float iAlpha) -> ImU32 {
				return toU32({color.x(), color.y(), color.z(), iAlpha});
			};
			const float rounding = 6.f * m_view.zoom;
			ioDraw->AddRectFilled(min, max, tint(0.12f), rounding);
			ioDraw->AddRectFilled(min, {max.x, min.y + header}, tint(0.45f), rounding, ImDrawFlags_RoundCornersTop);
			ioDraw->AddRect(min, max, tint(m_gestureGroup == group.id ? 0.95f : 0.6f), rounding, 0, 1.5f);
			ioDraw->AddTriangleFilled({max.x - corner, max.y}, {max.x, max.y - corner}, max, tint(0.6f));
			if (m_view.zoom >= g_groupTitleZoom) {
				const float fontSize = ImGui::GetFontSize() * std::min(m_view.zoom, 1.4f);
				ioDraw->PushClipRect(min, {max.x, min.y + header}, true);
				ioDraw->AddText(ImGui::GetFont(), fontSize,
								{min.x + 8.f * m_view.zoom, min.y + (header - fontSize) * 0.5f},
								IM_COL32(235, 238, 245, 255), group.title.empty() ? "Group" : group.title.c_str());
				ioDraw->PopClipRect();
			}
			if (!free)
				continue;
			if (mouse.x >= max.x - corner && mouse.x <= max.x && mouse.y >= max.y - corner && mouse.y <= max.y) {
				m_hoveredGroup = i;
				m_hoveredGroupCorner = true;
			} else if (mouse.x >= min.x && mouse.x <= max.x && mouse.y >= min.y && mouse.y <= min.y + header) {
				m_hoveredGroup = i;
				m_hoveredGroupCorner = false;
			}
		}
		if (m_hoveredGroup.has_value() && m_hovered && m_gesture == Gesture::None)
			ImGui::SetMouseCursor(m_hoveredGroupCorner ? ImGuiMouseCursor_ResizeNWSE : ImGuiMouseCursor_ResizeAll);
	}

	void insertWaypoint(Link& ioLink, const std::array<float, 2>& iPoint) {
		auto& link = ioLink;
		const auto from = m_pins.find(static_cast<uint64_t>(link.fromPin));
		const auto to = m_pins.find(static_cast<uint64_t>(link.toPin));
		if (from == m_pins.end() || to == m_pins.end())
			return;
		const auto before = link.waypoints;
		const math::vec2f point{iPoint[0], iPoint[1]};
		const auto index = getNodeLinkInsertIndex(from->second.position, to->second.position,
												  toScreenPoints(link.waypoints), toVec(toScreen(point)), m_view.zoom);
		link.waypoints.insert(link.waypoints.begin() + static_cast<ptrdiff_t>(index), point);
		if (m_onLinkWaypointsChanged)
			m_onLinkWaypointsChanged(link.id, before);
	}

	void deleteHovered() {
		m_usedDelete = true;
		if (m_hoveredWaypoint.has_value()) {
			auto& link = m_owner.m_links[m_hoveredWaypoint->link];
			const auto before = link.waypoints;
			link.waypoints.erase(link.waypoints.begin() + static_cast<ptrdiff_t>(m_hoveredWaypoint->index));
			if (m_onLinkWaypointsChanged)
				m_onLinkWaypointsChanged(link.id, before);
			return;
		}
		const auto id = m_owner.m_links[*m_hoveredLink].id;
		m_owner.removeLink(id);
		if (m_onLinkDeleted)
			m_onLinkDeleted(id);
	}

	void drawNodeTitle(ImDrawList* ioDraw, const Node& iNode, const ImVec2& iMin, ImFont* iFont, ImFont* iStrong,
					   const float iFontSize) const {
		const float titleY = iMin.y + (headerOf(iNode) * m_view.zoom - iFontSize) * 0.5f;
		float titleX = iMin.x + g_padding * m_view.zoom;
		if (!iNode.glyph.empty()) {
			ioDraw->AddText(iFont, iFontSize, {titleX, titleY}, toU32(iNode.glyphColor), iNode.glyph.c_str());
			titleX += iFont->CalcTextSizeA(iFontSize, FLT_MAX, 0.f, iNode.glyph.c_str()).x +
					  g_padding * 0.5f * m_view.zoom;
		}
		if (!iNode.title.empty())
			ioDraw->AddText(iStrong, iFontSize, {titleX, titleY}, toU32(iNode.titleColor), iNode.title.c_str());
	}

	// The linked pins of the frame, with the colour of their first coloured link.
	void gatherLinkedPins() {
		m_linkedPins.clear();
		for (const auto& link: m_owner.m_links) {
			const auto color = findLinkColor(link.color);
			for (const auto pin: {link.fromPin, link.toPin})
				if (auto& entry = m_linkedPins[static_cast<uint64_t>(pin)]; !entry.has_value())
					entry = color;
		}
	}

	void drawPin(ImDrawList* ioDraw, const NodePin& iPin, ImFont* iFont, const float iFontSize) const {
		if (!iPin.connector)
			return;
		const auto& view = m_pins.at(static_cast<uint64_t>(iPin.id));
		const auto linkedPin = m_linkedPins.find(static_cast<uint64_t>(iPin.id));
		const bool linked = linkedPin != m_linkedPins.end();
		auto color = linked ? linkedPin->second.value_or(iPin.labelColor) : iPin.labelColor;
		if (iPin.id == m_hoveredPin) {
			ioDraw->AddCircleFilled(toIm(view.position), g_pinRadius * 2.2f * m_view.zoom,
									toU32({color.x(), color.y(), color.z(), 0.25f}));
			color = lighter(color, 0.3f);
		}
		if (iPin.exec)
			drawExecPin(ioDraw, view.position, g_pinRadius * 1.15f * m_view.zoom, color, linked);
		else
			drawDataPin(ioDraw, view.position, g_pinRadius * m_view.zoom, color, linked);
		if (m_view.zoom <= m_style.pinLabelZoom || iPin.label.empty())
			return;
		const auto size = iFont->CalcTextSizeA(iFontSize, FLT_MAX, 0.f, iPin.label.c_str());
		const float offset = (g_pinRadius + 8.f) * m_view.zoom;
		const float x = view.output ? view.position.x() - offset - size.x : view.position.x() + offset;
		ioDraw->AddText(iFont, iFontSize, {x, view.position.y() - size.y * 0.5f}, IM_COL32(225, 228, 232, 255),
						iPin.label.c_str());
	}

	void drawNodes(ImDrawList* ioDraw) const {
		ImFont* font = ImGui::GetFont();
		const float fontSize = ImGui::GetFontSize() * m_view.zoom;
		UiLayer::pushTextStyle(TextStyle::Strong);
		ImFont* strong = ImGui::GetFont();
		UiLayer::popTextStyle();
		for (size_t index = 0; index < m_owner.m_nodes.size(); ++index) {
			const auto& node = m_owner.m_nodes[index];
			const auto& [min, max] = m_rects[index];
			if (max.x < m_origin.x || max.y < m_origin.y || min.x > m_origin.x + m_size.x ||
				min.y > m_origin.y + m_size.y)
				continue;
			const bool selected = isSelected(node.id);
			const bool hovered = m_hoveredNode == index;
			const bool drawn = m_nodeRenderer && m_nodeRenderer({.id = node.id,
																 .min = toVec(min),
																 .max = toVec(max),
																 .zoom = m_view.zoom,
																 .selected = selected,
																 .hovered = hovered});
			if (!drawn) {
				drawNodeFrame(ioDraw, toVec(min), toVec(max),
							  {.header = g_headerColor,
							   .headerHeight = headerOf(node),
							   .selected = selected,
							   .hovered = hovered,
							   .faulty = node.faulty},
							  m_view.zoom);
				if (shouldDrawNodeTitles(m_view.zoom))
					drawNodeTitle(ioDraw, node, min, font, strong, fontSize);
			}
			for (const auto& pin: node.outputs) drawPin(ioDraw, pin, font, fontSize);
			for (size_t row = 0; row < node.inputs.size(); ++row) {
				drawPin(ioDraw, node.inputs[row], font, fontSize);
				drawField(node, row, min);
			}
			drawFooter(node, min, max);
		}
	}

	void drawField(const Node& iNode, const size_t iRow, const ImVec2& iMin) const {
		const auto& pin = iNode.inputs[iRow];
		if (pin.fieldWidth <= 0.f || !m_fieldRenderer)
			return;
		const float y = pin.anchor.has_value() ? pin.anchor->y() : rowCenter(iNode, iRow);
		m_fieldRenderer(iNode.id, pin.id, {iMin.x + pin.fieldOffset * m_view.zoom, iMin.y + y * m_view.zoom},
						pin.fieldWidth * m_view.zoom, m_view.zoom);
	}

	void drawFooter(const Node& iNode, const ImVec2& iMin, const ImVec2& iMax) const {
		if (iNode.footerHeight <= 0.f || !m_footerRenderer)
			return;
		const ImVec2 min{iMin.x + g_padding * 0.5f * m_view.zoom,
						 iMax.y - (iNode.footerHeight + g_bodyBottom) * m_view.zoom};
		const ImVec2 max{iMax.x - g_padding * 0.5f * m_view.zoom, iMax.y - g_bodyBottom * m_view.zoom};
		if (max.x < m_origin.x || max.y < m_origin.y || min.x > m_origin.x + m_size.x || min.y > m_origin.y + m_size.y)
			return;
		m_footerRenderer(iNode.id, toVec(min), toVec(max), m_view.zoom);
	}

	[[nodiscard]] auto findPin(const core::UUID iId) const -> const NodePin* {
		for (const auto& node: m_owner.m_nodes) {
			for (const auto& pin: node.inputs)
				if (pin.id == iId)
					return &pin;
			for (const auto& pin: node.outputs)
				if (pin.id == iId)
					return &pin;
		}
		return nullptr;
	}

	void showNodeTooltip() const {
		if (!m_hovered || m_gesture != Gesture::None || !m_hoveredNode.has_value() || ImGui::IsAnyItemHovered())
			return;
		const auto& node = m_owner.m_nodes[*m_hoveredNode];
		if (m_hoveredPin != 0) {
			const auto view = m_pins.find(static_cast<uint64_t>(m_hoveredPin));
			if (const auto* pin = findPin(m_hoveredPin);
				pin != nullptr && view != m_pins.end() && view->second.node == *m_hoveredNode && !pin->tooltip.empty())
				ImGui::SetTooltip("%s", pin->tooltip.c_str());
			return;
		}
		if (!node.tooltip.empty())
			ImGui::SetTooltip("%s", node.tooltip.c_str());
		else if (m_tooltipRenderer)
			m_tooltipRenderer(node.id,
							  ImGui::GetMousePos().y < m_rects[*m_hoveredNode].first.y + headerOf(node) * m_view.zoom);
	}

	void clickNode(const size_t iIndex) {
		const auto id = m_owner.m_nodes[iIndex].id;
		const auto& io = ImGui::GetIO();
		const bool selected = isSelected(id);
		if (io.KeyCtrl && selected)
			std::erase(m_selection, id);
		else if (io.KeyCtrl || io.KeyShift)
			m_selection.push_back(id);
		else if (!selected)
			m_selection = {id};
		else
			m_pressedNode = id;
		const auto now = std::chrono::steady_clock::now();
		const bool isDouble = id == m_lastClickedNode && now - m_lastClickTime <= g_doubleClickInterval;
		m_lastClickedNode = id;
		m_lastClickTime = now;
		if (isDouble && m_onNodeDoubleClicked)
			m_onNodeDoubleClicked(id);
		else if (!isDouble && m_onNodeSelected)
			m_onNodeSelected(id);
		m_gesture = Gesture::Move;
	}

	void finishLink() {
		const auto start = m_pins.find(static_cast<uint64_t>(m_linkStart));
		const auto target = m_pins.find(static_cast<uint64_t>(m_hoveredPin));
		if (start == m_pins.end() || target == m_pins.end() || start->second.output == target->second.output ||
			start->second.node == target->second.node)
			return;
		const auto fromPin = start->second.output ? m_linkStart : m_hoveredPin;
		const auto toPin = start->second.output ? m_hoveredPin : m_linkStart;
		if (m_linkValidator && !m_linkValidator(fromPin, toPin))
			return;
		const Link link{.id = core::UUID{}, .fromPin = fromPin, .toPin = toPin, .waypoints = {}};
		m_owner.m_links.push_back(link);
		if (m_onLinkCreated)
			m_onLinkCreated(link.id, fromPin, toPin);
	}

	[[nodiscard]] auto anchorPosition() const -> std::optional<math::vec2f> {
		if (m_gestureGroup != 0) {
			if (const auto* group = m_owner.findGroup(m_gestureGroup); group != nullptr)
				return group->position;
			return std::nullopt;
		}
		if (const auto* anchor = m_owner.findNode(m_anchorNode); anchor != nullptr)
			return anchor->position;
		return std::nullopt;
	}

	[[nodiscard]] auto findGroupIndex(const core::UUID iId) const -> std::optional<size_t> {
		for (size_t i = 0; i < m_owner.m_groups.size(); ++i)
			if (m_owner.m_groups[i].id == iId)
				return i;
		return std::nullopt;
	}

	[[nodiscard]] auto pastThreshold(const std::array<float, 2>& iMouse) const -> bool {
		return std::abs(iMouse[0] - m_gestureStart[0]) + std::abs(iMouse[1] - m_gestureStart[1]) >
			   g_dragThreshold / m_view.zoom;
	}

	void releaseMove() {
		if (!m_moved && m_pressedNode.has_value())
			m_selection = {*m_pressedNode};
		if (m_moved && m_onMoveFinished) {
			if (const auto anchor = anchorPosition(); anchor.has_value())
				m_onMoveFinished(*anchor - m_anchorStart,
								 m_gestureGroup != 0 ? std::optional{m_gestureGroup} : std::nullopt);
		} else if (m_moved && m_onLinkWaypointsChanged) {
			for (const auto& [id, before]: m_movedLinks) m_onLinkWaypointsChanged(id, before);
		}
		m_movedLinks.clear();
	}

	void releaseWaypoint(const std::array<float, 2>& iMouse) {
		for (auto& link: m_owner.m_links)
			if (link.id == m_draggedLink && !pastThreshold(iMouse))
				link.waypoints = m_waypointsBefore;
		if (const auto* link = m_owner.findLink(m_draggedLink);
			link != nullptr && link->waypoints != m_waypointsBefore && m_onLinkWaypointsChanged)
			m_onLinkWaypointsChanged(m_draggedLink, m_waypointsBefore);
		m_draggedLink = core::UUID{0};
	}

	void releaseResize(const std::array<float, 2>& iMouse) {
		const auto index = findGroupIndex(m_gestureGroup);
		if (!index.has_value())
			return;
		if (!pastThreshold(iMouse)) {
			m_owner.m_groups[*index].size = m_groupSizeBefore;
			return;
		}
		if (m_onGroupResized)
			m_onGroupResized(m_gestureGroup, m_groupSizeBefore);
	}

	void releaseSelect(const std::array<float, 2>& iMouse) {
		const std::array lo{std::min(m_gestureStart[0], iMouse[0]), std::min(m_gestureStart[1], iMouse[1])};
		const std::array hi{std::max(m_gestureStart[0], iMouse[0]), std::max(m_gestureStart[1], iMouse[1])};
		for (const auto& node: m_owner.m_nodes) {
			const auto size = computeNodeSize(node);
			if (node.position.x() < hi[0] && node.position.x() + size.x() > lo[0] && node.position.y() < hi[1] &&
				node.position.y() + size.y() > lo[1] && !isSelected(node.id))
				m_selection.push_back(node.id);
		}
	}

	void releaseLeft(const std::array<float, 2>& iMouse) {
		switch (m_gesture) {
			case Gesture::Move:
				releaseMove();
				break;
			case Gesture::Waypoint:
				releaseWaypoint(iMouse);
				break;
			case Gesture::Resize:
				releaseResize(iMouse);
				break;
			case Gesture::Select:
				releaseSelect(iMouse);
				break;
			case Gesture::Link:
				if (m_hoveredPin != 0)
					finishLink();
				else if (!m_hoveredNode.has_value() && m_hovered && m_onLinkDropped)
					m_onLinkDropped(m_linkStart);
				m_linkStart = core::UUID{0};
				break;
			case Gesture::Pan:
			case Gesture::None:
				break;
		}
		m_gesture = Gesture::None;
		m_gestureGroup = core::UUID{0};
	}

	void breakPinLinks(const core::UUID iPin) {
		std::erase_if(m_owner.m_links,
					  [iPin](const Link& iLink) -> bool { return iLink.fromPin == iPin || iLink.toPin == iPin; });
		m_onPinLinksBroken(iPin);
	}

	void startMove() {
		m_movedLinks.clear();
		for (const auto& link: m_owner.m_links)
			if (!link.waypoints.empty() && isInnerLink(link))
				m_movedLinks.emplace_back(link.id, link.waypoints);
	}

	void pressGroup() {
		auto& group = m_owner.m_groups[*m_hoveredGroup];
		m_gestureGroup = group.id;
		if (m_hoveredGroupCorner) {
			m_groupSizeBefore = group.size;
			m_gesture = Gesture::Resize;
			return;
		}
		m_selection.clear();
		for (const auto& node: m_owner.m_nodes)
			if (group.holds(node))
				m_selection.push_back(node.id);
		m_anchorStart = group.position;
		m_gesture = Gesture::Move;
		startMove();
	}

	void pressLeft(const std::array<float, 2>& iMouse) {
		const auto& io = ImGui::GetIO();
		m_gestureStart = iMouse;
		m_lastMouse = iMouse;
		m_pressedNode.reset();
		m_moved = false;
		m_gestureGroup = core::UUID{0};
		if (io.KeyAlt && m_hoveredPin != 0 && m_onPinLinksBroken) {
			breakPinLinks(m_hoveredPin);
		} else if (io.KeyAlt && m_hoveredPin == 0 && m_hoveredLink.has_value()) {
			const auto id = m_owner.m_links[*m_hoveredLink].id;
			m_owner.removeLink(id);
			if (m_onLinkDeleted)
				m_onLinkDeleted(id);
		} else if (m_hoveredPin != 0) {
			m_gesture = Gesture::Link;
			m_linkStart = m_hoveredPin;
		} else if (m_hoveredWaypoint.has_value()) {
			const auto& link = m_owner.m_links[m_hoveredWaypoint->link];
			m_gesture = Gesture::Waypoint;
			m_draggedLink = link.id;
			m_draggedWaypoint = m_hoveredWaypoint->index;
			m_waypointsBefore = link.waypoints;
		} else if (m_hoveredNode.has_value()) {
			m_anchorNode = m_owner.m_nodes[*m_hoveredNode].id;
			m_anchorStart = m_owner.m_nodes[*m_hoveredNode].position;
			clickNode(*m_hoveredNode);
			startMove();
		} else if (m_hoveredGroup.has_value()) {
			pressGroup();
		} else {
			if (!io.KeyCtrl && !io.KeyShift)
				m_selection.clear();
			m_gesture = Gesture::Select;
		}
	}

	void dragLeft(const std::array<float, 2>& iMouse) {
		const math::vec2f offset{iMouse[0] - m_gestureStart[0], iMouse[1] - m_gestureStart[1]};
		if (m_gesture == Gesture::Waypoint) {
			for (auto& link: m_owner.m_links)
				if (link.id == m_draggedLink && m_draggedWaypoint < link.waypoints.size() &&
					m_draggedWaypoint < m_waypointsBefore.size()) {
					const math::vec2f point = m_waypointsBefore[m_draggedWaypoint] + offset;
					link.waypoints[m_draggedWaypoint] = m_snap ? snapToNodeGrid(point) : point;
				}
			return;
		}
		if (m_gesture == Gesture::Resize) {
			if (const auto index = findGroupIndex(m_gestureGroup); index.has_value())
				m_owner.m_groups[*index].size = {std::max(g_minGroupSize, m_groupSizeBefore.x() + offset.x()),
												 std::max(g_minGroupSize, m_groupSizeBefore.y() + offset.y())};
			return;
		}
		if (m_gesture != Gesture::Move)
			return;
		math::vec2f delta{iMouse[0] - m_lastMouse[0], iMouse[1] - m_lastMouse[1]};
		m_lastMouse = iMouse;
		if (const auto anchor = anchorPosition(); m_snap && anchor.has_value())
			delta = snapToNodeGrid(m_anchorStart + offset) - *anchor;
		if (pastThreshold(iMouse))
			m_moved = true;
		if (delta.x() == 0.f && delta.y() == 0.f)
			return;
		for (auto& node: m_owner.m_nodes)
			if (isSelected(node.id)) {
				node.position += delta;
				if (m_onNodeMoved)
					m_onNodeMoved(node.id, node.position);
			}
		if (const auto index = findGroupIndex(m_gestureGroup); index.has_value())
			m_owner.m_groups[*index].position += delta;
		for (const auto& moved: m_movedLinks | std::views::keys)
			for (auto& link: m_owner.m_links)
				if (link.id == moved)
					for (auto& point: link.waypoints) point += delta;
	}

	void openContextMenu(const std::array<float, 2>& iMouse) {
		if (m_hoveredLink.has_value() && !m_hoveredWaypoint.has_value()) {
			m_menuLink = m_owner.m_links[*m_hoveredLink].id;
			m_menuPoint = iMouse;
			m_openLinkMenu = true;
		} else if (!m_hoveredNode.has_value() && m_hoveredGroup.has_value() && m_onGroupContextMenu) {
			m_onGroupContextMenu(m_owner.m_groups[*m_hoveredGroup].id);
		} else if (m_onContextMenu) {
			m_onContextMenu(m_hoveredNode.has_value() ? std::optional{m_owner.m_nodes[*m_hoveredNode].id}
													  : std::nullopt);
		}
	}

	void handleMouse() {
		const auto& io = ImGui::GetIO();
		const auto mouse = toCanvas(ImGui::GetMousePos());
		// Inline fields drawn by the client take the clicks and the wheel over them.
		const bool overWidget = ImGui::IsAnyItemHovered() || ImGui::IsAnyItemActive();
		if (m_hovered && io.MouseWheel != 0.f && !overWidget)
			m_view.zoomAt({m_origin.x, m_origin.y}, {ImGui::GetMousePos().x, ImGui::GetMousePos().y}, io.MouseWheel);
		if (ImGui::IsMouseDragging(ImGuiMouseButton_Right, g_dragThreshold) ||
			ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.f)) {
			if (m_gesture == Gesture::None && m_hovered)
				m_gesture = Gesture::Pan;
			if (m_gesture == Gesture::Pan)
				m_view.pan({io.MouseDelta.x, io.MouseDelta.y});
		}
		if (m_gesture == Gesture::Pan && !ImGui::IsMouseDown(ImGuiMouseButton_Right) &&
			!ImGui::IsMouseDown(ImGuiMouseButton_Middle))
			m_gesture = Gesture::None;
		else if (m_gesture == Gesture::None && m_hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right))
			openContextMenu(mouse);
		if (m_hovered && !overWidget && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
			pressLeft(mouse);
		if (ImGui::IsMouseDown(ImGuiMouseButton_Left))
			dragLeft(mouse);
		if (ImGui::IsMouseReleased(ImGuiMouseButton_Left))
			releaseLeft(mouse);
		if (m_hovered && m_hoveredLink.has_value() && m_hoveredPin == 0 && m_gesture == Gesture::None &&
			ImGui::IsKeyPressed(ImGuiKey_Delete, false))
			deleteHovered();
	}

	void renderLinkMenu() {
		if (m_openLinkMenu) {
			ImGui::OpenPopup("##nodeLinkMenu");
			m_openLinkMenu = false;
		}
		if (!ImGui::BeginPopup("##nodeLinkMenu"))
			return;
		const auto found = std::ranges::find(m_owner.m_links, m_menuLink, &Link::id);
		if (found == m_owner.m_links.end()) {
			ImGui::CloseCurrentPopup();
			ImGui::EndPopup();
			return;
		}
		menuHeader("Link");
		if (menuItem({.glyph = icon::plus, .label = "Add Waypoint"}))
			insertWaypoint(*found, m_menuPoint);
		if (m_linkColors) {
			ImGui::SeparatorText("Colour");
			if (const auto chosen = linkColorSwatches(found->color); chosen.has_value() && *chosen != found->color) {
				const auto before = found->color;
				found->color = *chosen;
				if (m_onLinkColorChanged)
					m_onLinkColorChanged(found->id, before);
				ImGui::CloseCurrentPopup();
			}
		}
		const auto id = found->id;
		if (m_linkMenuExtension)
			m_linkMenuExtension(id, {m_menuPoint[0], m_menuPoint[1]});
		ImGui::Separator();
		if (menuItem({.glyph = icon::trash2, .label = "Delete Link", .danger = true})) {
			m_owner.removeLink(id);
			if (m_onLinkDeleted)
				m_onLinkDeleted(id);
		}
		ImGui::EndPopup();
	}

	void drawOverlays(ImDrawList* ioDraw) const {
		const auto& theme = UiLayer::getTheme();
		const ImVec2 mouse = ImGui::GetMousePos();
		if (m_gesture == Gesture::Link)
			if (const auto start = m_pins.find(static_cast<uint64_t>(m_linkStart)); start != m_pins.end()) {
				auto from = start->second.position;
				auto to = toVec(mouse);
				if (!start->second.output)
					std::swap(from, to);
				drawNodeLink(ioDraw, from, to, start->second.color, linkThickness(start->second.exec) * m_view.zoom,
							 m_view.zoom);
			}
		if (m_gesture == Gesture::Select) {
			const auto corner = toScreen({m_gestureStart[0], m_gestureStart[1]});
			const ImVec2 lo{std::min(corner.x, mouse.x), std::min(corner.y, mouse.y)};
			const ImVec2 hi{std::max(corner.x, mouse.x), std::max(corner.y, mouse.y)};
			ioDraw->AddRectFilled(lo, hi, ImGui::GetColorU32(vec(Theme::withAlpha(theme.accent, 0.1f))));
			ioDraw->AddRect(lo, hi, ImGui::GetColorU32(vec(Theme::withAlpha(theme.accent, 0.8f))));
		}
	}
};

NodeCanvas::NodeCanvas() : mp_impl{mkUniq<Impl>(*this)} {}

NodeCanvas::~NodeCanvas() = default;

auto NodeCanvas::measureNode(const Node& iNode) -> math::vec2f { return computeNodeSize(iNode); }

auto NodeCanvas::addNode(Node iNode) -> core::UUID {
	if (static_cast<uint64_t>(iNode.id) == 0)
		iNode.id = core::UUID{};
	m_nodes.push_back(std::move(iNode));
	return m_nodes.back().id;
}

void NodeCanvas::removeNode(core::UUID iId) {
	const auto idx = mp_impl->findNodeIndex(iId);
	if (!idx)
		return;
	// Drop every link touching one of this node's pins.
	const auto& node = m_nodes[*idx];
	std::vector<core::UUID> pinIds;
	pinIds.reserve(node.inputs.size() + node.outputs.size());
	for (const auto& pin: node.inputs) pinIds.push_back(pin.id);
	for (const auto& pin: node.outputs) pinIds.push_back(pin.id);
	std::erase_if(m_links, [&](const Link& iLink) -> bool {
		return std::ranges::find(pinIds, iLink.fromPin) != pinIds.end() ||
			   std::ranges::find(pinIds, iLink.toPin) != pinIds.end();
	});
	m_nodes.erase(m_nodes.begin() + static_cast<ptrdiff_t>(*idx));
}

auto NodeCanvas::addOutputPin(core::UUID iNodeId, NodePin iPin) -> core::UUID {
	const auto idx = mp_impl->findNodeIndex(iNodeId);
	if (!idx)
		return core::UUID{0};
	if (static_cast<uint64_t>(iPin.id) == 0)
		iPin.id = core::UUID{};
	iPin.kind = PinKind::Output;
	const auto pinId = iPin.id;
	m_nodes[*idx].outputs.push_back(std::move(iPin));
	return pinId;
}

auto NodeCanvas::addInputPin(core::UUID iNodeId, NodePin iPin) -> core::UUID {
	const auto idx = mp_impl->findNodeIndex(iNodeId);
	if (!idx)
		return core::UUID{0};
	if (static_cast<uint64_t>(iPin.id) == 0)
		iPin.id = core::UUID{};
	iPin.kind = PinKind::Input;
	const auto pinId = iPin.id;
	m_nodes[*idx].inputs.push_back(std::move(iPin));
	return pinId;
}

void NodeCanvas::removeOutputPin(core::UUID iNodeId, core::UUID iPinId) {
	const auto idx = mp_impl->findNodeIndex(iNodeId);
	if (!idx)
		return;
	auto& outputs = m_nodes[*idx].outputs;
	std::erase_if(outputs, [iPinId](const NodePin& iPin) -> bool { return iPin.id == iPinId; });
	std::erase_if(m_links,
				  [iPinId](const Link& iLink) -> bool { return iLink.fromPin == iPinId || iLink.toPin == iPinId; });
}

void NodeCanvas::removeInputPin(core::UUID iNodeId, core::UUID iPinId) {
	const auto idx = mp_impl->findNodeIndex(iNodeId);
	if (!idx)
		return;
	auto& inputs = m_nodes[*idx].inputs;
	std::erase_if(inputs, [iPinId](const NodePin& iPin) -> bool { return iPin.id == iPinId; });
	std::erase_if(m_links,
				  [iPinId](const Link& iLink) -> bool { return iLink.fromPin == iPinId || iLink.toPin == iPinId; });
}

auto NodeCanvas::addLink(core::UUID iFromPin, core::UUID iToPin, std::vector<math::vec2f> iWaypoints) -> core::UUID {
	m_links.push_back({.id = core::UUID{}, .fromPin = iFromPin, .toPin = iToPin, .waypoints = std::move(iWaypoints)});
	return m_links.back().id;
}

auto NodeCanvas::addLink(Link iLink) -> core::UUID {
	if (static_cast<uint64_t>(iLink.id) == 0)
		iLink.id = core::UUID{};
	m_links.push_back(std::move(iLink));
	return m_links.back().id;
}

auto NodeCanvas::setLinkWaypoints(core::UUID iId, std::vector<math::vec2f> iWaypoints) -> bool {
	for (auto& link: m_links)
		if (link.id == iId) {
			link.waypoints = std::move(iWaypoints);
			return true;
		}
	OWL_CORE_WARN("NodeCanvas: Link {} not found, waypoints not set.", static_cast<uint64_t>(iId))
	return false;
}

auto NodeCanvas::setLinkColor(core::UUID iId, const std::string& iColor) -> bool {
	for (auto& link: m_links)
		if (link.id == iId) {
			link.color = iColor;
			return true;
		}
	OWL_CORE_WARN("NodeCanvas: Link {} not found, colour not set.", static_cast<uint64_t>(iId))
	return false;
}

void NodeCanvas::removeLink(core::UUID iId) {
	std::erase_if(m_links, [iId](const Link& iLink) -> bool { return iLink.id == iId; });
}

void NodeCanvas::clear() {
	m_nodes.clear();
	m_links.clear();
	m_groups.clear();
}

auto NodeCanvas::addGroup(NodeGroup iGroup) -> core::UUID {
	if (static_cast<uint64_t>(iGroup.id) == 0)
		iGroup.id = core::UUID{};
	m_groups.push_back(std::move(iGroup));
	return m_groups.back().id;
}

void NodeCanvas::removeGroup(const core::UUID iId) {
	std::erase_if(m_groups, [iId](const NodeGroup& iGroup) -> bool { return iGroup.id == iId; });
}

auto NodeCanvas::findGroup(const core::UUID iId) const -> const NodeGroup* {
	const auto found = std::ranges::find(m_groups, iId, &NodeGroup::id);
	return found == m_groups.end() ? nullptr : &*found;
}

auto NodeCanvas::findNode(core::UUID iId) -> Node* {
	for (auto& node: m_nodes)
		if (node.id == iId)
			return &node;
	return nullptr;
}

auto NodeCanvas::findNode(core::UUID iId) const -> const Node* {
	for (const auto& node: m_nodes)
		if (node.id == iId)
			return &node;
	return nullptr;
}

auto NodeCanvas::findLink(core::UUID iId) const -> const Link* {
	for (const auto& link: m_links)
		if (link.id == iId)
			return &link;
	return nullptr;
}

auto NodeCanvas::findNodeByPin(core::UUID iPinId) const -> const Node* {
	for (const auto& node: m_nodes) {
		for (const auto& pin: node.inputs)
			if (pin.id == iPinId)
				return &node;
		for (const auto& pin: node.outputs)
			if (pin.id == iPinId)
				return &node;
	}
	return nullptr;
}

void NodeCanvas::setSelection(std::span<const core::UUID> iNodeIds) {
	mp_impl->m_selection.clear();
	for (const auto id: iNodeIds)
		if (findNode(id) != nullptr)
			mp_impl->m_selection.push_back(id);
}

auto NodeCanvas::selection() const -> std::vector<core::UUID> {
	std::vector<core::UUID> out;
	for (const auto id: mp_impl->m_selection)
		if (findNode(id) != nullptr)
			out.push_back(id);
	return out;
}

void NodeCanvas::setLinkValidator(std::function<bool(core::UUID, core::UUID)> iValidator) {
	mp_impl->m_linkValidator = std::move(iValidator);
}

void NodeCanvas::setOnLinkCreated(std::function<void(core::UUID, core::UUID, core::UUID)> iCb) {
	mp_impl->m_onLinkCreated = std::move(iCb);
}

void NodeCanvas::setOnLinkDeleted(std::function<void(core::UUID)> iCb) { mp_impl->m_onLinkDeleted = std::move(iCb); }

void NodeCanvas::setOnLinkWaypointsChanged(std::function<void(core::UUID, const std::vector<math::vec2f>&)> iCb) {
	mp_impl->m_onLinkWaypointsChanged = std::move(iCb);
}

void NodeCanvas::setLinkColorsEnabled(const bool iEnabled) { mp_impl->m_linkColors = iEnabled; }

void NodeCanvas::setSnapToGrid(const bool iEnabled) { mp_impl->m_snap = iEnabled; }

void NodeCanvas::setOnLinkColorChanged(std::function<void(core::UUID, const std::string&)> iCb) {
	mp_impl->m_onLinkColorChanged = std::move(iCb);
}

void NodeCanvas::setOnNodeMoved(std::function<void(core::UUID, math::vec2f)> iCb) {
	mp_impl->m_onNodeMoved = std::move(iCb);
}

void NodeCanvas::setOnNodeSelected(std::function<void(core::UUID)> iCb) { mp_impl->m_onNodeSelected = std::move(iCb); }

void NodeCanvas::setOnNodeDoubleClicked(std::function<void(core::UUID)> iCb) {
	mp_impl->m_onNodeDoubleClicked = std::move(iCb);
}

void NodeCanvas::setOnContextMenu(std::function<void(std::optional<core::UUID>)> iCb) {
	mp_impl->m_onContextMenu = std::move(iCb);
}

void NodeCanvas::setNodeFooterRenderer(std::function<void(core::UUID, math::vec2f, math::vec2f, float)> iRenderer) {
	mp_impl->m_footerRenderer = std::move(iRenderer);
}

void NodeCanvas::setEnabled(bool iEnabled) { mp_impl->m_enabled = iEnabled; }

auto NodeCanvas::getMouseCanvasPosition() const -> math::vec2f {
	const auto mouse = mp_impl->toCanvas(ImGui::GetMousePos());
	return {mouse[0], mouse[1]};
}

void NodeCanvas::requestFitToContent() { mp_impl->m_fitPending = true; }

void NodeCanvas::requestFocus(const core::UUID iNodeId) { mp_impl->m_focus = iNodeId; }

auto NodeCanvas::getViewCenter() const -> math::vec2f {
	const auto center = mp_impl->m_view.toCanvas({0.f, 0.f}, {mp_impl->m_size.x * 0.5f, mp_impl->m_size.y * 0.5f});
	return {center[0], center[1]};
}

auto NodeCanvas::getZoom() const -> float { return mp_impl->m_view.zoom; }

auto NodeCanvas::getHoveredPin() const -> std::optional<core::UUID> {
	if (mp_impl->m_hoveredPin == 0)
		return std::nullopt;
	return mp_impl->m_hoveredPin;
}

auto NodeCanvas::isInteracting() const -> bool { return mp_impl->m_gesture != Impl::Gesture::None; }

auto NodeCanvas::usedDeleteKey() const -> bool { return mp_impl->m_usedDelete; }

void NodeCanvas::setOnMoveFinished(std::function<void(math::vec2f, std::optional<core::UUID>)> iCb) {
	mp_impl->m_onMoveFinished = std::move(iCb);
}

void NodeCanvas::setOnGroupResized(std::function<void(core::UUID, math::vec2f)> iCb) {
	mp_impl->m_onGroupResized = std::move(iCb);
}

void NodeCanvas::setOnGroupContextMenu(std::function<void(core::UUID)> iCb) {
	mp_impl->m_onGroupContextMenu = std::move(iCb);
}

void NodeCanvas::setOnLinkDropped(std::function<void(core::UUID)> iCb) { mp_impl->m_onLinkDropped = std::move(iCb); }

void NodeCanvas::setOnPinLinksBroken(std::function<void(core::UUID)> iCb) {
	mp_impl->m_onPinLinksBroken = std::move(iCb);
}

void NodeCanvas::setNodeRenderer(std::function<bool(const NodeDrawState&)> iRenderer) {
	mp_impl->m_nodeRenderer = std::move(iRenderer);
}

void NodeCanvas::setPinFieldRenderer(std::function<void(core::UUID, core::UUID, math::vec2f, float, float)> iRenderer) {
	mp_impl->m_fieldRenderer = std::move(iRenderer);
}

void NodeCanvas::setLinkOverlayRenderer(
		std::function<void(core::UUID, math::vec2f, math::vec2f, std::span<const math::vec2f>, float)> iRenderer) {
	mp_impl->m_linkOverlay = std::move(iRenderer);
}

void NodeCanvas::setNodeTooltipRenderer(std::function<void(core::UUID, bool)> iRenderer) {
	mp_impl->m_tooltipRenderer = std::move(iRenderer);
}

void NodeCanvas::setLinkMenuExtension(std::function<void(core::UUID, math::vec2f)> iRenderer) {
	mp_impl->m_linkMenuExtension = std::move(iRenderer);
}

void NodeCanvas::setStyle(const NodeCanvasStyle& iStyle) { mp_impl->m_style = iStyle; }

void NodeCanvas::onRender() {
	auto& impl = *mp_impl;
	ImGui::PushStyleColor(ImGuiCol_ChildBg, vec(getNodeCanvasBackground()));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.f, 0.f});
	const bool visible = ImGui::BeginChild("##nodeCanvas", {0.f, 0.f}, ImGuiChildFlags_None,
										   ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
												   ImGuiWindowFlags_NoMove);
	ImGui::PopStyleVar();
	ImGui::PopStyleColor();
	if (!visible) {
		ImGui::EndChild();
		return;
	}
	impl.m_origin = ImGui::GetWindowPos();
	impl.m_size = ImGui::GetWindowSize();
	std::erase_if(impl.m_selection, [this](const core::UUID iId) -> bool { return findNode(iId) == nullptr; });
	impl.m_usedDelete = false;
	impl.applyViewRequests();
	impl.m_hovered = impl.m_enabled && ImGui::IsWindowHovered() && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
	auto* draw = ImGui::GetWindowDrawList();
	drawNodeGrid(draw, toVec(impl.m_origin), toVec(impl.m_size), impl.m_view.offset, impl.m_view.zoom);
	impl.placeNodes();
	impl.drawGroups(draw);
	impl.drawLinks(draw);
	impl.gatherLinkedPins();
	impl.drawNodes(draw);
	if (impl.m_enabled)
		impl.handleMouse();
	impl.drawOverlays(draw);
	impl.showNodeTooltip();
	impl.renderLinkMenu();
	ImGui::EndChild();
}

}// namespace owl::gui::widgets
