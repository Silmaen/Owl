/**
 * @file LocalisationDocument.h
 * @author Silmaen
 * @date 29/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "Document.h"
#include "UndoManager.h"
#include "commands/CommandRegistry.h"
#include "commands/DocumentCommands.h"

#include <data/localisation/Localisation.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace owl::nest {

/// Undo stack of a localisation.
using LocalisationUndoManager = UndoManager<data::localisation::Localisation>;

/**
 * @brief
 *  Localisation document (`localisation.yml`): the languages of the game and its string tables, in a grid of one
 *  row per key and one column per language.
 */
class LocalisationDocument final : public Document, public commands::LocalisationEditor {
public:
	LocalisationDocument(const LocalisationDocument&) = delete;

	LocalisationDocument(LocalisationDocument&&) = delete;

	auto operator=(const LocalisationDocument&) -> LocalisationDocument& = delete;

	auto operator=(LocalisationDocument&&) -> LocalisationDocument& = delete;

	/**
	 * @brief
	 *  Default constructor.
	 */
	LocalisationDocument();

	~LocalisationDocument() override;

	// --- Document interface --------------------------------------------------
	/**
	 * @brief
	 *  Document type.
	 * @return `DocumentType::Localisation`.
	 */
	[[nodiscard]] auto type() const -> DocumentType override { return DocumentType::Localisation; }

	/**
	 * @brief
	 *  Title of the tab.
	 * @return "Localisation".
	 */
	[[nodiscard]] auto title() const -> std::string override { return "Localisation"; }

	/**
	 * @brief
	 *  File of the document.
	 * @return The path of `localisation.yml`.
	 */
	[[nodiscard]] auto filePath() const -> std::filesystem::path override { return m_path; }

	/**
	 * @brief
	 *  Whether the localisation changed since the last save.
	 * @return True when unsaved changes exist.
	 */
	[[nodiscard]] auto isDirty() const -> bool override { return m_undo.isDirty(); }

	/**
	 * @brief
	 *  Attach the document to the editor.
	 * @param[in] iEditor The editor layer.
	 */
	void onAttach(EditorLayer* iEditor) override;

	/**
	 * @brief
	 *  Detach the document from the editor.
	 */
	void onDetach() override;

	/**
	 * @brief
	 *  Per-frame update (nothing to do).
	 * @param[in] iTimeStep Frame time.
	 */
	void onUpdate(const core::Timestep& iTimeStep) override;

	/**
	 * @brief
	 *  Event handler (no event used).
	 * @param[in,out] ioEvent The event.
	 */
	void onEvent(event::Event& ioEvent) override;

	/**
	 * @brief
	 *  Draw the document window.
	 */
	void onImGuiRender() override;

	/**
	 * @brief
	 *  Save to the document's file; the editor's texts follow it.
	 * @return True on success.
	 */
	auto save() -> bool override;

	/**
	 * @brief
	 *  Save to a file, which becomes the document's file.
	 * @param[in] iPath The file.
	 * @return True on success.
	 */
	auto saveAs(const std::filesystem::path& iPath) -> bool override;

	/**
	 * @brief
	 *  Unsaved state, for the autosave.
	 * @return The localisation as YAML.
	 */
	[[nodiscard]] auto recoverySnapshot() const -> std::optional<std::string> override;

	/**
	 * @brief
	 *  Restore an autosave.
	 * @param[in] iSnapshot A `recoverySnapshot()` text.
	 * @return True when it was a localisation.
	 */
	auto restoreRecoverySnapshot(const std::string& iSnapshot) -> bool override;

	/**
	 * @brief
	 *  Scene undo stack, unused by this document.
	 * @return An empty stack.
	 */
	[[nodiscard]] auto undoManager() -> SceneUndoManager& override { return m_emptySceneUndo; }

	/**
	 * @brief
	 *  Scene undo stack, unused by this document.
	 * @return An empty stack.
	 */
	[[nodiscard]] auto undoManager() const -> const SceneUndoManager& override { return m_emptySceneUndo; }

