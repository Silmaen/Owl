/**
 * @file ContentBrowser.h
 * @author Silmaen
 * @date 10/01/2023
 * Copyright (c) 2023 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "../commands/CommandRegistry.h"
#include "AssetThumbnails.h"
#include "BrowserFilter.h"

#include <data/assets/pack/GameExporter.h>
#include <owlgui.h>

#include <atomic>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace owl::nest::panel {
/**
 * @brief
 *  Class ContentBrowser.
 */
class ContentBrowser {
public:
	/**
	 * @brief
	 *  Text of the Lua script **New Lua Script** creates: one property and the lifecycle hooks.
	 * @return The script text.
	 */
	[[nodiscard]] static auto starterLuaScript() -> std::string_view;

	ContentBrowser(const ContentBrowser&) = delete;

	ContentBrowser(ContentBrowser&&) = delete;

	auto operator=(const ContentBrowser&) -> ContentBrowser& = delete;

	auto operator=(ContentBrowser&&) -> ContentBrowser& = delete;

	/**
	 * @brief
	 *  Default constructor.
	 */
	ContentBrowser();

	~ContentBrowser() = default;

	/**
	 * @brief
	 *  The render command.
	 */
	void onImGuiRender();

	/**
	 * @brief
	 *  Render the pending scene or prefab preview; call once per frame before the viewports.
	 */
	void onUpdate() { m_previews.onUpdate(); }

	/**
	 * @brief
	 *  Previews of the folder shown that are ready, and to make in all.
	 * @return Ready and total counts.
	 */
	[[nodiscard]] auto getPreviewProgress() const -> std::pair<size_t, size_t> { return m_previews.getProgress(); }

	/**
	 * @brief
	 *  Show the folder of a file, the file selected, from the asset root that holds it.
	 * @param[in] iPath The file, absolute.
	 */
	void reveal(const std::filesystem::path& iPath);

	/**
	 * @brief
	 *  Asset root shown, the base of the paths the browser drags.
	 * @return The root folder.
	 */
	[[nodiscard]] auto getRootPath() const -> const std::filesystem::path& { return m_currentRootPath; }

	/**
	 * @brief
	 *  Detach the content browser from the editor.
	 */
	void detach();

	/**
	 * @brief
	 *  Attach the content browser to the editor.
	 */
	void attach();

	/**
	 * @brief
	 *  Handle files dropped from the OS.
	 * @param[in] iPaths The dropped file paths.
	 */
	void handleFileDrop(const std::vector<std::filesystem::path>& iPaths);

	/**
	 * @brief
	 *  Copy files and folders into a folder of the project (`asset.copy_in`, undoable); when some of them replace a
	 *  file or folder of the same name, ask first.
	 * @param[in] iSources The files and folders to copy.
	 * @param[in] iFolder The destination folder.
	 */
	void importPaths(const std::vector<std::filesystem::path>& iSources, const std::filesystem::path& iFolder);

	/**
	 * @brief
	 *  Set a callback invoked when a scene file is double-clicked.
	 * @param[in] iCallback Function taking the scene file path.
	 */
	void setSceneOpenCallback(std::function<void(const std::filesystem::path&)> iCallback) {
		m_sceneOpenCallback = std::move(iCallback);
	}

	/**
	 * @brief
	 *  Show every file, the build products of the shaders, the engine logos and the assets of Owl Nest included.
	 * @param[in] iShowAll The *Show All Files* editor setting.
	 */
	void setShowAllFiles(bool iShowAll);

	/**
	 * @brief
	 *  Set the callback giving the export settings of the open project, read by the *Packaged* filter.
	 * @param[in] iCallback Function returning the settings, nullopt without a project.
	 */
	void setPackageSettingsCallback(std::function<std::optional<data::assets::pack::ExportSettings>()> iCallback) {
		m_packageSettingsCallback = std::move(iCallback);
	}

	/**
	 * @brief
	 *  Set a callback invoked when a code / text file is double-clicked
	 * (`.lua`, `.py`, `.cpp`, `.yml`, `.json`, `.md`, `.svg`, etc.).
	 * @param[in] iCallback Function taking the file path.
	 */
	void setCodeOpenCallback(std::function<void(const std::filesystem::path&)> iCallback) {
		m_codeOpenCallback = std::move(iCallback);
	}

