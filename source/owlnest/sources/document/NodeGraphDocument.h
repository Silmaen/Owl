/**
 * @file NodeGraphDocument.h
 * @author Silmaen
 * @date 24/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "FileDocument.h"
#include "UndoManager.h"
#include "commands/AssetEditCommands.h"
#include "commands/CommandRegistry.h"

#include <gui/widgets/NodeCanvas.h>

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace owl::nest {

class EditorLayer;

/**
 * @brief
 *  Whether the node editors snap their nodes and waypoints to the grid (`EditorSettings::graphSnap`).
 * @param[in] iEditor The editor, or null (no snap).
 * @return True when the snap is on.
 */
[[nodiscard]] auto isGraphSnapOn(const EditorLayer* iEditor) -> bool;

/**
 * @brief
 *  Toolbar toggle of the grid snap of every node editor (`EditorSettings::graphSnap`, kept with the settings).
 * @param[in,out] ioEditor The editor, or null (nothing drawn).
 */
void graphSnapButton(EditorLayer* ioEditor);

/**
 * @brief
 *  Undo manager typed for node-graph edits (nodes, pins, links on a `NodeCanvas`).
 */
using NodeGraphUndoManager = UndoManager<gui::widgets::NodeCanvas>;

/**
 * @brief
 *  Node-graph document (`.owlflow`), the third kind of document alongside Scene and Code.
 *
 * Owns a `gui::widgets::NodeCanvas` and a `NodeGraphUndoManager` typed over it. Subclasses
 * (e.g. a future animation graph / behaviour tree) specialize the canvas
 * contents and the callbacks wired at attach time; this base class handles save/load, dirty
 * tracking and the ImGui window boilerplate.
 *
 * The generic `Document::undoManager()` returns an empty `SceneUndoManager` here — node graph
 * undo goes through the typed `nodeGraphUndoManager()` accessor so panels that know they are
 * editing a node graph can push `UndoCommand<NodeCanvas>` instances without downcasting.
 */
class NodeGraphDocument : public FileDocument, public commands::NodeGraphEditor {
public:
	NodeGraphDocument(const NodeGraphDocument&) = delete;

	NodeGraphDocument(NodeGraphDocument&&) = delete;

	auto operator=(const NodeGraphDocument&) -> NodeGraphDocument& = delete;

	auto operator=(NodeGraphDocument&&) -> NodeGraphDocument& = delete;

	/**
	 * @brief
	 *  Default constructor.
	 */
	NodeGraphDocument();

	~NodeGraphDocument() override;

	// --- Document interface --------------------------------------------------
	/**
	 * @brief
	 *  Document kind.
	 * @return The document type.
	 */
	[[nodiscard]] auto type() const -> DocumentType override { return DocumentType::NodeGraph; }

	/**
	 * @brief
	 *  Tab title displayed in the document tab bar.
	 * @return The display title.
	 */
	[[nodiscard]] auto title() const -> std::string override;

	/**
	 * @brief
	 *  Whether the document has unsaved changes.
	 * @return True when the document is dirty.
	 */
	[[nodiscard]] auto isDirty() const -> bool override;

	/**
	 * @brief
	 *  Called once when the document is attached to the manager.
	 * @param[in] iEditor Owning editor layer.
	 */
	void onAttach(EditorLayer* iEditor) override;

	/**
	 * @brief
	 *  Called once when the document is being removed from the manager.
	 */
	void onDetach() override;

	/**
	 * @brief
	 *  Per-frame update tick.
	 * @param[in] iTimeStep Frame time delta.
	 */
	void onUpdate(const core::Timestep& iTimeStep) override;

	/**
	 * @brief
	 *  Dispatch an input/system event to the document.
	 * @param[in,out] ioEvent The incoming event.
	 */
	void onEvent(event::Event& ioEvent) override;

	/**
	 * @brief
	 *  Render the document's panels in the current ImGui frame.
	 */
	void onImGuiRender() override;

	/**
	 * @brief
	 *  Current content, serialized in the document's file format.
	 * @return The content.
	 */
	[[nodiscard]] auto recoverySnapshot() const -> std::optional<std::string> override;

	/**
	 * @brief
	 *  Replace the content with an autosaved snapshot, keeping the path; the document becomes dirty.
	 * @param[in] iSnapshot The serialized content.
	 * @return True when the snapshot was applied.
	 */
	auto restoreRecoverySnapshot(const std::string& iSnapshot) -> bool override;

