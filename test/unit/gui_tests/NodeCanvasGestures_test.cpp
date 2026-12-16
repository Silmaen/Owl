/**
 * @file NodeCanvasGestures_test.cpp
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "testHelper.h"

#include "gui/widgets/NodeCanvas.h"

#include <core/Log.h>
#include <core/Macros.h>
#include <gui/UiLayer.h>

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wreserved-identifier")
#include <imgui.h>
OWL_DIAG_POP

#include <cstdint>
#include <optional>
#include <span>
#include <utility>

using namespace owl;
using namespace owl::gui::widgets;

namespace {

// A headless ImGui context drawing one window that fills the display, with the canvas inside.
class CanvasFrames final {
public:
	CanvasFrames(const CanvasFrames&) = delete;
	CanvasFrames(CanvasFrames&&) = delete;
	auto operator=(const CanvasFrames&) -> CanvasFrames& = delete;
	auto operator=(CanvasFrames&&) -> CanvasFrames& = delete;

	CanvasFrames() {
		core::Log::init(core::Log::Level::Off);
		m_layer.disableApp();
		m_layer.onAttach();
		auto& io = ImGui::GetIO();
		io.IniFilename = nullptr;
		io.ConfigInputTrickleEventQueue = false;
	}

	~CanvasFrames() {
		m_layer.onDetach();
		core::Log::invalidate();
	}

	// Screen position of a canvas point, for the default view (offset 40, zoom 1) of a canvas at the window padding.
	[[nodiscard]] static auto screen(const math::vec2f& iCanvas) -> ImVec2 {
		return {g_origin + 40.f + iCanvas.x(), g_origin + 40.f + iCanvas.y()};
	}

	void frame(NodeCanvas& ioCanvas, const math::vec2f& iMouse, const bool iDown, const bool iAlt = false) {
		auto& io = ImGui::GetIO();
		const auto at = screen(iMouse);
		io.AddKeyEvent(ImGuiMod_Alt, iAlt);
		io.AddMousePosEvent(at.x, at.y);
		io.AddMouseButtonEvent(ImGuiMouseButton_Left, iDown);
		m_layer.begin();
		ImGui::SetNextWindowPos({0.f, 0.f});
		ImGui::SetNextWindowSize(io.DisplaySize);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {g_origin, g_origin});
		ImGui::Begin("##canvasTest", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove);
		ImGui::PopStyleVar();
		ioCanvas.onRender();
		ImGui::End();
		m_layer.end();
	}

	// Press at a point, drag to another, release there.
	void drag(NodeCanvas& ioCanvas, const math::vec2f& iFrom, const math::vec2f& iTo, const bool iAlt = false) {
		frame(ioCanvas, iFrom, false, iAlt);
		frame(ioCanvas, iFrom, false, iAlt);
		frame(ioCanvas, iFrom, true, iAlt);
		frame(ioCanvas, (iFrom + iTo) * 0.5f, true, iAlt);
		frame(ioCanvas, iTo, true, iAlt);
		frame(ioCanvas, iTo, false, iAlt);
	}

private:
	static constexpr float g_origin = 8.f;
	/// Owner of the ImGui context, as in the editor.
	gui::UiLayer m_layer;
};

auto boxNode(const math::vec2f& iPosition) -> Node {
	return {.id = core::UUID{},
			.title = "Box",
			.position = iPosition,
			.inputs = {{.id = core::UUID{},
						.label = "In",
						.typeTag = {},
						.kind = PinKind::Input,
						.anchor = math::vec2f{10.f, 50.f},
						.fieldOffset = 30.f,
						.fieldWidth = 60.f}},
			.outputs = {{.id = core::UUID{},
						 .label = "Out",
						 .typeTag = {},
						 .kind = PinKind::Output,
						 .anchor = math::vec2f{150.f, 50.f}}},
			.customData = {},
			.size = {160.f, 80.f}};
}

}// namespace

TEST(NodeCanvasGestures, MoveFinishedReportsTheOffsetOnce) {
	CanvasFrames frames;
	NodeCanvas canvas;
	const auto node = canvas.addNode(boxNode({100.f, 100.f}));
	int finished = 0;
	math::vec2f delta{0.f, 0.f};
	std::optional<core::UUID> group;
	canvas.setOnMoveFinished([&](const math::vec2f iDelta, const std::optional<core::UUID> iGroup) -> void {
		++finished;
		delta = iDelta;
		group = iGroup;
	});
	frames.drag(canvas, {150.f, 110.f}, {200.f, 130.f});
	EXPECT_EQ(finished, 1);
	EXPECT_FLOAT_EQ(delta.x(), 50.f);
	EXPECT_FLOAT_EQ(delta.y(), 20.f);
	EXPECT_FALSE(group.has_value());
	EXPECT_FLOAT_EQ(canvas.findNode(node)->position.x(), 150.f);
	EXPECT_FALSE(canvas.isInteracting());
}

TEST(NodeCanvasGestures, GroupHeaderMovesTheNodesItHolds) {
	CanvasFrames frames;
	NodeCanvas canvas;
	const auto node = canvas.addNode(boxNode({100.f, 100.f}));
	const auto outside = canvas.addNode(boxNode({600.f, 100.f}));
	const auto groupId =
			canvas.addGroup({.id = core::UUID{}, .title = "G", .position = {0.f, 0.f}, .size = {400.f, 300.f}});
	std::optional<core::UUID> group;
	canvas.setOnMoveFinished([&](math::vec2f, const std::optional<core::UUID> iGroup) -> void { group = iGroup; });
	frames.drag(canvas, {20.f, 10.f}, {50.f, 50.f});
	EXPECT_EQ(group, std::optional{groupId});
	EXPECT_FLOAT_EQ(canvas.findGroup(groupId)->position.x(), 30.f);
	EXPECT_FLOAT_EQ(canvas.findNode(node)->position.y(), 140.f);
	EXPECT_FLOAT_EQ(canvas.findNode(outside)->position.x(), 600.f);
	const auto selection = canvas.selection();
	ASSERT_EQ(selection.size(), 1u);
	EXPECT_EQ(selection.front(), node);
}

TEST(NodeCanvasGestures, GroupCornerResizesTheGroup) {
	CanvasFrames frames;
	NodeCanvas canvas;
	const auto groupId =
			canvas.addGroup({.id = core::UUID{}, .title = {}, .position = {0.f, 0.f}, .size = {200.f, 150.f}});
	std::optional<math::vec2f> before;
	canvas.setOnGroupResized([&](core::UUID, const math::vec2f iBefore) -> void { before = iBefore; });
	frames.drag(canvas, {197.f, 147.f}, {247.f, 177.f});
	ASSERT_TRUE(before.has_value());
	EXPECT_FLOAT_EQ(before->x(), 200.f);
	EXPECT_FLOAT_EQ(canvas.findGroup(groupId)->size.x(), 250.f);
	EXPECT_FLOAT_EQ(canvas.findGroup(groupId)->size.y(), 180.f);
}

TEST(NodeCanvasGestures, HooksDrawTheNodesFieldsAndLinks) {
	CanvasFrames frames;
	NodeCanvas canvas;
	auto first = boxNode({0.f, 0.f});
	const auto out = first.outputs.front().id;
	auto second = boxNode({300.f, 0.f});
	const auto in = second.inputs.front().id;
	const auto firstId = canvas.addNode(std::move(first));
	canvas.addNode(std::move(second));
	const auto link = canvas.addLink(out, in);
	int nodes = 0;
	int fields = 0;
	float fieldWidth = 0.f;
	std::optional<core::UUID> overlay;
	canvas.setNodeRenderer([&](const NodeDrawState& iState) -> bool {
		++nodes;
		return iState.id == firstId;
	});
	canvas.setPinFieldRenderer([&](core::UUID, core::UUID, math::vec2f, const float iWidth, float) -> void {
		++fields;
		fieldWidth = iWidth;
	});
	canvas.setLinkOverlayRenderer([&](const core::UUID iLink, math::vec2f, math::vec2f, std::span<const math::vec2f>,
									  float) -> void { overlay = iLink; });
	frames.frame(canvas, {700.f, 500.f}, false);
	EXPECT_EQ(nodes, 2);
	// The second node is linked on its input, but the field stays: the client decides by `fieldWidth`.
	EXPECT_EQ(fields, 2);
	EXPECT_FLOAT_EQ(fieldWidth, 60.f);
	EXPECT_EQ(overlay, std::optional{link});
}

TEST(NodeCanvasGestures, AnchoredPinIsHoveredAndDroppedLinkReported) {
	CanvasFrames frames;
	NodeCanvas canvas;
	auto node = boxNode({0.f, 0.f});
	const auto out = node.outputs.front().id;
	canvas.addNode(std::move(node));
	frames.frame(canvas, {150.f, 50.f}, false);
	frames.frame(canvas, {150.f, 50.f}, false);
	EXPECT_EQ(canvas.getHoveredPin(), std::optional{out});
	std::optional<core::UUID> dropped;
	canvas.setOnLinkDropped([&](const core::UUID iPin) -> void { dropped = iPin; });
	frames.drag(canvas, {150.f, 50.f}, {400.f, 300.f});
	EXPECT_EQ(dropped, std::optional{out});
	EXPECT_TRUE(canvas.links().empty());
}

TEST(NodeCanvasGestures, AltClickOnAPinBreaksItsLinks) {
	CanvasFrames frames;
	NodeCanvas canvas;
	auto first = boxNode({0.f, 0.f});
	const auto out = first.outputs.front().id;
	auto second = boxNode({300.f, 0.f});
	canvas.addLink(out, second.inputs.front().id);
	canvas.addNode(std::move(first));
	canvas.addNode(std::move(second));
	std::optional<core::UUID> broken;
	canvas.setOnPinLinksBroken([&](const core::UUID iPin) -> void { broken = iPin; });
	frames.drag(canvas, {150.f, 50.f}, {150.f, 50.f}, true);
	EXPECT_EQ(broken, std::optional{out});
	EXPECT_TRUE(canvas.links().empty());
}

TEST(NodeCanvasGestures, FocusCentresTheView) {
	CanvasFrames frames;
	NodeCanvas canvas;
	const auto node = canvas.addNode(boxNode({1000.f, 1000.f}));
	canvas.requestFocus(node);
	frames.frame(canvas, {0.f, 0.f}, false);
	const auto center = canvas.getViewCenter();
	EXPECT_NEAR(center.x(), 1080.f, 1.f);
	EXPECT_NEAR(center.y(), 1040.f, 1.f);
}
