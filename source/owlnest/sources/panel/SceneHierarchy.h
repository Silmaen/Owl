/**
 * @file SceneHierarchy.h
 * @author Silmaen
 * @date 26/12/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <owlgui.h>

#include "../UndoManager.h"
#include "../commands/CommandRegistry.h"
#include "../session/PluginHost.h"
#include "InspectorEditTracker.h"
#include "PluginUiRenderer.h"

#include <optional>
#include <string>
#include <vector>

namespace owl::nest {

class Document;
class EditorLayer;
}// namespace owl::nest

namespace owl::nest::panel {
/**
 * @brief
 *  Class SceneHierarchy.
 */
class SceneHierarchy final {
public:
	SceneHierarchy(const SceneHierarchy&) = default;

	SceneHierarchy(SceneHierarchy&&) = default;

	/**
	 * @brief
	 *  Default copy assignation.
	 * @return this
	 */
	auto operator=(const SceneHierarchy&) -> SceneHierarchy& = default;

	/**
	 * @brief
	 *  Default move assignation.
	 * @return this
	 */
	auto operator=(SceneHierarchy&&) -> SceneHierarchy& = default;

	SceneHierarchy() = default;

	~SceneHierarchy() = default;

	/**
	 * @brief
	 *  Constructor
	 * @param[in] iScene The base scene
	 */
	[[maybe_unused]] explicit SceneHierarchy(const shared<scene::Scene>& iScene);

	/**
	 * @brief
	 *  Define the Scene context.
	 * @param[in] iContext The Scene
	 */
	void setContext(const shared<scene::Scene>& iContext);

	/**
	 * @brief
	 *  Action on Gui Render.
	 */
	void onImGuiRender();

	/**
	 * @brief
	 *  Access to the selected entity.
	 * @return The selected entity
	 */
	[[nodiscard]] auto getSelectedEntity() const -> scene::Entity { return m_selection; }

	/**
	 * @brief
	 *  Check whether an inspector edit is in progress (an edit not recorded yet).
	 * @return True while a component is being edited.
	 */
	[[nodiscard]] auto isEditing() const -> bool { return m_inspector.isEditing(); }

	/**
	 * @brief
	 *  Set the selected entity.
	 * @param[in] iEntity The target entity.
	 */
	void setSelectedEntity(const scene::Entity& iEntity) { m_selection = iEntity; }

	/**
	 * @brief
	 *  Set the undo manager for recording undoable operations.
	 */
	void setUndoManager(SceneUndoManager* iUndoManager) { mp_undoManager = iUndoManager; }

	/**
	 * @brief
	 *  Set the command registry the hierarchy and the inspector menus issue their changes through.
	 * @param[in] iCommands The registry (non-owning, may be null: the changes are then refused).
	 */
	void setCommandRegistry(const commands::CommandRegistry* iCommands) { mp_commands = iCommands; }

	/**
	 * @brief
	 *  Set the Owl Nest plugins whose inspector drawers replace the body of the components they name (non-owning).
	 * @param[in] iPlugins The plugin host, null for none.
	 */
	void setPlugins(session::PluginHost* iPlugins) { mp_plugins = iPlugins; }

	/**
	 * @brief
	 *  The registry bound to the edited scene and its undo manager.
	 * @return The command target (invalid while no scene or undo manager is set).
	 */
	[[nodiscard]] auto getCommandTarget() const -> commands::CommandTarget {
		return {.registry = mp_commands, .scene = m_context, .undo = mp_undoManager};
	}

	/**
	 * @brief
	 *  Track the currently active document so its custom panels can override the scene-based
	 *        rendering when `Document::overridesGlobalPanels()` is true.
	 * @param[in] iDoc Active document (non-owning, may be null when no document is open).
	 */
	void setActiveDocument(Document* iDoc) { mp_activeDocument = iDoc; }

	/**
	 * @brief
	 *  Bind the parent editor layer (used for actions that span documents — e.g. opening
	 *  a `.owltilemap` referenced by a `Tilemap` component in a tab).
	 * @param[in] iParent The editor layer (may be null in tests).
	 */
	void setParentEditor(EditorLayer* iParent) { mp_parentEditor = iParent; }

	/**
	 * @brief
	 *  Name of the component header most recently hovered while the inspector was rendered.
	 *
	 * Cleared on every frame at the start of `onImGuiRender`. Used by `EditorLayer::onContextualHelp`
	 * (F1) to pick the help page that documents the component currently under the mouse.
	 * @return The const std string.
	 */
	[[nodiscard]] static auto lastHoveredComponentName() -> const std::string&;

private:
	/**
	 * @brief
	 *  Render hierarchy.
	 */
	void renderHierarchy();

	/**
	 * @brief
	 *  Render properties.
	 */
	void renderProperties();

	/**
	 * @brief
	 *  Draw the Add entity button and the search field above the tree.
	 */
	void renderHierarchyToolbar();

	/**
	 * @brief
	 *  Draw the entities whose name matches the search, as a flat selectable list.
	 */
	void renderSearchResults();

	/**
	 * @brief
	 *  Draw root entities. Falls back to a flat list when the active `RenderStack` has 0 or 1
	 * layer; otherwise groups roots into a tree node per layer (entities are routed by their
	 * `RendererTag` — untagged ones land under the first layer).
	 */
	void renderRootEntities();

	/**
	 * @brief
	 *  Accept an entity dropped on a layer row and route it to that layer, undoable.
	 * @param[in] iName Name of the layer.
	 */
	void dropEntityOnLayer(const std::string& iName);

	/**
	 * @brief
	 *  Draw the row of the root entities whose renderer tag matches no layer.
	 * @param[in] iUnrouted The unrouted root entities.
	 */
	void renderUnroutedEntities(const std::vector<scene::Entity>& iUnrouted);

	/**
	 * @brief
	 *  Draw the context menu for an entity node.
	 */
	void drawEntityContextMenu(const scene::Entity& iEntity, bool iHasChildren, core::UUID iParentId);

	/**
	 * @brief
	 *  Draw one entity node.
	 * @param[in] iEntity The node to draw.
	 */
	void drawEntityNode(const scene::Entity& iEntity);

	/**
	 * @brief
	 *  Draw the properties of a component.
	 * @param[in,out] iEntity The entity
	 */
	void drawComponents(const scene::Entity& iEntity);
	/// The scene
	shared<scene::Scene> m_context = nullptr;
	/// The selected item
	scene::Entity m_selection;
	/// Text typed in the hierarchy search field; non-empty shows a flat list of the matching entities.
	std::string m_searchFilter;
	/// Entity name when the name field was activated (set while a rename is being typed).
	std::optional<std::string> m_renameBefore;
	/// Turns the property edits into undo steps, serializing only while a component is edited.
	InspectorEditTracker m_inspector;
	/// Undo manager (non-owning, optional).
	SceneUndoManager* mp_undoManager = nullptr;
	/// Command registry (non-owning, optional).
	const commands::CommandRegistry* mp_commands = nullptr;
	/// Owl Nest plugins, for their inspector drawers (non-owning, optional).
	session::PluginHost* mp_plugins = nullptr;
	/// Draws the widgets of the plugin drawers.
	PluginUiRenderer m_pluginUi;
	/// Active document — when it `overridesGlobalPanels()` the panel delegates its content to it.
	Document* mp_activeDocument = nullptr;
	/// Owning editor layer — used for cross-document actions (e.g. opening a referenced asset).
	EditorLayer* mp_parentEditor = nullptr;
};
}// namespace owl::nest::panel