	/**
	 * @brief
	 *  Whether an edit can be undone.
	 * @return True when the stack holds one.
	 */
	[[nodiscard]] auto canUndo() const -> bool override { return m_undo.canUndo(); }

	/**
	 * @brief
	 *  Whether an edit can be redone.
	 * @return True when the stack holds one.
	 */
	[[nodiscard]] auto canRedo() const -> bool override { return m_undo.canRedo(); }

	/**
	 * @brief
	 *  Undo the last edit.
	 */
	void performUndo() override;

	/**
	 * @brief
	 *  Redo the last undone edit.
	 */
	void performRedo() override;

	/**
	 * @brief
	 *  The document fills the side panels: the languages on the left, the selected language and the tables on the right.
	 * @return True.
	 */
	[[nodiscard]] auto overridesGlobalPanels() const -> bool override { return true; }

	/**
	 * @brief
	 *  Draw the languages: one row each, with the eye that shows or hides its column of the string table.
	 */
	void renderHierarchyPanel() override;

	/**
	 * @brief
	 *  Draw the selected language (name, font, export, fallback) and the string tables.
	 */
	void renderPropertiesPanel() override;

	/**
	 * @brief
	 *  Title of the left panel.
	 * @return "Languages".
	 */
	[[nodiscard]] auto hierarchyPanelTitle() const -> std::string override { return "Languages"; }

	/**
	 * @brief
	 *  Title of the right panel.
	 * @return "Language & Tables".
	 */
	[[nodiscard]] auto propertiesPanelTitle() const -> std::string override { return "Language & Tables"; }

	// --- Localisation API ----------------------------------------------------
	/**
	 * @brief
	 *  The localisation being edited.
	 * @return The localisation.
	 */
	[[nodiscard]] auto localisation() const -> const data::localisation::Localisation& override {
		return m_localisation;
	}

	/**
	 * @brief
	 *  Load a `localisation.yml`.
	 * @param[in] iPath The file.
	 * @return False when it is not a localisation.
	 */
	auto loadFromFile(const std::filesystem::path& iPath) -> bool;

	/**
	 * @brief
	 *  Start a localisation not yet on disk: English only, written by the first save.
	 * @param[in] iPath The file to write.
	 */
	void startEmpty(const std::filesystem::path& iPath);

	/**
	 * @brief
	 *  Add a language.
	 * @param[in] iCode Its code, unique.
	 * @param[in] iName Its name.
	 * @return False when the code is empty or taken.
	 */
	auto addLanguage(const std::string& iCode, const std::string& iName) -> bool override;

	/**
	 * @brief
	 *  Remove a language and its values.
	 * @param[in] iCode Its code.
	 * @return True when it was removed.
	 */
	auto removeLanguage(std::string_view iCode) -> bool override;

	/**
	 * @brief
	 *  Change the name, the font or the export flag of a language (its code stays).
	 * @param[in] iLanguage The language, found by its code.
	 * @param[in] iMerge Whether the edit merges with the previous one (typing).
	 * @return True when something changed.
	 */
	auto setLanguage(const data::localisation::Language& iLanguage, bool iMerge = false) -> bool override;

	/**
	 * @brief
	 *  Choose the fallback language.
	 * @param[in] iCode A language code of the localisation.
	 * @return True when it changed.
	 */
	auto setFallback(std::string_view iCode) -> bool override;

	/**
	 * @brief
	 *  Append a string.
	 * @param[in] iKey Its key; made unique when taken.
	 * @param[in] iTable Its string table.
	 * @return The index of the string.
	 */
	auto addString(const std::string& iKey, const std::string& iTable) -> size_t override;

	/**
	 * @brief
	 *  Rename the key of a string.
	 * @param[in] iIndex Index of the string.
	 * @param[in] iKey The new key, not empty and not taken.
	 * @return True when it changed.
	 */
	auto setKey(size_t iIndex, const std::string& iKey) -> bool override;

