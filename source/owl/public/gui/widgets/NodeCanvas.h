/**
 * @file NodeCanvas.h
 * @author Silmaen
 * @date 23/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "core/UUID.h"
#include "math/vectors.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace owl::gui::widgets {
/**
 * @brief
 *  Direction of a node pin.
 */
enum struct PinKind : uint8_t {
	Input,///< Connector on the left side of a node.
	Output,///< Connector on the right side of a node.
};

/**
 * @brief
 *  A single connector on a node.
 *
 * `typeTag` is an opaque string owned by the canvas client — use it to
 * categorise pins (e.g. `"scene_entry"`/`"scene_exit"` for a scene graph,
 * `"anim_float"` for an animation graph). The canvas uses it only to veto
 * illegal connections through `setLinkValidator`.
 */
struct NodePin {
	core::UUID id;///< Stable pin identifier.
	std::string label;///< Short text rendered inside the node, near the connector circle.
	std::string typeTag;///< Opaque type tag owned by the client.
	PinKind kind{PinKind::Input};///< Input or output side.
	math::vec4 labelColor{1.0f, 1.0f, 1.0f, 1.0f};///< RGBA colour used to render `label` (default white).
	bool exec{false};///< Drawn as an execution chevron rather than a data circle.
	/// Centre of the connector from the top-left corner of the node, canvas units, or empty for the row placement.
	std::optional<math::vec2f>
			anchor{};// NOLINT(readability-redundant-member-init) lets designated initializers omit it
	bool connector{true};///< False for a row holding only an inline field: nothing to link, nothing drawn.
	float fieldOffset{0.0f};///< Left edge of the inline field from the left side of the node, canvas units.
	float fieldWidth{0.0f};///< Width of the inline field drawn by the pin field renderer, 0 for none.
	/// Text shown while the mouse is over the connector, or empty.
	std::string tooltip{};// NOLINT(readability-redundant-member-init) lets designated initializers omit it
};

/**
 * @brief
 *  A node inside a `NodeCanvas`.
 *
 * `customData` is an opaque payload the caller associates with the node
 * (e.g. the relative scene path for a scene entry). It travels through
 * copy/paste and YAML serialization unchanged.
 */
struct Node {
	core::UUID id;///< Stable node identifier.
	std::string title;///< Text rendered in the header bar.
	math::vec2f position{0.0f, 0.0f};///< Top-left corner in canvas space.
	std::vector<NodePin> inputs;///< Input pins (left side).
	std::vector<NodePin> outputs;///< Output pins (right side).
	std::string customData;///< Opaque YAML blob owned by the caller.
	math::vec4 titleColor{1.0f, 1.0f, 1.0f, 1.0f};///< Overlay colour for the title text (e.g. red for orphans).
	/// `gui::icon` glyph drawn before the title, or empty.
	std::string glyph{};// NOLINT(readability-redundant-member-init) lets designated initializers omit it
	math::vec4 glyphColor{1.0f, 1.0f, 1.0f, 1.0f};///< Colour of the glyph (the kind of the node).
	bool faulty{false};///< Drawn with the red frame of a node in error.
	/// Text shown while the mouse is over the node, or empty.
	std::string tooltip{};// NOLINT(readability-redundant-member-init) lets designated initializers omit it
	float footerHeight{0.0f};///< Height in canvas units below the pins, drawn by the footer renderer.
	math::vec2f size{0.0f, 0.0f};///< Width and height in canvas units, or zero to measure them from the texts.
	float headerHeight{0.0f};///< Height of the title bar in canvas units, or zero for the default one.
};

/**
 * @brief
 *  A frame drawn behind the nodes: moving its header moves the nodes it holds, its bottom-right corner resizes it.
 */
struct NodeGroup {
	core::UUID id;///< Stable group identifier.
	std::string title;///< Text of the header, `Group` when empty.
	math::vec2f position{0.0f, 0.0f};///< Top-left corner in canvas space.
	math::vec2f size{200.0f, 120.0f};///< Width and height in canvas units.
	/// Name of a `getLinkColors` entry, or empty for the default colour.
	std::string color{};// NOLINT(readability-redundant-member-init) lets designated initializers omit it

	/**
	 * @brief
	 *  Whether the group holds a node: its top-left corner inside the frame.
	 * @param[in] iNode The node.
	 * @return True when the corner lies in the frame, edges included.
	 */
	[[nodiscard]] auto holds(const Node& iNode) const -> bool {
		return iNode.position.x() >= position.x() && iNode.position.y() >= position.y() &&
			   iNode.position.x() <= position.x() + size.x() && iNode.position.y() <= position.y() + size.y();
	}
};

