/**
 * @file VisualScriptCanvas.h
 * @author Silmaen
 * @date 27/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <core/UUID.h>
#include <gui/widgets/NodeCanvas.h>
#include <math/vectors.h>
#include <script/visual/VisualScript.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace owl::nest {

/**
 * @brief
 *  Drag and drop payload of a node type dragged from the node library onto the canvas.
 */
inline constexpr auto g_VisualScriptNodePayload = "OWL_VS_NODE";

/**
 * @brief
 *  A pin of a graph node.
 */
struct VisualScriptPinRef {
	/// Owning node.
	core::UUID node{0};
	/// Pin name.
	std::string pin;
	/// Whether it is an output.
	bool output{false};
	/// Carried type.
	script::visual::PinType type{script::visual::PinType::Any};
};

/**
 * @brief
 *  A change of the graph asked by the canvas, applied by the document as one undoable edit.
 */
struct VisualScriptEdit {
	/// The graph after the change.
	script::visual::VisualScript script;
	/// Undo entry text.
	std::string description;
	/// Whether it may merge with the previous edit of the same text.
	bool merge{false};
};

/**
 * @brief
 *  Place of a node and of its pins, in canvas units, from its top-left corner.
 */
struct VisualScriptNodeLayout {
	/// Width and height.
	std::array<float, 2> size{0.f, 0.f};
	/// Height of the title bar.
	float headerHeight{0.f};
	/// Centre of each input pin, in the order of `getNodePins`.
	std::vector<std::array<float, 2>> inputs;
	/// Centre of each output pin, in the order of `getNodePins`.
	std::vector<std::array<float, 2>> outputs;
	/// Left edge and width of the inline value field of each input, width 0 when it has none.
	std::vector<std::array<float, 2>> fields;
};

/**
 * @brief
 *  Width of a text at the canvas base size.
 */
using TextMeasure = std::function<float(std::string_view)>;

/**
 * @brief
 *  Glyph of a palette category: a binding table or a group of built-in nodes.
 * @param[in] iCategory The category.
 * @return The UTF-8 glyph, a generic function glyph for an unknown category.
 */
[[nodiscard]] auto getCategoryGlyph(std::string_view iCategory) -> const char*;

/**
 * @brief
 *  Glyph of a node type, shown in its title bar and in the node library.
 * @param[in] iType The node type.
 * @return A Lucide glyph.
 */
[[nodiscard]] auto getNodeGlyph(const script::visual::NodeType& iType) -> const char*;

/**
 * @brief
 *  Colour of the title bar of a node.
 * @param[in] iScript The graph holding the node.
 * @param[in] iNode The node.
 * @param[in] iType Its type.
 * @return The colour.
 */
[[nodiscard]] auto getNodeColor(const script::visual::VisualScript& iScript, const script::visual::GraphNode& iNode,
								const script::visual::NodeType& iType) -> math::vec4;

/**
 * @brief
 *  Colour of a pin type, also used by its links.
 * @param[in] iType The pin type.
 * @return The colour.
 */
[[nodiscard]] auto getPinColor(script::visual::PinType iType) -> math::vec4;

/**
 * @brief
 *  Glyph of a pin type, beside a variable type or a pin name.
 * @param[in] iType The pin type.
 * @return A Lucide glyph.
 */
[[nodiscard]] auto getPinGlyph(script::visual::PinType iType) -> const char*;

/**
 * @brief
 *  Two-tone icon of a pin type, from the icon bank: section headers and combo entries of the Graph panel.
 * @param[in] iType The pin type.
 * @return The icon name (`vs_type_float`).
 */
[[nodiscard]] auto getPinTypeIcon(script::visual::PinType iType) -> const char*;

/**
 * @brief
 *  Two-tone icon of the family of a node type, from the icon bank.
 * @param[in] iType The node type.
 * @return The icon name (`vs_node_call`).
 */
[[nodiscard]] auto getNodeIcon(const script::visual::NodeType& iType) -> const char*;

/**
 * @brief
 *  Name of a pin type, for the tooltips.
 * @param[in] iType The pin type.
 * @return The name (`number`, `color`).
 */
[[nodiscard]] auto getPinTypeName(script::visual::PinType iType) -> std::string_view;

/**
 * @brief
 *  Title of a node: `Get Position` for `transform.get_position`, `Set climbing` for a variable.
 * @param[in] iNode The node.
 * @param[in] iType Its type.
 * @return The title.
 */
[[nodiscard]] auto getNodeTitle(const script::visual::GraphNode& iNode, const script::visual::NodeType& iType)
		-> std::string;