	/**
	 * @brief
	 *  Set the value of a string in a language.
	 * @param[in] iIndex Index of the string.
	 * @param[in] iCode The language code.
	 * @param[in] iValue The text.
	 * @param[in] iMerge Whether the edit merges with the previous one (typing).
	 * @return True when it changed.
	 */
	auto setValue(size_t iIndex, const std::string& iCode, const std::string& iValue, bool iMerge = false)
			-> bool override;

	/**
	 * @brief
	 *  Move strings to a string table.
	 * @param[in] iIndices Indices of the strings.
	 * @param[in] iTable The table.
	 * @return True when one moved.
	 */
	auto setTable(std::span<const size_t> iIndices, const std::string& iTable) -> bool override;

	/**
	 * @brief
	 *  Remove strings.
	 * @param[in] iIndices Indices of the strings.
	 * @return True when one was removed.
	 */
	auto removeStrings(std::span<const size_t> iIndices) -> bool override;

	/**
	 * @brief
	 *  Copy strings after the last of them, under unique keys.
	 * @param[in] iIndices Indices of the strings.
	 * @return True when one was copied.
	 */
	auto duplicateStrings(std::span<const size_t> iIndices) -> bool override;

	/**
	 * @brief
	 *  A key not used yet.
	 * @param[in] iBase The wanted key.
	 * @return `iBase`, or `iBase` followed by a number.
	 */
	[[nodiscard]] auto getUniqueKey(std::string_view iBase) const -> std::string;

	// --- Selection -----------------------------------------------------------
	/**
	 * @brief
	 *  Selected strings, in increasing order.
	 * @return Their indices.
	 */
	[[nodiscard]] auto getSelection() const -> const std::vector<size_t>& { return m_selection; }

	/**
	 * @brief
	 *  Replace the selection.
	 * @param[in] iIndices Indices of the strings; out of range ones are dropped.
	 */
	void setSelection(std::vector<size_t> iIndices);

	// --- View ----------------------------------------------------------------

	/**
	 * @brief
	 *  Check whether a language has its column in the string table.
	 * @param[in] iCode The language code.
	 * @return True unless it was hidden.
	 */
	[[nodiscard]] auto isLanguageShown(std::string_view iCode) const -> bool;

	/**
	 * @brief
	 *  Show or hide the column of a language; the file is not changed.
	 * @param[in] iCode The language code.
	 * @param[in] iShown True to show it.
	 */
	void setLanguageShown(std::string_view iCode, bool iShown);

	/**
	 * @brief
	 *  Show the column of one language and hide the others.
	 * @param[in] iCode The language code.
	 */
	void showOnlyLanguage(std::string_view iCode);

	/**
	 * @brief
	 *  Show the column of every language.
	 */
	void showAllLanguages() { m_hiddenLanguages.clear(); }

	/**
	 * @brief
	 *  The language shown in the right panel.
	 * @return Its code, empty when none is selected.
	 */
	[[nodiscard]] auto getSelectedLanguage() const -> const std::string& { return m_selectedLanguage; }

	/**
	 * @brief
	 *  Select the language shown in the right panel.
	 * @param[in] iCode The language code, empty for none.
	 */
	void selectLanguage(std::string iCode) { m_selectedLanguage = std::move(iCode); }

	/**
	 * @brief
	 *  The table the string list shows.
	 * @return The table, `""` for the strings without one, empty for every table.
	 */
	[[nodiscard]] auto getTableFilter() const -> const std::optional<std::string>& { return m_tableFilter; }

	/**
	 * @brief
	 *  Show one table in the string list, or all of them.
	 * @param[in] iTable The table, `""` for the strings without one, empty for every table.
	 */
	void setTableFilter(std::optional<std::string> iTable) { m_tableFilter = std::move(iTable); }