/**
 * @brief
 *  Drawing settings of a `NodeCanvas`.
 */
struct NodeCanvasStyle {
	float pinLabelZoom{0.6f};///< The pin labels show above this zoom.
	float linkThickness{2.4f};///< Width of a data link at zoom 1.
	float execLinkThickness{2.4f};///< Width of a link leaving an execution pin at zoom 1.
};

/**
 * @brief
 *  Where a node is drawn this frame, given to the node renderer.
 */
struct NodeDrawState {
	core::UUID id;///< The node.
	math::vec2f min{0.0f, 0.0f};///< Top-left corner in screen pixels.
	math::vec2f max{0.0f, 0.0f};///< Bottom-right corner in screen pixels.
	float zoom{1.0f};///< Zoom of the view.
	bool selected{false};///< Whether the node is selected.
	bool hovered{false};///< Whether the mouse is over the node.
};

/**
 * @brief
 *  An edge between two pins.
 */
struct Link {
	core::UUID id;///< Stable link identifier.
	core::UUID fromPin;///< Output pin on the source node.
	core::UUID toPin;///< Input pin on the destination node.
	std::vector<math::vec2f> waypoints;///< Points the link passes through, in canvas space, from output to input.
	/// Name of a `getLinkColors` entry, or empty for the colour of its output pin.
	std::string color{};// NOLINT(readability-redundant-member-init) lets designated initializers omit it
};

/**
 * @brief
 *  Should the canvas draw pin labels at the given zoom level?
 * @param[in] iZoomFactor Current view zoom (1.0 = native).
 * @return True while the zoom is high enough to make labels readable.
 */
[[nodiscard]] OWL_API auto shouldDrawPinLabels(float iZoomFactor) -> bool;

/**
 * @brief
 *  Should the canvas draw a node's title text at the given zoom level?
 * @param[in] iZoomFactor Current view zoom (1.0 = native).
 * @return True while the zoom is high enough to make the title readable.
 *
 * The node silhouette and connectors are always drawn regardless.
 */
[[nodiscard]] OWL_API auto shouldDrawNodeTitles(float iZoomFactor) -> bool;

/**
 * @brief
 *  A generic node-graph canvas widget.
 *
 * Drawn with the node style of `NodeStyle.h`: one row per pin, inputs and outputs aligned, title bar, pan with the
 * right or middle button, zoom with the wheel while the canvas is under the mouse and no popup is open. The API
 * exposes owl types (`core::UUID`, `math::vec2f`, `math::vec4`) and standard containers.
 *
 * The canvas is **data only**: it never mutates the scene or any business
 * domain. All domain side effects (e.g. creating a teleport trigger when a
 * link is drawn) must happen in the callbacks registered via the
 * `setOn*` methods.
 */
class OWL_API NodeCanvas final {
public:
	NodeCanvas(const NodeCanvas&) = delete;

	NodeCanvas(NodeCanvas&&) = delete;

	auto operator=(const NodeCanvas&) -> NodeCanvas& = delete;

	auto operator=(NodeCanvas&&) -> NodeCanvas& = delete;

	/**
	 * @brief
	 *  Default constructor.
	 */
	NodeCanvas();

	~NodeCanvas();

	// --- Topology ------------------------------------------------------------
	/**
	 * @brief
	 *  Add a node to the canvas.
	 * @param[in] iNode The node to add. A fresh UUID is generated when `iNode.id` is zero.
	 * @return The node's UUID.
	 */
	auto addNode(Node iNode) -> core::UUID;

	/**
	 * @brief
	 *  Remove a node along with every attached link.
	 * @param[in] iId UUID of the node to remove.
	 */
	void removeNode(core::UUID iId);

	/**
	 * @brief
	 *  Append an output pin to an existing node.
	 * @param[in] iNodeId UUID of the target node.
	 * @param[in] iPin The pin to append. A fresh UUID is generated when `iPin.id` is zero.
	 * @return The pin's UUID, or 0 when `iNodeId` is unknown.
	 */
	auto addOutputPin(core::UUID iNodeId, NodePin iPin) -> core::UUID;