	/**
	 * @brief
	 *  Set a callback invoked when a node-graph file (`.owlflow`) is double-clicked.
	 * @param[in] iCallback Function taking the node-graph file path.
	 */
	void setNodeGraphOpenCallback(std::function<void(const std::filesystem::path&)> iCallback) {
		m_nodeGraphOpenCallback = std::move(iCallback);
	}

	/**
	 * @brief
	 *  Set a callback invoked when an animation clip (`.owlanim`) is double-clicked.
	 * @param[in] iCallback Function taking the animation clip file path.
	 */
	void setAnimationOpenCallback(std::function<void(const std::filesystem::path&)> iCallback) {
		m_animationOpenCallback = std::move(iCallback);
	}

	/**
	 * @brief
	 *  Set a callback invoked when a tilemap asset (`.owltilemap`) is double-clicked.
	 * @param[in] iCallback Function taking the tilemap asset file path.
	 */
	void setTilemapOpenCallback(std::function<void(const std::filesystem::path&)> iCallback) {
		m_tilemapOpenCallback = std::move(iCallback);
	}

	/**
	 * @brief
	 *  Set a callback invoked when a tileset asset (`.owltileset`) is double-clicked.
	 * @param[in] iCallback Function taking the tileset asset file path.
	 */
	void setTilesetOpenCallback(std::function<void(const std::filesystem::path&)> iCallback) {
		m_tilesetOpenCallback = std::move(iCallback);
	}

	/**
	 * @brief
	 *  Set a callback invoked when an image (`.png`, `.jpg`, ...) is double-clicked.
	 * @param[in] iCallback Called with the image path.
	 */
	void setImageOpenCallback(std::function<void(const std::filesystem::path&)> iCallback) {
		m_imageOpenCallback = std::move(iCallback);
	}

	/**
	 * @brief
	 *  Set a callback invoked when a font (`.ttf`, `.otf` or its `.owlfont` sidecar) is double-clicked.
	 * @param[in] iCallback Function taking the font file path.
	 */
	void setFontOpenCallback(std::function<void(const std::filesystem::path&)> iCallback) {
		m_fontOpenCallback = std::move(iCallback);
	}

	/**
	 * @brief
	 *  Set a callback invoked when the action map (`input_actions.yml`) is double-clicked.
	 * @param[in] iCallback Function taking the file path.
	 */
	void setActionMapOpenCallback(std::function<void(const std::filesystem::path&)> iCallback) {
		m_actionMapOpenCallback = std::move(iCallback);
	}

	/**
	 * @brief
	 *  Set a callback invoked when a material (`.owlmat`) is double-clicked.
	 * @param[in] iCallback Function taking the material file path.
	 */
	void setMaterialOpenCallback(std::function<void(const std::filesystem::path&)> iCallback) {
		m_materialOpenCallback = std::move(iCallback);
	}

	/**
	 * @brief
	 *  Set the callback creating a material file ("New Material" of the folder menu); it runs `material.create` and
	 *  opens the file.
	 * @param[in] iCallback Function taking the path of the file to create.
	 */
	void setMaterialCreateCallback(std::function<void(const std::filesystem::path&)> iCallback) {
		m_materialCreateCallback = std::move(iCallback);
	}

	/**
	 * @brief
	 *  Set the callback creating a material graph ("New Material Graph" of the folder menu); it runs `material.create`
	 *  with `graph` and opens the file.
	 * @param[in] iCallback Function taking the path of the file to create.
	 */
	void setMaterialGraphCreateCallback(std::function<void(const std::filesystem::path&)> iCallback) {
		m_materialGraphCreateCallback = std::move(iCallback);
	}

	/**
	 * @brief
	 *  Set a callback invoked when a sound cue (`.owlsound`) or an audio file is double-clicked.
	 * @param[in] iCallback Function taking the cue file path.
	 */
	void setSoundOpenCallback(std::function<void(const std::filesystem::path&)> iCallback) {
		m_soundOpenCallback = std::move(iCallback);
	}

	/**
	 * @brief
	 *  Set the callback creating a sound cue ("New Sound Cue" of the folder menu); it runs `sound.create` and opens the
	 *  file.
	 * @param[in] iCallback Function taking the path of the file to create.
	 */
	void setSoundCreateCallback(std::function<void(const std::filesystem::path&)> iCallback) {
		m_soundCreateCallback = std::move(iCallback);
	}