	/**
	 * @brief
	 *  Set the text a shown key or value contains.
	 * @param[in] iSearch The text, case-insensitive; empty shows every string.
	 */
	void setSearch(std::string iSearch) { m_search = std::move(iSearch); }

	/**
	 * @brief
	 *  Show only the strings missing a text in a shown language.
	 * @param[in] iMissingOnly True to filter on the missing texts.
	 */
	void setMissingOnly(const bool iMissingOnly) { m_missingOnly = iMissingOnly; }

	/**
	 * @brief
	 *  Check whether a string passes the table, search and missing filters.
	 * @param[in] iIndex Index of the string.
	 * @return True when the list shows it.
	 */
	[[nodiscard]] auto isStringShown(size_t iIndex) const -> bool;

	/**
	 * @brief
	 *  The strings of a table.
	 * @param[in] iTable The table, `""` for the strings without one.
	 * @return Their indices, in increasing order.
	 */
	[[nodiscard]] auto getTableStrings(std::string_view iTable) const -> std::vector<size_t>;

	// --- Tab -----------------------------------------------------------------
	/**
	 * @brief
	 *  Whether the tab is open.
	 * @return False once the user closed it.
	 */
	[[nodiscard]] auto isOpen() const -> bool { return m_pOpen; }

	/**
	 * @brief
	 *  Set the open state of the tab.
	 * @param[in] iOpen The state.
	 */
	void setOpen(const bool iOpen) { m_pOpen = iOpen; }

private:
	/**
	 * @brief
	 *  Apply a change as one undo step.
	 * @param[in] iNext The localisation after the change.
	 * @param[in] iDescription Text of the undo entry.
	 * @param[in] iMerge Whether it merges with the previous edit of the same text.
	 * @return True when the localisation changed.
	 */
	auto commit(data::localisation::Localisation iNext, const std::string& iDescription, bool iMerge) -> bool;

	/**
	 * @brief
	 *  Run an edit gesture as a registry command on this localisation (journaled, reachable from the console and MCP).
	 * @param[in] iName The `locale.*` command.
	 * @param[in] iArgs Its arguments, without `path`.
	 * @return True when the command ran.
	 */
	auto runCommand(std::string_view iName, commands::CommandArgs iArgs) -> bool;

	/**
	 * @brief
	 *  Run a command on this localisation as it is, a pending preview left as it is.
	 * @param[in] iName The `locale.*` command.
	 * @param[in] iArgs Its arguments, without `path`.
	 * @return True when the command ran.
	 */
	[[nodiscard]] auto sendCommand(std::string_view iName, commands::CommandArgs iArgs) const -> bool;

	/**
	 * @brief
	 *  The keys of strings, as the `locale.*` commands read them (`a,b`).
	 * @param[in] iIndices Indices of the strings.
	 * @return The keys separated by commas.
	 */
	[[nodiscard]] auto getKeys(std::span<const size_t> iIndices) const -> std::string;

	/**
	 * @brief
	 *  Run `locale.set_language` with every field of a language.
	 * @param[in] iLanguage The language as edited.
	 * @return True when the command ran.
	 */
	auto runLanguageCommand(const data::localisation::Language& iLanguage) -> bool;

	/**
	 * @brief
	 *  `sendCommand` of `locale.set_language` with every field of a language.
	 * @param[in] iLanguage The language as edited.
	 * @return True when the command ran.
	 */
	[[nodiscard]] auto sendLanguageCommand(const data::localisation::Language& iLanguage) const -> bool;

	/**
	 * @brief
	 *  Show typing in progress without recording it: the commands run once it ends.
	 * @param[in] iNext The localisation as edited.
	 */
	void preview(data::localisation::Localisation iNext);

	/**
	 * @brief
	 *  Turn a finished preview into `locale.set_language` / `locale.set_value` commands, once no widget is active.
	 * @param[in] iForce Commit even while a widget is active (another edit comes).
	 */
	void commitPreview(bool iForce = false);