	/**
	 * @brief
	 *  Append an input pin to an existing node.
	 * @param[in] iNodeId UUID of the target node.
	 * @param[in] iPin The pin to append. A fresh UUID is generated when `iPin.id` is zero.
	 * @return The pin's UUID, or 0 when `iNodeId` is unknown.
	 */
	auto addInputPin(core::UUID iNodeId, NodePin iPin) -> core::UUID;

	/**
	 * @brief
	 *  Remove an output pin from a node and drop every link connected to it.
	 * @param[in] iNodeId UUID of the owning node.
	 * @param[in] iPinId UUID of the pin to remove.
	 */
	void removeOutputPin(core::UUID iNodeId, core::UUID iPinId);

	/**
	 * @brief
	 *  Remove an input pin from a node and drop every link connected to it.
	 * @param[in] iNodeId UUID of the owning node.
	 * @param[in] iPinId UUID of the pin to remove.
	 */
	void removeInputPin(core::UUID iNodeId, core::UUID iPinId);

	/**
	 * @brief
	 *  Add a link between two pins.
	 * @param[in] iFromPin UUID of the source (output) pin.
	 * @param[in] iToPin UUID of the destination (input) pin.
	 * @param[in] iWaypoints Points the link passes through, in canvas space.
	 * @return The new link's UUID.
	 */
	auto addLink(core::UUID iFromPin, core::UUID iToPin, std::vector<math::vec2f> iWaypoints = {}) -> core::UUID;

	/**
	 * @brief
	 *  Add a link as it is, keeping its identifier, waypoints and colour.
	 * @param[in] iLink The link. A fresh UUID is generated when `iLink.id` is zero.
	 * @return The link's UUID.
	 */
	auto addLink(Link iLink) -> core::UUID;

	/**
	 * @brief
	 *  Replace the waypoints of a link.
	 * @param[in] iId UUID of the link.
	 * @param[in] iWaypoints Points the link passes through, in canvas space.
	 * @return False when the link is unknown.
	 */
	auto setLinkWaypoints(core::UUID iId, std::vector<math::vec2f> iWaypoints) -> bool;

	/**
	 * @brief
	 *  Set the colour of a link.
	 * @param[in] iId Link identifier.
	 * @param[in] iColor Name of a `getLinkColors` entry, or empty for the default colour.
	 * @return False when no link has that identifier.
	 */
	auto setLinkColor(core::UUID iId, const std::string& iColor) -> bool;

	/**
	 * @brief
	 *  Remove a link by id.
	 * @param[in] iId UUID of the link to remove.
	 */
	void removeLink(core::UUID iId);

	/**
	 * @brief
	 *  Clear every node, link and group.
	 */
	void clear();

	/**
	 * @brief
	 *  Add a group, drawn behind the links and nodes.
	 * @param[in] iGroup The group. A fresh UUID is generated when `iGroup.id` is zero.
	 * @return The group's UUID.
	 */
	auto addGroup(NodeGroup iGroup) -> core::UUID;

	/**
	 * @brief
	 *  Remove a group; the nodes it holds stay.
	 * @param[in] iId UUID of the group.
	 */
	void removeGroup(core::UUID iId);

	/**
	 * @brief
	 *  Lookup a group by id.
	 * @param[in] iId UUID of the group.
	 * @return Pointer to the group, or nullptr when not found.
	 */
	[[nodiscard]] auto findGroup(core::UUID iId) const -> const NodeGroup*;

	/**
	 * @brief
	 *  Access the group list, in drawing order.
	 * @return The vector of groups.
	 */
	[[nodiscard]] auto groups() const noexcept -> const std::vector<NodeGroup>& { return m_groups; }

	/**
	 * @brief
	 *  Access the full node list (stable references within one frame).
	 * @return The vector of nodes.
	 */
	[[nodiscard]] auto nodes() const noexcept -> const std::vector<Node>& { return m_nodes; }

	/**
	 * @brief
	 *  Access the full link list.
	 * @return The vector of links.
	 */
	[[nodiscard]] auto links() const noexcept -> const std::vector<Link>& { return m_links; }

	/**
	 * @brief
	 *  Compute a node's bounding box from its title + pin labels using the live ImGui font.
	 *
	 * Must be called from inside an ImGui frame (uses `ImGui::CalcTextSize`).
	 * @param[in] iNode The node to measure (does not need to be on a canvas).
	 * @return Width and height in pixels matching the node's render size.
	 */
	[[nodiscard]] static auto measureNode(const Node& iNode) -> math::vec2f;