	/**
	 * @brief
	 *  Set a callback invoked when a data table (`.owltable`) is double-clicked.
	 * @param[in] iCallback Function taking the table file path.
	 */
	void setDataTableOpenCallback(std::function<void(const std::filesystem::path&)> iCallback) {
		m_dataTableOpenCallback = std::move(iCallback);
	}

	/**
	 * @brief
	 *  Set the callback creating a data table ("New Data Table" of the folder menu); it runs `table.create` and opens
	 *  the file.
	 * @param[in] iCallback Function taking the path of the file to create.
	 */
	void setDataTableCreateCallback(std::function<void(const std::filesystem::path&)> iCallback) {
		m_dataTableCreateCallback = std::move(iCallback);
	}

	/**
	 * @brief
	 *  Set a callback invoked when a HUD theme (`.owlhudtheme`) is double-clicked.
	 * @param[in] iCallback Function taking the theme file path.
	 */
	void setHudThemeOpenCallback(std::function<void(const std::filesystem::path&)> iCallback) {
		m_hudThemeOpenCallback = std::move(iCallback);
	}

	/**
	 * @brief
	 *  Set the callback creating a HUD theme ("New HUD Theme" of the folder menu); it runs `theme.create` and opens
	 *  the file.
	 * @param[in] iCallback Function taking the path of the file to create.
	 */
	void setHudThemeCreateCallback(std::function<void(const std::filesystem::path&)> iCallback) {
		m_hudThemeCreateCallback = std::move(iCallback);
	}

	/**
	 * @brief
	 *  Set a callback invoked when a dialogue (`.owldlg`) is double-clicked.
	 * @param[in] iCallback Function taking the dialogue file path.
	 */
	void setDialogueOpenCallback(std::function<void(const std::filesystem::path&)> iCallback) {
		m_dialogueOpenCallback = std::move(iCallback);
	}

	/**
	 * @brief
	 *  Set the callback creating a dialogue ("New Dialogue" of the folder menu); it runs `dialogue.create` and opens
	 *  the file.
	 * @param[in] iCallback Function taking the path of the file to create.
	 */
	void setDialogueCreateCallback(std::function<void(const std::filesystem::path&)> iCallback) {
		m_dialogueCreateCallback = std::move(iCallback);
	}

	/**
	 * @brief
	 *  Set a callback invoked when a sequence (`.owlseq`) is double-clicked.
	 * @param[in] iCallback Function taking the sequence file path.
	 */
	void setSequenceOpenCallback(std::function<void(const std::filesystem::path&)> iCallback) {
		m_sequenceOpenCallback = std::move(iCallback);
	}

	/**
	 * @brief
	 *  Set the callback creating a sequence ("New Sequence" of the folder menu); it runs `sequence.create` and opens
	 *  the file.
	 * @param[in] iCallback Function taking the path of the file to create.
	 */
	void setSequenceCreateCallback(std::function<void(const std::filesystem::path&)> iCallback) {
		m_sequenceCreateCallback = std::move(iCallback);
	}

	/**
	 * @brief
	 *  Set the callback creating a behaviour tree ("New Behaviour Tree" of the folder menu); it runs `bt.create` and
	 *  opens the file.
	 * @param[in] iCallback Function taking the path of the file to create.
	 */
	void setBehaviourTreeCreateCallback(std::function<void(const std::filesystem::path&)> iCallback) {
		m_behaviourTreeCreateCallback = std::move(iCallback);
	}

	/**
	 * @brief
	 *  Set a callback invoked when the project's `localisation.yml` is double-clicked.
	 * @param[in] iCallback Function taking the file path.
	 */
	void setLocalisationOpenCallback(std::function<void(const std::filesystem::path&)> iCallback) {
		m_localisationOpenCallback = std::move(iCallback);
	}

	/**
	 * @brief
	 *  Set the callback that plays a `.owlreplay` (double-click or Open).
	 * @param[in] iCallback The callback, given the replay file.
	 */
	void setReplayPlayCallback(std::function<void(const std::filesystem::path&)> iCallback) {
		m_replayPlayCallback = std::move(iCallback);
	}