	/**
	 * @brief
	 *  Drop the preview, back to the localisation before it.
	 */
	void cancelPreview();

	/**
	 * @brief
	 *  Draw the row of a language in the left panel: name, missing count, column eye, context menu.
	 * @param[in] iLanguage The language.
	 */
	void renderLanguageRow(const data::localisation::Language& iLanguage);

	/**
	 * @brief
	 *  Draw the selected language: code, name, font, export flag, fallback, removal.
	 */
	void renderLanguageProperties();

	/**
	 * @brief
	 *  Draw the string tables: the one the list shows, renaming, removal, a new table, moving the selection.
	 */
	void renderTables();

	/**
	 * @brief
	 *  Draw the toolbar of the strings: table filter, search, missing filter, add, duplicate, remove.
	 */
	void renderStringToolbar();

	/**
	 * @brief
	 *  Draw the grid of the strings.
	 */
	void renderStrings();

	/// Edits made in the grid during a frame, applied once the table is closed.
	struct StringEdits {
		/// Index and new key of a renamed string.
		std::optional<std::pair<size_t, std::string>> renamed;
		/// Index and new table of a moved string.
		std::optional<std::pair<size_t, std::string>> moved;
		/// Index, language code and new text of an edited value.
		std::optional<std::tuple<size_t, std::string, std::string>> edited;
	};

	/**
	 * @brief
	 *  Draw one row of the grid of the strings.
	 * @param[in] iIndex Index of the string.
	 * @param[in] iLanguages The languages shown.
	 * @param[in] iTableColumn True when the table column is shown.
	 * @param[in] iWarning Cell colour of the missing translations.
	 * @param[in,out] ioEdits The edits of the frame.
	 */
	void renderStringRow(size_t iIndex, const std::vector<const data::localisation::Language*>& iLanguages,
						 bool iTableColumn, uint32_t iWarning, StringEdits& ioEdits);

	/**
	 * @brief
	 *  Run the commands of the edits made in the grid.
	 * @param[in] iEdits The edits of the frame.
	 */
	void applyStringEdits(const StringEdits& iEdits);

	/**
	 * @brief
	 *  Handle the keyboard shortcuts of the grid: remove, duplicate, select all.
	 */
	void handleStringShortcuts();

	/**
	 * @brief
	 *  Handle a click on the key cell of a row.
	 * @param[in] iIndex Index of the string.
	 */
	void clickRow(size_t iIndex);

	/// Disk path of `localisation.yml`.
	std::filesystem::path m_path;
	/// Localisation being edited.
	data::localisation::Localisation m_localisation;
	/// Undo stack.
	LocalisationUndoManager m_undo;
	/// Editor back-pointer.
	EditorLayer* mp_editorLayer{nullptr};
	/// Selected strings, in increasing order.
	std::vector<size_t> m_selection;
	/// Table shown, all when empty.
	std::optional<std::string> m_tableFilter;
	/// Text a shown key or value contains.
	std::string m_search;
	/// Code typed for a new language.
	std::string m_newLanguageCode;
	/// Table typed to move the selection to.
	std::string m_moveTable;
	/// Name typed for the selected table, or for a new one.
	std::string m_tableName;
	/// Languages whose column the string table hides (view only, not saved).
	std::vector<std::string> m_hiddenLanguages;
	/// Language shown in the right panel, empty for none.
	std::string m_selectedLanguage;
	/// Only the strings missing a text in a shown language are listed.
	bool m_missingOnly{false};
	/// The localisation before the typing being previewed, while there is some.
	std::optional<data::localisation::Localisation> m_previewBefore;
	/// Tracks the ImGui "Open" state of the tab.
	bool m_pOpen{true};
	/// Whether the tab was focused last frame.
	bool m_wasFocused{false};
	/// Placeholder required by `Document::undoManager()`.
	SceneUndoManager m_emptySceneUndo;
};

}// namespace owl::nest