	/**
	 * @brief
	 *  Lookup a node by id.
	 * @param[in] iId UUID of the node to find.
	 * @return Pointer to the node, or nullptr when not found.
	 */
	[[nodiscard]] auto findNode(core::UUID iId) -> Node*;

	/**
	 * @brief
	 *  Lookup a node by id (const).
	 * @param[in] iId UUID of the node to find.
	 * @return Pointer to the node, or nullptr when not found.
	 */
	[[nodiscard]] auto findNode(core::UUID iId) const -> const Node*;

	/**
	 * @brief
	 *  Lookup a link by id.
	 * @param[in] iId UUID of the link to find.
	 * @return Pointer to the link, or nullptr when not found.
	 */
	[[nodiscard]] auto findLink(core::UUID iId) const -> const Link*;

	/**
	 * @brief
	 *  Find the node that owns `iPinId` (either input or output).
	 * @param[in] iPinId UUID of the pin to look up.
	 * @return Pointer to the owning node, or nullptr when unknown.
	 */
	[[nodiscard]] auto findNodeByPin(core::UUID iPinId) const -> const Node*;

	// --- Selection -----------------------------------------------------------
	/**
	 * @brief
	 *  Replace the current selection.
	 * @param[in] iNodeIds The UUIDs to select. Identifiers not in the canvas are ignored.
	 */
	void setSelection(std::span<const core::UUID> iNodeIds);

	/**
	 * @brief
	 *  Current selection snapshot.
	 * @return The UUIDs of the selected nodes.
	 */
	[[nodiscard]] auto selection() const -> std::vector<core::UUID>;

	// --- Callbacks -----------------------------------------------------------
	/**
	 * @brief
	 *  Set the validator that may veto a link creation between two pins.
	 * @param[in] iValidator Predicate `(iFromPin, iToPin) -> bool`. Default: always allow.
	 */
	void setLinkValidator(std::function<bool(core::UUID iFromPin, core::UUID iToPin)> iValidator);

	/**
	 * @brief
	 *  Set the callback fired after a user-drawn link has been accepted.
	 * @param[in] iCb Callback `(iLinkId, iFromPin, iToPin) -> void`.
	 */
	void setOnLinkCreated(std::function<void(core::UUID iLinkId, core::UUID iFromPin, core::UUID iToPin)> iCb);

	/**
	 * @brief
	 *  Set the callback fired when the user deletes a link (via keyboard or context menu).
	 * @param[in] iCb Callback `(iLinkId) -> void`.
	 */
	void setOnLinkDeleted(std::function<void(core::UUID iLinkId)> iCb);

	/**
	 * @brief
	 *  Set the callback fired when the user inserts, moves or deletes a waypoint of a link.
	 *
	 * **Add Waypoint** of the link menu (right click on a link) inserts one at the cursor, a left drag moves one,
	 * Delete over one removes it. The link
	 * already holds its new waypoints when the callback runs; a move fires once, on release.
	 * @param[in] iCb Callback `(iLinkId, iBefore) -> void`, with the waypoints before the gesture.
	 */
	void
	setOnLinkWaypointsChanged(std::function<void(core::UUID iLinkId, const std::vector<math::vec2f>& iBefore)> iCb);

	/**
	 * @brief
	 *  Let the link menu (right click on a link) give the links a colour of `getLinkColors`.
	 *
	 * A coloured link draws its pins in its colour; they take back their own colour once the link is gone.
	 * @param[in] iEnabled Whether the menu offers the colours (off by default: links typed by their pins keep them).
	 */
	void setLinkColorsEnabled(bool iEnabled);

	/**
	 * @brief
	 *  Snap the moved nodes and waypoints to the grid (`snapToNodeGrid`).
	 *
	 * The node under the mouse lands on the grid, the other selected nodes keep their place relative to it.
	 * @param[in] iEnabled Whether the snap is on (off by default).
	 */
	void setSnapToGrid(bool iEnabled);

	/**
	 * @brief
	 *  Set the callback fired when the user gives a link another colour.
	 *
	 * The link already holds its new colour when the callback runs.
	 * @param[in] iCb Callback `(iLinkId, iBefore) -> void`, with the colour name before the change.
	 */
	void setOnLinkColorChanged(std::function<void(core::UUID iLinkId, const std::string& iBefore)> iCb);

	/**
	 * @brief
	 *  Set the callback fired when the user drags a node to a new position.
	 * @param[in] iCb Callback `(iNodeId, iNewPosition) -> void`.
	 */
	void setOnNodeMoved(std::function<void(core::UUID iNodeId, math::vec2f iNewPosition)> iCb);