	/**
	 * @brief
	 *  Set a callback invoked when a macro (`.owlmacro`) is double-clicked or run from its context menu.
	 * @param[in] iCallback Function taking the macro file path.
	 */
	void setMacroRunCallback(std::function<void(const std::filesystem::path&)> iCallback) {
		m_macroRunCallback = std::move(iCallback);
	}

	/**
	 * @brief
	 *  Set a callback invoked to turn a macro (`.owlmacro`) into an editor script, from its context menu.
	 * @param[in] iCallback Function taking the macro file path.
	 */
	void setMacroExportCallback(std::function<void(const std::filesystem::path&)> iCallback) {
		m_macroExportCallback = std::move(iCallback);
	}

	/**
	 * @brief
	 *  Set a callback invoked to run an editor script (a `.lua` under an `editor/` folder) from its context menu.
	 * @param[in] iCallback Function taking the script path.
	 */
	void setEditorScriptRunCallback(std::function<void(const std::filesystem::path&)> iCallback) {
		m_editorScriptRunCallback = std::move(iCallback);
	}

	/**
	 * @brief
	 *  Set the importers of the Owl Nest plugins, offered in the context menu of the files they take.
	 * @param[in] iLookup Function giving the description of the importer of a file, empty when no plugin takes it.
	 * @param[in] iImport Function importing a file with that importer.
	 */
	void setPluginImporters(std::function<std::string(const std::filesystem::path&)> iLookup,
							std::function<void(const std::filesystem::path&)> iImport) {
		m_pluginImporterLookup = std::move(iLookup);
		m_pluginImportCallback = std::move(iImport);
	}

	/**
	 * @brief
	 *  Set a callback invoked when a mesh (`.gltf`, `.glb`, `.obj`) is double-clicked or placed from its context menu.
	 * @param[in] iCallback Function taking the mesh file path.
	 */
	void setMeshPlaceCallback(std::function<void(const std::filesystem::path&)> iCallback) {
		m_meshPlaceCallback = std::move(iCallback);
	}

	/**
	 * @brief
	 *  Set a callback invoked when a mesh is opened from its context menu (in a mesh viewer).
	 * @param[in] iCallback Function taking the mesh file path.
	 */
	void setMeshOpenCallback(std::function<void(const std::filesystem::path&)> iCallback) {
		m_meshOpenCallback = std::move(iCallback);
	}

	/// Signature of the callback running a registry command: true when it succeeded.
	using CommandCallback = std::function<bool(const std::string& iName, const commands::CommandArgs& iArgs)>;

	/**
	 * @brief
	 *  Set the callback running the file gestures (rename, move, delete, cook) as registry commands.
	 * @param[in] iCallback The callback.
	 */
	void setCommandCallback(CommandCallback iCallback) { m_commandCallback = std::move(iCallback); }

	/**
	 * @brief
	 *  Set the callback showing the import settings of an asset.
	 * @param[in] iCallback Called with the asset path.
	 */
	void setImportSettingsCallback(std::function<void(const std::filesystem::path&)> iCallback) {
		m_importSettingsCallback = std::move(iCallback);
	}