/**
 * @brief
 *  Line under the title of a node: the binding table, `Event`, `Variable`.
 * @param[in] iType The node type.
 * @return The subtitle, empty when the title says enough.
 */
[[nodiscard]] auto getNodeSubtitle(const script::visual::NodeType& iType) -> std::string;

/**
 * @brief
 *  Place a node and its pins: one row per pin, inputs and outputs aligned row by row.
 * @param[in] iScript The graph holding the node.
 * @param[in] iNode The node.
 * @param[in] iMeasure Text width at the base size.
 * @return The layout.
 */
[[nodiscard]] auto layoutNode(const script::visual::VisualScript& iScript, const script::visual::GraphNode& iNode,
							  const TextMeasure& iMeasure) -> VisualScriptNodeLayout;

/**
 * @brief
 *  What the debugger shows on the graph: breakpoints, the node the game stopped on, the values on the wires.
 */
struct VisualScriptDebugView {
	/// Nodes holding a breakpoint.
	std::set<core::UUID> breakpoints;
	/// Node the game stopped on.
	std::optional<core::UUID> stopped;
	/// Last value of each wire, by the `visual::getProbeKey` of the output it leaves.
	std::map<std::string, std::string> values;
	/// Entries of the wires carrying a table, by the same key: index or field name, then the value as text.
	std::map<std::string, std::vector<std::pair<std::string, std::string>>> entries;
};

/**
 * @brief
 *  Graph view of a visual script: nodes with their title bar and pins, links, inline values of the unlinked inputs.
 *
 * An adapter over `gui::widgets::NodeCanvas`: it rebuilds the canvas from the graph while no gesture runs, draws the
 * nodes, inline fields and debugger marks through the canvas hooks, and turns the canvas callbacks into edits. The
 * graph never changes here: each gesture comes back as a `VisualScriptEdit` (link, move, value) or a request (context
 * menu, link dropped on the background, node dropped from the library) the document acts on. It keeps the selection.
 */
class VisualScriptCanvas final {
public:
	/**
	 * @brief
	 *  What one frame of the canvas asks the document to do.
	 */
	struct Result {
		/// Change of the graph.
		std::optional<VisualScriptEdit> edit;
		/// Whether a right click asks for the context menu.
		bool contextMenu{false};
		/// Node under the right click.
		std::optional<core::UUID> contextNode;
		/// Group whose header is under the right click.
		std::optional<core::UUID> contextGroup;
		/// Pin under the right click.
		std::optional<VisualScriptPinRef> contextPin;
		/// Pin whose link was dropped on the background: the document offers the nodes to link it to.
		std::optional<VisualScriptPinRef> linkDropped;
		/// Node type dropped from the library.
		std::optional<std::string> droppedType;
		/// Canvas position of the mouse.
		std::array<float, 2> mouse{0.f, 0.f};
		/// Whether the canvas used the Delete key (on a link).
		bool deleteUsed{false};
	};

	VisualScriptCanvas(const VisualScriptCanvas&) = delete;

	VisualScriptCanvas(VisualScriptCanvas&&) = delete;

	auto operator=(const VisualScriptCanvas&) -> VisualScriptCanvas& = delete;

	auto operator=(VisualScriptCanvas&&) -> VisualScriptCanvas& = delete;

	/**
	 * @brief
	 *  Default constructor.
	 */
	VisualScriptCanvas();

	~VisualScriptCanvas();

	/**
	 * @brief
	 *  Draw the graph in the remaining space of the current window and handle the gestures.
	 * @param[in] iScript The graph.
	 * @param[in] iDiagnostics Compilation errors, drawn on their nodes.
	 * @return The requests of the frame.
	 */
	auto render(const script::visual::VisualScript& iScript,
				std::span<const script::visual::CompileDiagnostic> iDiagnostics) -> Result;

	/**
	 * @brief
	 *  Selected nodes.
	 * @return Their identifiers.
	 */
	[[nodiscard]] auto getSelection() const -> const std::vector<core::UUID>& { return m_selection; }

	/**
	 * @brief
	 *  Replace the selection.
	 * @param[in] iNodes The nodes to select.
	 */
	void setSelection(std::vector<core::UUID> iNodes) { m_selection = std::move(iNodes); }

	/**
	 * @brief
	 *  Frame every node at the next render.
	 */
	void requestFrameAll() { m_canvas.requestFitToContent(); }

	/**
	 * @brief
	 *  Snap the moved nodes and waypoints to the grid: the one under the mouse lands on it, the others follow.
	 * @param[in] iEnabled Whether the snap is on.
	 */
	void setSnapToGrid(const bool iEnabled) { m_snap = iEnabled; }