	/**
	 * @brief
	 *  Set the callback fired when the user single-clicks a node.
	 * @param[in] iCb Callback `(iNodeId) -> void`.
	 */
	void setOnNodeSelected(std::function<void(core::UUID iNodeId)> iCb);

	/**
	 * @brief
	 *  Set the callback fired when the user double-clicks a node (two clicks within 300 ms).
	 * @param[in] iCb Callback `(iNodeId) -> void`.
	 */
	void setOnNodeDoubleClicked(std::function<void(core::UUID iNodeId)> iCb);

	/**
	 * @brief
	 *  Set the callback fired when the user right-clicks on the canvas.
	 * @param[in] iCb Callback `(iNodeUnderCursor) -> void`. The optional is set when a
	 * specific node was hit.
	 */
	void setOnContextMenu(std::function<void(std::optional<core::UUID> iNodeUnderCursor)> iCb);

	/**
	 * @brief
	 *  Set the function drawing the footer of the nodes that have one (`Node::footerHeight`), called while the canvas
	 *  draws, for the footers on screen only.
	 * @param[in] iRenderer Function `(iNodeId, iMin, iMax, iZoom) -> void`: the footer rectangle in screen pixels and
	 *  the zoom of the view; it draws into the window draw list.
	 */
	void setNodeFooterRenderer(
			std::function<void(core::UUID iNodeId, math::vec2f iMin, math::vec2f iMax, float iZoom)> iRenderer);

	/**
	 * @brief
	 *  Set the callback fired once when a move of the selection ends, after the drag went past the threshold.
	 *
	 * When set, it replaces the `setOnLinkWaypointsChanged` calls for the links the move carried along: the client
	 * applies the whole move from the offset. The nodes, waypoints and group already stand at their new place.
	 * @param[in] iCb Callback `(iDelta, iGroup) -> void`: the offset of the move in canvas units, and the group whose
	 *  header was dragged, if any.
	 */
	void setOnMoveFinished(std::function<void(math::vec2f iDelta, std::optional<core::UUID> iGroup)> iCb);

	/**
	 * @brief
	 *  Set the callback fired when the user resizes a group by its bottom-right corner, on release.
	 * @param[in] iCb Callback `(iGroupId, iBefore) -> void`, with the size before the gesture.
	 */
	void setOnGroupResized(std::function<void(core::UUID iGroupId, math::vec2f iBefore)> iCb);

	/**
	 * @brief
	 *  Set the callback fired when the user right-clicks the header of a group, away from any node.
	 * @param[in] iCb Callback `(iGroupId) -> void`. Without it, the click goes to `setOnContextMenu`.
	 */
	void setOnGroupContextMenu(std::function<void(core::UUID iGroupId)> iCb);

	/**
	 * @brief
	 *  Set the callback fired when a link dragged from a pin is released over the empty canvas.
	 * @param[in] iCb Callback `(iPinId) -> void`, with the pin the link started from.
	 */
	void setOnLinkDropped(std::function<void(core::UUID iPinId)> iCb);

	/**
	 * @brief
	 *  Let Alt + click on a pin break every link of the pin, and set the callback then fired.
	 *
	 * The links are already gone when the callback runs. Without it, Alt + click on a pin starts a link.
	 * @param[in] iCb Callback `(iPinId) -> void`.
	 */
	void setOnPinLinksBroken(std::function<void(core::UUID iPinId)> iCb);

	/**
	 * @brief
	 *  Set the function drawing a node in place of the default frame and title, called for the nodes on screen.
	 *
	 * The canvas still draws the pins, the inline fields and the footer over it.
	 * @param[in] iRenderer Function `(iState) -> bool`: true when it drew the node, false to let the canvas draw the
	 *  default frame. It draws into the window draw list.
	 */
	void setNodeRenderer(std::function<bool(const NodeDrawState& iState)> iRenderer);

	/**
	 * @brief
	 *  Set the function drawing the inline field of the pins that have one (`NodePin::fieldWidth`), for the nodes on
	 *  screen; it may submit ImGui widgets, and the canvas ignores the clicks and the wheel over them.
	 * @param[in] iRenderer Function `(iNodeId, iPinId, iLeft, iWidth, iZoom) -> void`: the left end of the field at the
	 *  height of the pin row, in screen pixels, its width in pixels and the zoom of the view.
	 */
	void setPinFieldRenderer(
			std::function<void(core::UUID iNodeId, core::UUID iPinId, math::vec2f iLeft, float iWidth, float iZoom)>
					iRenderer);