	/**
	 * @brief
	 *  Get the file or folder last clicked.
	 * @return Its path, empty when nothing is selected.
	 */
	[[nodiscard]] auto getSelectedPath() const -> const std::filesystem::path& { return m_selectedPath; }

private:
	/// The actual folder
	std::filesystem::path m_currentPath;
	/// Project root folder — back-navigation cannot go above this path.
	std::filesystem::path m_currentRootPath;
	/// Currently selected/right-clicked item (empty = background)
	std::filesystem::path m_selectedPath;
	/// Rename state
	bool m_renaming = false;
	/// Edit buffer for the inline rename input.
	std::string m_renameBuffer;
	/// Delete confirmation state
	bool m_pendingDelete = false;
	/// Files and folders waiting for the answer to the overwrite question.
	std::vector<std::filesystem::path> m_pendingImport;
	/// Folder that receives the pending import.
	std::filesystem::path m_pendingImportFolder;
	/// Names the pending import would replace.
	std::vector<std::string> m_importConflicts;
	/// Cached directory entries (populated asynchronously to avoid per-frame filesystem scans).
	std::vector<std::filesystem::directory_entry> m_cachedEntries;
	/// The path that produced the current cached entries.
	std::filesystem::path m_cachedPath;
	/// Incoming entries from a background scan, consumed on the main thread.
	shared<std::vector<std::filesystem::directory_entry>> m_pendingEntries;
	/// Path associated with the currently running background scan.
	std::filesystem::path m_pendingScanPath;
	/// True while a background scan is in progress.
	std::atomic<bool> m_scanInProgress = false;
	/// Request a rescan of the current directory on the next frame.
	bool m_rescanRequested = false;
	/// Text typed in the search field; filters the current folder by name.
	std::string m_searchFilter;
	/// Asset family shown alone (`Texture`, `Scene`...), empty for every file.
	std::string m_kindFilter;
	/// Show a list of rows instead of a grid of tiles.
	bool m_listView = false;
	/// Side of a grid tile, in pixels (the thumbnail size).
	float m_tileSize = 88.f;
	/// Previews of the files: images, rendered scenes and prefabs, sound waveforms.
	AssetThumbnails m_previews;
	/// Sub-folders of the folders shown in the tree, by path; cleared after each scan.
	std::unordered_map<std::string, std::vector<std::filesystem::path>> m_folderCache;
	/// Folder the tree last expanded its ancestors for.
	std::filesystem::path m_treeSyncedPath;
	/// Show every file (the *Show All Files* editor setting).
	bool m_showAllFiles = false;
	/// Show only the files a game export packs, and the folders holding them.
	bool m_packagedOnly = false;
	/// The files a game export packs, from the last scan of the project.
	PackagedFiles m_packaged;
	/// Incoming packed files from a background scan of the project, consumed on the main thread.
	shared<std::vector<std::filesystem::path>> m_pendingPackaged;
	/// True while a background scan of the project is in progress.
	std::atomic<bool> m_packScanInProgress = false;
	/// Export settings of the open project (the *Packaged* filter).
	std::function<std::optional<data::assets::pack::ExportSettings>()> m_packageSettingsCallback;

	/**
	 * @brief
	 *  Where an asset root comes from.
	 * @param[in] iRoot The asset root.
	 * @return Its origin, `Project` for a folder that is no registered root.
	 */
	[[nodiscard]] static auto getOrigin(const std::filesystem::path& iRoot) -> AssetOrigin;

	/**
	 * @brief
	 *  Whether a file or folder of an asset root is listed under the current settings and filters.
	 * @param[in] iPath The file or folder.
	 * @param[in] iRoot The asset root holding it.
	 * @param[in] iDirectory Whether it is a folder.
	 * @return True when it is listed.
	 */
	[[nodiscard]] auto isListed(const std::filesystem::path& iPath, const std::filesystem::path& iRoot,
								bool iDirectory) const -> bool;

	/**
	 * @brief
	 *  Scan the open project in the background for the files its export packs.
	 */
	void requestPackScan();

	/**
	 * @brief
	 *  Open a file with the editor matching its type, or enter a folder.
	 * @param[in] iEntry The folder or file.
	 */
	void openEntry(const std::filesystem::directory_entry& iEntry);

	/**
	 * @brief
	 *  Kick off an asynchronous scan of the given path.
	 */
	void requestScan(const std::filesystem::path& iPath);

	/**
	 * @brief
	 *  Render the folder tree on the left: every asset root and its sub-folders.
	 */
	void renderFolderTree();

	/**
	 * @brief
	 *  Render one folder of the tree and, when expanded, its sub-folders.
	 * @param[in] iPath The folder.
	 * @param[in] iRoot The asset root it belongs to.
	 * @param[in] iLabel Name shown.
	 * @param[in] iIsRoot Whether it is an asset root.
	 */
	void renderFolderRow(const std::filesystem::path& iPath, const std::filesystem::path& iRoot,
						 const std::string& iLabel, bool iIsRoot);

	/**
	 * @brief
	 *  Sub-folders of a folder, read once and cached until the next scan.
	 * @param[in] iPath The folder.
	 * @param[in] iRoot The asset root holding it.
	 * @return The sub-folders, sorted, hidden ones left out.
	 */
	auto getSubFolders(const std::filesystem::path& iPath, const std::filesystem::path& iRoot)
			-> const std::vector<std::filesystem::path>&;

	/**
	 * @brief
	 *  Render the navigation/top toolbar.
	 */
	void renderTopBand();

	/**
	 * @brief
	 *  Render the family filter chips of the current folder, each with its count; hidden with a single family.
	 */
	void renderKindChips();