	/**
	 * @brief
	 *  Replace what the debugger shows on the graph.
	 * @param[in] iView Breakpoints, stopped node and wire values.
	 */
	void setDebugView(VisualScriptDebugView iView) { m_debug = std::move(iView); }

	/**
	 * @brief
	 *  What the debugger shows on the graph.
	 * @return The debug view.
	 */
	[[nodiscard]] auto getDebugView() const -> const VisualScriptDebugView& { return m_debug; }

	/**
	 * @brief
	 *  Centre the view on a node at the next render.
	 * @param[in] iNode The node.
	 */
	void requestFocus(const core::UUID iNode) { m_canvas.requestFocus(iNode); }

	/**
	 * @brief
	 *  Canvas position at the centre of the view.
	 * @return The position.
	 */
	[[nodiscard]] auto getViewCenter() const -> std::array<float, 2>;

	/**
	 * @brief
	 *  Zoom factor.
	 * @return 1 at the base size.
	 */
	[[nodiscard]] auto getZoom() const -> float { return m_canvas.getZoom(); }

private:
	/// What the frame knows of a node of the graph.
	struct NodeInfo {
		/// The node.
		const script::visual::GraphNode* node{nullptr};
		/// Its type, null when unknown.
		const script::visual::NodeType* type{nullptr};
		/// Its pins.
		script::visual::NodePins pins;
		/// Its layout.
		VisualScriptNodeLayout layout;
		/// Its compilation error, or empty.
		std::string error;
	};

	/// Ends of a link of the graph.
	struct LinkEnds {
		/// Source node.
		core::UUID fromNode{0};
		/// Source pin.
		std::string fromPin;
		/// Destination node.
		core::UUID toNode{0};
		/// Destination pin.
		std::string toPin;
		/// Whether it leaves an execution pin.
		bool exec{false};
	};

	/**
	 * @brief
	 *  Register the callbacks and the drawing hooks of the node canvas.
	 */
	void bindCanvas();

	/**
	 * @brief
	 *  Gather the nodes of the graph, their pins, layout and errors, for the frame.
	 * @param[in] iDiagnostics Compilation errors.
	 */
	void gatherNodes(std::span<const script::visual::CompileDiagnostic> iDiagnostics);

	/**
	 * @brief
	 *  Rebuild the nodes, links and groups of the node canvas from the graph.
	 */
	void syncCanvas();

	/**
	 * @brief
	 *  Append the canvas pins of one side of a node.
	 * @param[in,out] ioNode The canvas node.
	 * @param[in] iInfo The graph node.
	 * @param[in] iOutput Whether to add the outputs.
	 */
	void addCanvasPins(gui::widgets::Node& ioNode, const NodeInfo& iInfo, bool iOutput);

	/**
	 * @brief
	 *  A right click on a node or the background: ask for the context menu, select the node if it is not.
	 * @param[in] iNode The node under the click.
	 */
	void openContextMenu(std::optional<core::UUID> iNode);

	/**
	 * @brief
	 *  Alt + click on a pin: the edit removing its links.
	 * @param[in] iPin The canvas pin.
	 */
	void breakPinLinks(core::UUID iPin);

	/**
	 * @brief
	 *  A waypoint added, moved or removed: the edit giving the link the waypoints of the canvas.
	 * @param[in] iLink The canvas link.
	 * @param[in] iBefore Number of waypoints before the gesture.
	 */
	void changeWaypoints(core::UUID iLink, size_t iBefore);

	/**
	 * @brief
	 *  A group resized by its corner: the edit giving it the size of the canvas, on the grid.
	 * @param[in] iGroup The group.
	 */
	void resizeGroup(core::UUID iGroup);

	/**
	 * @brief
	 *  Index of a link of the canvas in the graph.
	 * @param[in] iLink The canvas link.
	 * @return The index, or empty when the graph no longer holds it.
	 */
	[[nodiscard]] auto findLinkIndex(core::UUID iLink) const -> std::optional<size_t>;

	/**
	 * @brief
	 *  Ask for a change of the graph.
	 * @param[in] iScript The graph after the change.
	 * @param[in] iDescription Undo entry text.
	 * @param[in] iMerge Whether it may merge with the previous edit of the same text.
	 */
	void setEdit(script::visual::VisualScript iScript, std::string iDescription, bool iMerge = false);

	/**
	 * @brief
	 *  A link drawn from pin to pin: the edit adding it, replacing the link it takes the place of.
	 * @param[in] iFrom Output pin.
	 * @param[in] iTo Input pin.
	 */
	void createLink(const VisualScriptPinRef& iFrom, const VisualScriptPinRef& iTo);