	/**
	 * @brief
	 *  Set the function drawing over each link once it is drawn (a value it carries, a marker).
	 * @param[in] iRenderer Function `(iLinkId, iFrom, iTo, iWaypoints, iZoom) -> void`: the output and input pins and
	 *  the waypoints in screen pixels, and the zoom of the view.
	 */
	void setLinkOverlayRenderer(std::function<void(core::UUID iLinkId, math::vec2f iFrom, math::vec2f iTo,
												   std::span<const math::vec2f> iWaypoints, float iZoom)>
										iRenderer);

	/**
	 * @brief
	 *  Set the function showing the tooltip of a node while the mouse rests on it, away from its pins and widgets.
	 *
	 * Used for the nodes without a `Node::tooltip`.
	 * @param[in] iRenderer Function `(iNodeId, iOverHeader) -> void`: whether the mouse is over the title bar. It opens
	 *  its own tooltip.
	 */
	void setNodeTooltipRenderer(std::function<void(core::UUID iNodeId, bool iOverHeader)> iRenderer);

	/**
	 * @brief
	 *  Set the function adding entries to the link menu (right click on a link), after **Add Waypoint** and the
	 *  colours, before **Delete Link**.
	 * @param[in] iRenderer Function `(iLinkId, iPoint) -> void`, with the canvas point the menu was opened at; it
	 *  draws menu items inside the open popup.
	 */
	void setLinkMenuExtension(std::function<void(core::UUID iLinkId, math::vec2f iPoint)> iRenderer);

	/**
	 * @brief
	 *  Replace the drawing settings.
	 * @param[in] iStyle The settings.
	 */
	void setStyle(const NodeCanvasStyle& iStyle);

	// --- Rendering -----------------------------------------------------------
	/**
	 * @brief
	 *  Draw the canvas inside the current ImGui window.
	 */
	void onRender();

	/**
	 * @brief
	 *  Enable or disable user edits (still rendered, but ignores input).
	 * @param[in] iEnabled True to allow edits, false to render the canvas as read-only.
	 */
	void setEnabled(bool iEnabled);

	/**
	 * @brief
	 *  Mouse position in canvas space, as of the last `onRender()` call.
	 * @return The position, in the coordinates of `Node::position`.
	 */
	[[nodiscard]] auto getMouseCanvasPosition() const -> math::vec2f;

	/**
	 * @brief
	 *  Request that the next `onRender()` call zoom + pan the view so every node fits.
	 *
	 * Single-shot: the canvas resets the request once handled.
	 */
	void requestFitToContent();

	/**
	 * @brief
	 *  Request that the next `onRender()` call centre the view on a node.
	 * @param[in] iNodeId The node; an unknown one leaves the view as it is.
	 */
	void requestFocus(core::UUID iNodeId);

	/**
	 * @brief
	 *  Canvas position at the centre of the view, as of the last `onRender()` call.
	 * @return The position, in the coordinates of `Node::position`.
	 */
	[[nodiscard]] auto getViewCenter() const -> math::vec2f;

	/**
	 * @brief
	 *  Zoom factor of the view.
	 * @return 1 at the base size.
	 */
	[[nodiscard]] auto getZoom() const -> float;

	/**
	 * @brief
	 *  Pin under the mouse, as of the last `onRender()` call (also inside its callbacks).
	 * @return The pin's UUID, or empty when the mouse is away from every connector.
	 */
	[[nodiscard]] auto getHoveredPin() const -> std::optional<core::UUID>;

	/**
	 * @brief
	 *  Whether a gesture (pan, move, link drag, selection rectangle, resize) is in progress.
	 * @return True between the press and the release of the gesture.
	 */
	[[nodiscard]] auto isInteracting() const -> bool;

	/**
	 * @brief
	 *  Whether the last `onRender()` call used the Delete key on a link or a waypoint.
	 * @return True when the key removed one; the client then leaves the selected nodes alone.
	 */
	[[nodiscard]] auto usedDeleteKey() const -> bool;

private:
	struct Impl;
	uniq<Impl> mp_impl;

	std::vector<Node> m_nodes;
	std::vector<Link> m_links;
	std::vector<NodeGroup> m_groups;
};

}// namespace owl::gui::widgets