	/**
	 * @brief
	 *  The canvas of the graph.
	 * @return The canvas.
	 */
	[[nodiscard]] auto graph() const -> const gui::widgets::NodeCanvas& override { return m_canvas; }

	/**
	 * @brief
	 *  Replace the waypoints of a link; one undo entry.
	 * @param[in] iLink The link.
	 * @param[in] iWaypoints The new waypoints.
	 * @return False when the link does not exist or the waypoints do not change.
	 */
	auto setLinkWaypoints(core::UUID iLink, const std::vector<math::vec2f>& iWaypoints) -> bool override;

	/**
	 * @brief
	 *  Recolour a link; one undo entry.
	 * @param[in] iLink The link.
	 * @param[in] iColor The colour name, empty for the default.
	 * @return False when the link does not exist or the colour does not change.
	 */
	auto setLinkColor(core::UUID iLink, const std::string& iColor) -> bool override;

	// --- Node-graph-specific API ---------------------------------------------
	/**
	 * @brief
	 *  Typed undo manager for `gui::widgets::NodeCanvas` operations.
	 * @return The NodeGraphUndoManager.
	 */
	[[nodiscard]] auto nodeGraphUndoManager() -> NodeGraphUndoManager& { return m_undoManager; }

	/**
	 * @brief
	 *  Const access to the typed undo manager for `gui::widgets::NodeCanvas` operations.
	 * @return The node-graph undo manager.
	 */
	[[nodiscard]] auto nodeGraphUndoManager() const -> const NodeGraphUndoManager& { return m_undoManager; }

	/**
	 * @brief
	 *  The canvas owned by this document. Subclasses fill it on attach.
	 * @return The gui widgets NodeCanvas.
	 */
	[[nodiscard]] auto canvas() -> gui::widgets::NodeCanvas& { return m_canvas; }

	/**
	 * @brief
	 *  Const access to the canvas owned by this document.
	 * @return The node canvas.
	 */
	[[nodiscard]] auto canvas() const -> const gui::widgets::NodeCanvas& { return m_canvas; }

	/**
	 * @brief
	 *  Load a node graph from disk. Returns false on I/O or parse error.
	 * @return True on success, false otherwise.
	 */
	virtual auto loadFromFile(const std::filesystem::path& iPath) -> bool;

	/**
	 * @brief
	 *  True while the user hasn't clicked the tab's close X.
	 * @return True when the object is open.
	 */
	[[nodiscard]] auto isOpen() const -> bool { return m_pOpen; }

	/**
	 * @brief
	 *  Reset the open flag (used by `EditorLayer` after a close is handled or cancelled).
	 */
	void setOpen(const bool iOpen) { m_pOpen = iOpen; }

protected:
	/**
	 * @brief
	 *  The graph as the file holds it.
	 * @return The text of the file.
	 */
	[[nodiscard]] auto fileContent() const -> std::optional<std::string> override;

	/**
	 * @brief
	 *  Remember the saved graph for the dirty flag.
	 * @param[in] iPath The file written.
	 */
	void onSaved(const std::filesystem::path& iPath) override;

	/**
	 * @brief
	 *  Hook for subclasses to install canvas callbacks (called at the end of `onAttach`).
	 */
	virtual void onCanvasReady() {}

	/// Node canvas widget the document edits.
	gui::widgets::NodeCanvas m_canvas;
	/// Per-document undo/redo manager for graph edits.
	NodeGraphUndoManager m_undoManager;
	/// YAML snapshot at last save — used by `isDirty()` for a cheap whole-document comparison.
	std::string m_savedSnapshot;
	/// Editor layer back-pointer (for menus, dialogs, status messages).
	EditorLayer* mp_editorLayer = nullptr;
	/// ImGui close state — set to false by ImGui when the tab's close X is clicked.
	bool m_pOpen = true;

private:
	/**
	 * @brief
	 *  Run a command of this graph, as a gesture of the editor.
	 * @param[in] iName Name of the command.
	 * @param[in] iArgs Its arguments; `path` is added.
	 * @return True when the command ran.
	 */
	auto runCommand(std::string_view iName, commands::CommandArgs iArgs) -> bool;

	/**
	 * @brief
	 *  Context menu of the canvas: delete the node under the cursor, or fit the view to the graph.
	 */
	void renderContextMenu();

	/// Node under the cursor at the last right click, empty on the background.
	std::optional<core::UUID> m_contextNode;
	/// Open the context menu on the next frame.
	bool m_openContextMenu = false;
};

}// namespace owl::nest