	/**
	 * @brief
	 *  End of a move: the edit moving the selection, and the grabbed group.
	 * @param[in] iDelta Offset of the move, canvas units.
	 * @param[in] iGroup Group whose header was dragged.
	 */
	void finishMove(math::vec2f iDelta, std::optional<core::UUID> iGroup);

	/**
	 * @brief
	 *  Cut a value link with a reroute node at a canvas point: the link feeds the node, a new one leaves it.
	 * @param[in] iLink Index of the link.
	 * @param[in] iPoint Canvas point of the node centre.
	 */
	void insertReroute(size_t iLink, const math::vec2f& iPoint);

	/**
	 * @brief
	 *  Draw a node: shadow, body, title bar, border and the debugger marks.
	 * @param[in] iState Where the canvas draws it.
	 * @return True: the node is always drawn here.
	 */
	auto drawNode(const gui::widgets::NodeDrawState& iState) const -> bool;

	/**
	 * @brief
	 *  Draw a node without a title bar: a variable read as a pill with its name, a reroute as a small capsule.
	 * @param[in] iInfo The node.
	 * @param[in] iState Where the canvas draws it.
	 */
	void drawCompactNode(const NodeInfo& iInfo, const gui::widgets::NodeDrawState& iState) const;

	/**
	 * @brief
	 *  Draw the inline value field of an unlinked input, or its value as text at a low zoom.
	 * @param[in] iNode The node.
	 * @param[in] iPin The canvas pin.
	 * @param[in] iLeft Left end of the field at the height of the pin, screen pixels.
	 * @param[in] iWidth Width of the field, pixels.
	 * @param[in] iZoom Zoom of the view.
	 */
	void drawField(core::UUID iNode, core::UUID iPin, const math::vec2f& iLeft, float iWidth, float iZoom);

	/**
	 * @brief
	 *  Draw the value a wire carries, as the debugger last saw it.
	 * @param[in] iLink The canvas link.
	 * @param[in] iFrom Output pin on the screen.
	 * @param[in] iTo Input pin on the screen.
	 * @param[in] iWaypoints Waypoints on the screen.
	 * @param[in] iZoom Zoom of the view.
	 */
	void drawLinkValue(core::UUID iLink, const math::vec2f& iFrom, const math::vec2f& iTo,
					   std::span<const math::vec2f> iWaypoints, float iZoom) const;

	/**
	 * @brief
	 *  Draw the value a wire carries, in a pill at the middle of its curve.
	 * @param[in] iFrom Start of the middle segment on the screen.
	 * @param[in] iTo End of the middle segment on the screen.
	 * @param[in] iValue The value as text.
	 * @param[in] iType Type of the wire.
	 * @param[in] iEntries Entries of a table the wire carries, shown as a grid when the pill is hovered.
	 * @param[in] iZoom Zoom of the view.
	 */
	void drawWireValue(const math::vec2f& iFrom, const math::vec2f& iTo, const std::string& iValue,
					   script::visual::PinType iType, std::span<const std::pair<std::string, std::string>> iEntries,
					   float iZoom) const;

	/**
	 * @brief
	 *  Show the tooltip of a node type over its title bar: name, description and compilation error.
	 * @param[in] iNode The node.
	 * @param[in] iOverHeader Whether the mouse is over the title bar.
	 */
	void showNodeTooltip(core::UUID iNode, bool iOverHeader) const;

	/**
	 * @brief
	 *  Entries of the link menu of the visual script: a reroute node on a value link, a colour on an execution one.
	 * @param[in] iLink The canvas link.
	 * @param[in] iPoint Canvas point the menu was opened at.
	 */
	void extendLinkMenu(core::UUID iLink, const math::vec2f& iPoint);

	/// Node canvas drawing the graph and running the gestures.
	gui::widgets::NodeCanvas m_canvas;
	/// Selected nodes.
	std::vector<core::UUID> m_selection;
	/// Selection set by a gesture of the frame, applied once the canvas has drawn.
	std::optional<std::vector<core::UUID>> m_pendingSelection;
	/// Whether the moved nodes and waypoints snap to the grid.
	bool m_snap{false};
	/// Breakpoints, stopped node and wire values.
	VisualScriptDebugView m_debug;
	/// Graph of the render in progress.
	const script::visual::VisualScript* mp_script{nullptr};
	/// Nodes of the graph, by identifier, for the render in progress.
	std::unordered_map<uint64_t, NodeInfo> m_nodes;
	/// Pins of the canvas, by identifier.
	std::unordered_map<uint64_t, VisualScriptPinRef> m_pins;
	/// Links of the canvas, by identifier.
	std::unordered_map<uint64_t, LinkEnds> m_links;
	/// Requests of the render in progress.
	Result m_result;
};

}// namespace owl::nest