	/**
	 * @brief
	 *  Render the file/folder grid content.
	 */
	void renderContent();

	/**
	 * @brief
	 *  Draw one tile or row of the content grid with its selection, drag and drop and tooltip.
	 * @param[in] iEntry The directory entry.
	 * @param[in] iTileWidth Width of the tile.
	 * @param[in] iTileHeight Height of the tile.
	 * @param[in,out] ioDraw The draw list of the grid.
	 * @param[in,out] ioOpenContextMenu Set when the tile asks for the context menu.
	 */
	void renderTile(const std::filesystem::directory_entry& iEntry, float iTileWidth, float iTileHeight,
					ImDrawList* ioDraw, bool& ioOpenContextMenu);

	/**
	 * @brief
	 *  Draw the empty state and handle the clicks on the background of the grid.
	 * @param[in] iShown Number of tiles shown.
	 * @param[in,out] ioOpenContextMenu Set when the background asks for the context menu.
	 */
	void renderContentBackground(size_t iShown, bool& ioOpenContextMenu);

	/**
	 * @brief
	 *  Context-menu entries of the selected item: edit as text, export, run, import and cook.
	 * @param[in] iIsDir Whether the selected item is a directory.
	 */
	void renderItemActions(bool iIsDir);

	/**
	 * @brief
	 *  Render the right-click context menu popup.
	 */
	void renderContextMenu();

	/**
	 * @brief
	 *  Render the rename and delete confirmation popups of the selected item.
	 */
	void renderItemDialogs();

	/**
	 * @brief
	 *  Draw the confirmation asked before an import replaces files of the same name.
	 */
	void renderImportDialog();

	/**
	 * @brief
	 *  Delete the currently selected file or folder.
	 */
	void deleteSelected();

	/**
	 * @brief
	 *  Create a new folder in the current directory.
	 */
	void createFolder();

	/**
	 * @brief
	 *  Ask for a new material file in the current directory (a free "New Material" name).
	 * @param[in] iGraph Whether it is a material graph ("New Material Graph").
	 */
	void createMaterial(bool iGraph = false);

	/**
	 * @brief
	 *  Ask for a new sound cue in the current directory (a free "New Sound Cue" name).
	 */
	void createSoundCue();

	/**
	 * @brief
	 *  Ask for a new data table in the current directory (a free "New Data Table" name).
	 */
	void createDataTable();

	/**
	 * @brief
	 *  Create `New HUD Theme.owlhudtheme` in the current folder (a number added when taken) through the callback.
	 */
	void createHudTheme();

	/**
	 * @brief
	 *  Create a dialogue in the current folder (`New Dialogue.owldlg`, numbered when taken) and open it.
	 */
	void createDialogue();

	/**
	 * @brief
	 *  Create a sequence in the current folder (`New Sequence.owlseq`, numbered when taken) and open it.
	 */
	void createSequence();

	/**
	 * @brief
	 *  Create a behaviour tree in the current folder and open it.
	 */
	void createBehaviourTree();

	/**
	 * @brief
	 *  Create a starter Lua script in the current folder and open it in the code editor.
	 */
	void createLuaScript();

	/**
	 * @brief
	 *  Create a starter visual script in the current folder and open it.
	 */
	void createVisualScript();

	/**
	 * @brief
	 *  Create a starter procedural generation graph in the current folder and open it.
	 */
	void createPcgGraph();

	/**
	 * @brief
	 *  Items of the context menu that create or import assets in the current folder.
	 */
	void renderCreateItems();

	/**
	 * @brief
	 *  Open a file dialog and import a file into the current directory.
	 */
	void importFiles();

	/**
	 * @brief
	 *  Open a folder dialog and import a folder into the current directory.
	 */
	void importFolder();

	/**
	 * @brief
	 *  Move or copy a file/folder to a destination directory.
	 * @param[in] iSource Source path.
	 * @param[in] iDestDir Destination directory.
	 */
	void moveItem(const std::filesystem::path& iSource, const std::filesystem::path& iDestDir);

	/**
	 * @brief
	 *  Run a file gesture through the command callback and rescan on success.
	 * @param[in] iName Command name.
	 * @param[in] iArgs Command arguments.
	 * @return True when the command ran.
	 */
	auto runCommand(const std::string& iName, const commands::CommandArgs& iArgs) -> bool;

