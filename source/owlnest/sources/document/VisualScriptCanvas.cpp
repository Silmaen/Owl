/**
 * @file VisualScriptCanvas.cpp
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "VisualScriptCanvas.h"
#include "VisualScriptCanvasInternal.h"

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wreserved-identifier")
#include <imgui.h>
#include <imgui_internal.h>
OWL_DIAG_POP

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace owl::nest {

using vscdetail::g_minGroupSize;
using vscdetail::g_snap;
using vscdetail::isCompactNode;
using vscdetail::isDefaultExec;
using vscdetail::measureWithImGui;

namespace {

// FNV-1a: stable canvas identifiers for the pins and links of the graph, which have none of their own.
constexpr uint64_t g_fnvOffset = 14695981039346656037ull;
constexpr uint64_t g_fnvPrime = 1099511628211ull;

auto hashBytes(uint64_t iHash, const std::string_view iBytes) -> uint64_t {
	for (const char byte: iBytes) {
		iHash ^= static_cast<uint8_t>(byte);
		iHash *= g_fnvPrime;
	}
	return iHash;
}

auto hashId(const uint64_t iHash, const core::UUID iId) -> uint64_t {
	return hashBytes(iHash, std::format("{}|", static_cast<uint64_t>(iId)));
}

auto nonZero(const uint64_t iHash) -> core::UUID { return core::UUID{iHash == 0 ? 1 : iHash}; }

auto pinId(const core::UUID iNode, const std::string& iPin, const bool iOutput) -> core::UUID {
	return nonZero(hashBytes(hashId(g_fnvOffset, iNode), std::format("{}|{}", iPin, iOutput ? 'o' : 'i')));
}

auto linkId(const vs::GraphLink& iLink) -> core::UUID {
	auto hash = hashBytes(hashId(g_fnvOffset, iLink.fromNode), iLink.fromPin + "|");
	hash = hashBytes(hashId(hash, iLink.toNode), iLink.toPin);
	return nonZero(hash);
}

auto toPoints(const std::vector<std::array<float, 2>>& iPoints) -> std::vector<math::vec2f> {
	std::vector<math::vec2f> points;
	points.reserve(iPoints.size());
	for (const auto& [x, y]: iPoints) points.emplace_back(x, y);
	return points;
}

}// namespace

VisualScriptCanvas::VisualScriptCanvas() {
	bindCanvas();
	m_canvas.requestFitToContent();
}

VisualScriptCanvas::~VisualScriptCanvas() = default;

auto VisualScriptCanvas::getViewCenter() const -> std::array<float, 2> {
	const auto center = m_canvas.getViewCenter();
	return {center.x(), center.y()};
}

auto VisualScriptCanvas::render(const vs::VisualScript& iScript,
								const std::span<const vs::CompileDiagnostic> iDiagnostics) -> Result {
	mp_script = &iScript;
	m_result = {};
	gatherNodes(iDiagnostics);
	if (!m_canvas.isInteracting())
		syncCanvas();
	m_canvas.setSelection(m_selection);
	m_canvas.setSnapToGrid(m_snap);
	m_canvas.onRender();
	m_selection = m_canvas.selection();
	if (m_pendingSelection.has_value()) {
		m_selection = std::move(*m_pendingSelection);
		m_pendingSelection.reset();
	}
	m_result.deleteUsed = m_canvas.usedDeleteKey();
	// The canvas is the last item: its child window.
	if (ImGui::BeginDragDropTargetCustom(ImRect{ImGui::GetItemRectMin(), ImGui::GetItemRectMax()},
										 ImGui::GetID("##vsDrop"))) {
		if (const auto* payload = ImGui::AcceptDragDropPayload(g_VisualScriptNodePayload);
			payload != nullptr && payload->DataSize > 0)
			m_result.droppedType =
					std::string{static_cast<const char*>(payload->Data), static_cast<size_t>(payload->DataSize)};
		ImGui::EndDragDropTarget();
	}
	const auto mouse = m_canvas.getMouseCanvasPosition();
	m_result.mouse = {mouse.x(), mouse.y()};
	mp_script = nullptr;
	return std::move(m_result);
}

void VisualScriptCanvas::gatherNodes(const std::span<const vs::CompileDiagnostic> iDiagnostics) {
	m_nodes.clear();
	std::unordered_map<uint64_t, std::string> errors;
	for (const auto& diagnostic: iDiagnostics) errors.try_emplace(diagnostic.node, diagnostic.message);
	for (const auto& node: mp_script->nodes) {
		NodeInfo info{.node = &node,
					  .type = vs::findNodeType(node.type),
					  .pins = vs::getNodePins(*mp_script, node),
					  .layout = layoutNode(*mp_script, node, measureWithImGui),
					  .error = {}};
		if (const auto it = errors.find(node.id); it != errors.end())
			info.error = it->second;
		m_nodes.insert_or_assign(static_cast<uint64_t>(node.id), std::move(info));
	}
}

void VisualScriptCanvas::addCanvasPins(gui::widgets::Node& ioNode, const NodeInfo& iInfo, const bool iOutput) {
	const auto& specs = iOutput ? iInfo.pins.outputs : iInfo.pins.inputs;
	const auto& anchors = iOutput ? iInfo.layout.outputs : iInfo.layout.inputs;
	const bool compact = iInfo.type != nullptr && isCompactNode(*iInfo.node);
	auto& pins = iOutput ? ioNode.outputs : ioNode.inputs;
	for (size_t i = 0; i < specs.size() && i < anchors.size(); ++i) {
		const auto& spec = specs[i];
		const auto id = pinId(iInfo.node->id, spec.name, iOutput);
		const bool hasField = !iOutput && i < iInfo.layout.fields.size();
		pins.push_back({.id = id,
						.label = isDefaultExec(spec) || compact ? std::string{} : spec.name,
						.typeTag = {},
						.kind = iOutput ? gui::widgets::PinKind::Output : gui::widgets::PinKind::Input,
						.labelColor = getPinColor(spec.type),
						.exec = spec.type == vs::PinType::Exec,
						.anchor = math::vec2f{anchors[i][0], anchors[i][1]},
						.connector = !spec.field,
						.fieldOffset = hasField ? iInfo.layout.fields[i][0] : 0.f,
						.fieldWidth = hasField ? iInfo.layout.fields[i][1] : 0.f,
						.tooltip = std::format("{}: {}", spec.name, getPinTypeName(spec.type))});
		m_pins.insert_or_assign(
				static_cast<uint64_t>(id),
				VisualScriptPinRef{.node = iInfo.node->id, .pin = spec.name, .output = iOutput, .type = spec.type});
	}
}

void VisualScriptCanvas::syncCanvas() {
	m_canvas.clear();
	m_pins.clear();
	m_links.clear();
	for (const auto& group: mp_script->groups)
		m_canvas.addGroup({.id = group.id,
						   .title = group.title,
						   .position = {group.position[0], group.position[1]},
						   .size = {group.size[0], group.size[1]},
						   .color = group.color});
	for (const auto& graphNode: mp_script->nodes) {
		const auto& info = m_nodes.at(static_cast<uint64_t>(graphNode.id));
		gui::widgets::Node node{.id = graphNode.id,
								.title = info.type == nullptr ? graphNode.type : getNodeTitle(graphNode, *info.type),
								.position = {graphNode.position[0], graphNode.position[1]},
								.inputs = {},
								.outputs = {},
								.customData = {},
								.size = {info.layout.size[0], info.layout.size[1]},
								.headerHeight = info.layout.headerHeight};
		addCanvasPins(node, info, false);
		addCanvasPins(node, info, true);
		m_canvas.addNode(std::move(node));
	}
	for (const auto& link: mp_script->links) {
		const auto fromPin = pinId(link.fromNode, link.fromPin, true);
		const auto from = m_pins.find(static_cast<uint64_t>(fromPin));
		const bool exec = from != m_pins.end() && from->second.type == vs::PinType::Exec;
		const auto id = linkId(link);
		m_canvas.addLink({.id = id,
						  .fromPin = fromPin,
						  .toPin = pinId(link.toNode, link.toPin, false),
						  .waypoints = toPoints(link.waypoints),
						  .color = exec ? link.color : std::string{}});
		m_links.insert_or_assign(static_cast<uint64_t>(id), LinkEnds{.fromNode = link.fromNode,
																	 .fromPin = link.fromPin,
																	 .toNode = link.toNode,
																	 .toPin = link.toPin,
																	 .exec = exec});
	}
}

auto VisualScriptCanvas::findLinkIndex(const core::UUID iLink) const -> std::optional<size_t> {
	const auto ends = m_links.find(static_cast<uint64_t>(iLink));
	if (ends == m_links.end() || mp_script == nullptr)
		return std::nullopt;
	const auto& wanted = ends->second;
	for (size_t i = 0; i < mp_script->links.size(); ++i) {
		const auto& link = mp_script->links[i];
		if (link.fromNode == wanted.fromNode && link.fromPin == wanted.fromPin && link.toNode == wanted.toNode &&
			link.toPin == wanted.toPin)
			return i;
	}
	return std::nullopt;
}

void VisualScriptCanvas::setEdit(vs::VisualScript iScript, std::string iDescription, const bool iMerge) {
	m_result.edit =
			VisualScriptEdit{.script = std::move(iScript), .description = std::move(iDescription), .merge = iMerge};
}

void VisualScriptCanvas::bindCanvas() {
	m_canvas.setStyle({.pinLabelZoom = vscdetail::g_labelZoom, .linkThickness = 2.4f, .execLinkThickness = 3.f});
	m_canvas.setLinkValidator([this](const core::UUID iFrom, const core::UUID iTo) -> bool {
		const auto from = m_pins.find(static_cast<uint64_t>(iFrom));
		const auto to = m_pins.find(static_cast<uint64_t>(iTo));
		return from != m_pins.end() && to != m_pins.end() && vs::canConnect(from->second.type, to->second.type);
	});
	m_canvas.setOnLinkCreated([this](core::UUID, const core::UUID iFrom, const core::UUID iTo) -> void {
		const auto from = m_pins.find(static_cast<uint64_t>(iFrom));
		const auto to = m_pins.find(static_cast<uint64_t>(iTo));
		if (from != m_pins.end() && to != m_pins.end())
			createLink(from->second, to->second);
	});
	m_canvas.setOnLinkDropped([this](const core::UUID iPin) -> void {
		if (const auto pin = m_pins.find(static_cast<uint64_t>(iPin)); pin != m_pins.end())
			m_result.linkDropped = pin->second;
	});
	m_canvas.setOnPinLinksBroken([this](const core::UUID iPin) -> void { breakPinLinks(iPin); });
	m_canvas.setOnLinkDeleted([this](const core::UUID iLink) -> void {
		const auto index = findLinkIndex(iLink);
		if (!index.has_value())
			return;
		auto next = *mp_script;
		next.links.erase(next.links.begin() + static_cast<std::ptrdiff_t>(*index));
		// Alt + click cuts a link; the Delete key and the link menu remove it.
		setEdit(std::move(next), ImGui::GetIO().KeyAlt ? "Cut Link" : "Remove Link");
	});
	m_canvas.setOnLinkWaypointsChanged([this](const core::UUID iLink, const std::vector<math::vec2f>& iBefore) -> void {
		changeWaypoints(iLink, iBefore.size());
	});
	m_canvas.setOnMoveFinished([this](const math::vec2f iDelta, const std::optional<core::UUID> iGroup) -> void {
		finishMove(iDelta, iGroup);
	});
	m_canvas.setOnGroupResized([this](const core::UUID iGroup, math::vec2f) -> void { resizeGroup(iGroup); });
	m_canvas.setOnContextMenu([this](const std::optional<core::UUID> iNode) -> void { openContextMenu(iNode); });
	m_canvas.setOnGroupContextMenu([this](const core::UUID iGroup) -> void {
		m_result.contextMenu = true;
		m_result.contextGroup = iGroup;
	});
	m_canvas.setNodeRenderer([this](const gui::widgets::NodeDrawState& iState) -> bool { return drawNode(iState); });
	m_canvas.setPinFieldRenderer([this](const core::UUID iNode, const core::UUID iPin, const math::vec2f iLeft,
										const float iWidth,
										const float iZoom) -> void { drawField(iNode, iPin, iLeft, iWidth, iZoom); });
	m_canvas.setLinkOverlayRenderer([this](const core::UUID iLink, const math::vec2f iFrom, const math::vec2f iTo,
										   const std::span<const math::vec2f> iWaypoints, const float iZoom) -> void {
		drawLinkValue(iLink, iFrom, iTo, iWaypoints, iZoom);
	});
	m_canvas.setNodeTooltipRenderer(
			[this](const core::UUID iNode, const bool iOverHeader) -> void { showNodeTooltip(iNode, iOverHeader); });
	m_canvas.setLinkMenuExtension(
			[this](const core::UUID iLink, const math::vec2f iPoint) -> void { extendLinkMenu(iLink, iPoint); });
}

void VisualScriptCanvas::openContextMenu(const std::optional<core::UUID> iNode) {
	m_result.contextMenu = true;
	if (const auto pin = m_canvas.getHoveredPin(); pin.has_value())
		if (const auto found = m_pins.find(static_cast<uint64_t>(*pin)); found != m_pins.end())
			m_result.contextPin = found->second;
	if (!iNode.has_value())
		return;
	m_result.contextNode = *iNode;
	if (const auto selection = m_canvas.selection(); std::ranges::find(selection, *iNode) == selection.end()) {
		const std::array alone{*iNode};
		m_canvas.setSelection(alone);
	}
}

void VisualScriptCanvas::breakPinLinks(const core::UUID iPin) {
	const auto found = m_pins.find(static_cast<uint64_t>(iPin));
	if (found == m_pins.end())
		return;
	const auto& pin = found->second;
	auto next = *mp_script;
	std::erase_if(next.links, [&](const vs::GraphLink& iLink) -> bool {
		return pin.output ? iLink.fromNode == pin.node && iLink.fromPin == pin.pin
						  : iLink.toNode == pin.node && iLink.toPin == pin.pin;
	});
	setEdit(std::move(next), "Break Links");
}

void VisualScriptCanvas::changeWaypoints(const core::UUID iLink, const size_t iBefore) {
	const auto index = findLinkIndex(iLink);
	const auto* link = m_canvas.findLink(iLink);
	if (!index.has_value() || link == nullptr)
		return;
	auto next = *mp_script;
	auto& points = next.links[*index].waypoints;
	points.clear();
	for (const auto& point: link->waypoints) points.push_back({point.x(), point.y()});
	const char* description = "Move Link Waypoint";
	if (link->waypoints.size() > iBefore)
		description = "Add Link Waypoint";
	else if (link->waypoints.size() < iBefore)
		description = "Remove Link Waypoint";
	setEdit(std::move(next), description);
}

void VisualScriptCanvas::resizeGroup(const core::UUID iGroup) {
	const auto* resized = m_canvas.findGroup(iGroup);
	if (resized == nullptr)
		return;
	auto next = *mp_script;
	for (auto& group: next.groups)
		if (group.id == iGroup)
			group.size = {std::max(g_minGroupSize, std::round(resized->size.x() / g_snap) * g_snap),
						  std::max(g_minGroupSize, std::round(resized->size.y() / g_snap) * g_snap)};
	setEdit(std::move(next), "Resize Group");
}

void VisualScriptCanvas::createLink(const VisualScriptPinRef& iFrom, const VisualScriptPinRef& iTo) {
	auto next = *mp_script;
	const bool exec = iFrom.type == vs::PinType::Exec;
	std::erase_if(next.links, [&](const vs::GraphLink& iLink) -> bool {
		if (exec)
			return iLink.fromNode == iFrom.node && iLink.fromPin == iFrom.pin;
		return iLink.toNode == iTo.node && iLink.toPin == iTo.pin;
	});
	next.links.push_back(
			{.fromNode = iFrom.node, .fromPin = iFrom.pin, .toNode = iTo.node, .toPin = iTo.pin, .waypoints = {}});
	setEdit(std::move(next), "Add Link");
}

void VisualScriptCanvas::finishMove(const math::vec2f iDelta, const std::optional<core::UUID> iGroup) {
	const auto selection = m_canvas.selection();
	auto next = *mp_script;
	const auto isSelected = [&](const core::UUID iId) -> bool {
		return std::ranges::find(selection, iId) != selection.end();
	};
	// With the grid snap the offset already lands the pressed node on the grid; else positions round to g_snap.
	const auto round = [this](const float iValue) -> float {
		return m_snap ? iValue : std::round(iValue / g_snap) * g_snap;
	};
	const std::array snapped{round(iDelta.x()), round(iDelta.y())};
	for (auto& node: next.nodes)
		if (isSelected(node.id))
			node.position = {round(node.position[0] + iDelta.x()), round(node.position[1] + iDelta.y())};
	for (auto& link: next.links)
		if (isSelected(link.fromNode) && isSelected(link.toNode))
			for (auto& [x, y]: link.waypoints) {
				x += snapped[0];
				y += snapped[1];
			}
	std::string description = selection.size() > 1 ? "Move Nodes" : "Move Node";
	for (auto& group: next.groups)
		if (group.id == iGroup) {
			group.position = {round(group.position[0] + iDelta.x()), round(group.position[1] + iDelta.y())};
			description = "Move Group";
		}
	setEdit(std::move(next), std::move(description));
}

void VisualScriptCanvas::insertReroute(const size_t iLink, const math::vec2f& iPoint) {
	auto next = *mp_script;
	const core::UUID id{};
	next.nodes.push_back({.id = id,
						  .type = std::string{vs::g_RerouteNode},
						  .position = {iPoint.x() - vscdetail::g_rerouteSize[0] * 0.5f,
									   iPoint.y() - vscdetail::g_rerouteSize[1] * 0.5f},
						  .values = {}});
	const auto& link = next.links[iLink];
	next.links.push_back(
			{.fromNode = id, .fromPin = "Out", .toNode = link.toNode, .toPin = link.toPin, .waypoints = {}});
	auto& head = next.links[iLink];
	head.toNode = id;
	head.toPin = "In";
	head.waypoints.clear();
	m_pendingSelection = std::vector{id};
	setEdit(std::move(next), "Add Reroute Node");
}

}// namespace owl::nest