	/// Callback for opening a scene file from the browser.
	std::function<void(const std::filesystem::path&)> m_sceneOpenCallback;
	std::function<void(const std::filesystem::path&)> m_codeOpenCallback;
	std::function<void(const std::filesystem::path&)> m_nodeGraphOpenCallback;
	std::function<void(const std::filesystem::path&)> m_animationOpenCallback;
	std::function<void(const std::filesystem::path&)> m_tilemapOpenCallback;
	std::function<void(const std::filesystem::path&)> m_tilesetOpenCallback;
	/// Called when an image is double-clicked.
	std::function<void(const std::filesystem::path&)> m_imageOpenCallback;
	/// Called when a font (`.ttf`, `.otf`, `.owlfont`) is double-clicked.
	std::function<void(const std::filesystem::path&)> m_fontOpenCallback;
	/// Called when the action map (`input_actions.yml`) is double-clicked.
	std::function<void(const std::filesystem::path&)> m_actionMapOpenCallback;
	/// Called when a material (`.owlmat`) is double-clicked.
	std::function<void(const std::filesystem::path&)> m_materialOpenCallback;
	/// Called with the path of a material file to create.
	std::function<void(const std::filesystem::path&)> m_materialCreateCallback;
	/// Creates a material graph file.
	std::function<void(const std::filesystem::path&)> m_materialGraphCreateCallback;
	/// Called on double-click of a `.owlsound` sound cue.
	std::function<void(const std::filesystem::path&)> m_soundOpenCallback;
	/// Creates a sound cue ("New Sound Cue").
	std::function<void(const std::filesystem::path&)> m_soundCreateCallback;
	/// Called on double-click of a `.owltable` data table.
	std::function<void(const std::filesystem::path&)> m_dataTableOpenCallback;
	/// Creates a data table ("New Data Table").
	std::function<void(const std::filesystem::path&)> m_dataTableCreateCallback;
	/// Callback opening a HUD theme.
	std::function<void(const std::filesystem::path&)> m_hudThemeOpenCallback;
	/// Callback creating a HUD theme.
	std::function<void(const std::filesystem::path&)> m_hudThemeCreateCallback;
	/// Called on double-click of a `.owldlg` dialogue.
	std::function<void(const std::filesystem::path&)> m_dialogueOpenCallback;
	/// Creates a dialogue ("New Dialogue").
	std::function<void(const std::filesystem::path&)> m_dialogueCreateCallback;
	/// Called on double-click of a `.owlseq` sequence.
	std::function<void(const std::filesystem::path&)> m_sequenceOpenCallback;
	/// Creates a sequence ("New Sequence").
	std::function<void(const std::filesystem::path&)> m_sequenceCreateCallback;
	/// Creates a behaviour tree ("New Behaviour Tree").
	std::function<void(const std::filesystem::path&)> m_behaviourTreeCreateCallback;
	/// Called on double-click of `localisation.yml`.
	std::function<void(const std::filesystem::path&)> m_localisationOpenCallback;
	/// Called when a macro (`.owlmacro`) is double-clicked or run from its context menu.
	std::function<void(const std::filesystem::path&)> m_macroRunCallback;
	/// Plays a `.owlreplay`.
	std::function<void(const std::filesystem::path&)> m_replayPlayCallback;
	/// Called to export a macro to an editor script.
	std::function<void(const std::filesystem::path&)> m_macroExportCallback;
	/// Called to run an editor script.
	std::function<void(const std::filesystem::path&)> m_editorScriptRunCallback;
	/// Gives the description of the plugin importer of a file, empty when none takes it.
	std::function<std::string(const std::filesystem::path&)> m_pluginImporterLookup;
	/// Called to import a file with the importer of a plugin.
	std::function<void(const std::filesystem::path&)> m_pluginImportCallback;
	/// Called when a mesh is double-clicked or placed from its context menu.
	std::function<void(const std::filesystem::path&)> m_meshPlaceCallback;
	/// Called when a mesh is opened from its context menu.
	std::function<void(const std::filesystem::path&)> m_meshOpenCallback;
	/// Runs the file gestures as registry commands.
	CommandCallback m_commandCallback;
	/// Called to show the import settings of an asset.
	std::function<void(const std::filesystem::path&)> m_importSettingsCallback;
};

}// namespace owl::nest::panel
