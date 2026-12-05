/**
 * @file CodeEditorDocument.h
 * @author Silmaen
 * @date 19/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "Document.h"
#include "UndoManager.h"
#include "codeEditor/LanguageDefinitions.h"
#include "codeEditor/MarkdownPreview.h"
#include "codeEditor/SvgPreview.h"

#include <script/ScriptTypeChecker.h>

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

class TextEditor;

namespace owl::nest {
/**
 * @brief
 *  Text-editor document: edits any supported source / config / markup file.
 *
 * Backed by the `ImGuiColorTextEdit` widget (goossens fork, Conan package
 * `imgui-color-text-edit`), which also brings selection, multi-cursor and the
 * find / replace bar. Built-in syntax highlighting for Lua, C, C++, Python, JSON
 * and Markdown; custom definitions for YAML, XML/SVG and Bash (see
 * `codeEditor::applyLanguage`).
 *
 * The document owns its own undo stack via the embedded `TextEditor` (the
 * document-level `UndoManager` stays empty — editor undo is separate from the
 * scene's global undo stack).
 */
class CodeEditorDocument final : public Document {
public:
	/**
	 * @brief
	 *  Position of the main cursor as shown on the status line.
	 */
	struct CursorLocation {
		size_t line = 0;///< Zero-based line.
		size_t column = 0;///< Zero-based visual column (tabs expanded).
	};

	CodeEditorDocument(const CodeEditorDocument&) = delete;

	CodeEditorDocument(CodeEditorDocument&&) = delete;

	auto operator=(const CodeEditorDocument&) -> CodeEditorDocument& = delete;

	auto operator=(CodeEditorDocument&&) -> CodeEditorDocument& = delete;

	/**
	 * @brief
	 *  Default constructor.
	 */
	CodeEditorDocument();

	~CodeEditorDocument() override;

	// --- Document interface --------------------------------------------------
	/**
	 * @brief
	 *  Document kind.
	 * @return The document type.
	 */
	[[nodiscard]] auto type() const -> DocumentType override { return DocumentType::Code; }

	/**
	 * @brief
	 *  Tab title displayed in the document tab bar.
	 * @return The display title.
	 */
	[[nodiscard]] auto title() const -> std::string override;

	/**
	 * @brief
	 *  On-disk path of the document.
	 * @return The document file path (empty if never saved).
	 */
	[[nodiscard]] auto filePath() const -> std::filesystem::path override { return m_path; }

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
	 *  Save the document to its current file path.
	 * @return True on success; false on failure or when no path is set.
	 */
	auto save() -> bool override;

	/**
	 * @brief
	 *  Save the document to an explicit path.
	 * @param[in] iPath Destination file.
	 * @return True on success; false on failure.
	 */
	auto saveAs(const std::filesystem::path& iPath) -> bool override;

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
	 *  Access to the document's undo/redo stack.
	 * @return The undo manager.
	 */
	[[nodiscard]] auto undoManager() -> SceneUndoManager& override { return m_undoManager; }

	/**
	 * @brief
	 *  Const access to the document's undo/redo stack.
	 * @return The undo manager.
	 */
	[[nodiscard]] auto undoManager() const -> const SceneUndoManager& override { return m_undoManager; }

	// --- Code-editor-specific API --------------------------------------------
	/**
	 * @brief
	 *  Load the file at `iPath` into the editor. Returns false on I/O error.
	 * @param[in] iPath The file to load.
	 * @return True on success, false otherwise.
	 */
	auto loadFromFile(const std::filesystem::path& iPath) -> bool;

	/**
	 * @brief
	 *  Location of the main cursor, (0, 0) before the document is attached.
	 * @return The line and visual column of the main cursor.
	 */
	[[nodiscard]] auto cursorLocation() const -> CursorLocation;

	/**
	 * @brief
	 *  Select a line and scroll it to the middle of the view.
	 * @param[in] iLine One-based line; ignored when out of the document.
	 */
	void revealLine(size_t iLine) const;

	/**
	 * @brief
	 *  Open the asset whose reference is under the cursor (a `gid:` reference or a bare GUID), as a double click does.
	 */
	void openReferenceUnderCursor() const;

	/**
	 * @brief
	 *  Set or remove the breakpoint of a line of a Lua script (the gutter click and F9 do it).
	 * @param[in] iLine Line, from 1.
	 */
	void toggleBreakpoint(int iLine) const;

	/**
	 * @brief
	 *  The embedded text-editor widget (editing, selection, search, undo), null before `onAttach`.
	 * @return The widget, or nullptr when the document is not attached.
	 */
	[[nodiscard]] auto editor() const -> TextEditor* { return mp_editor.get(); }

	/**
	 * @brief
	 *  Detected or explicitly-set language of this document.
	 * @return The codeEditor Language.
	 */
	[[nodiscard]] auto language() const -> codeEditor::Language { return m_language; }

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

	/**
	 * @brief
	 *  True if a live preview pane is currently shown next to the editor.
	 * @return True when the object is preview visible.
	 */
	[[nodiscard]] auto isPreviewVisible() const -> bool { return m_previewVisible; }

	/**
	 * @brief
	 *  Toggle the live preview pane (only meaningful for Markdown / SVG documents).
	 */
	void togglePreview() { m_previewVisible = !m_previewVisible; }

	/**
	 * @brief
	 *  True if the active language has a live preview implementation.
	 * @return True when show preview is allowed.
	 */
	[[nodiscard]] auto canShowPreview() const -> bool {
		return m_language == codeEditor::Language::Markdown || m_language == codeEditor::Language::Xml;
	}

	/**
	 * @brief
	 *  Type-check the text of a Lua script now and mark the lines of its problems; other languages have none.
	 */
	void checkTypes();

	/**
	 * @brief
	 *  The problems the last type check found, by position.
	 * @return The diagnostics.
	 */
	[[nodiscard]] auto diagnostics() const -> const std::vector<script::ScriptDiagnostic>& { return m_diagnostics; }

private:
	/// Disk path of the file currently loaded into the editor.
	std::filesystem::path m_path;
	/// Detected language used for syntax highlighting.
	codeEditor::Language m_language = codeEditor::Language::PlainText;
	/**
	 * @brief
	 *  Owned text-editor widget. Heap-allocated so the header doesn't need to include the
	 *  (heavy) vendored header — only the .cpp does.
	 */
	uniq<TextEditor> mp_editor;
	/// Unused (kept to satisfy the Document interface); code edits live in the TextEditor's own stack.
	SceneUndoManager m_undoManager;
	/// Snapshot of the text at last save — used for the dirty indicator.
	std::string m_savedText;
	/// Editor layer back-pointer (for menus, dialogs, status messages).
	EditorLayer* mp_editorLayer = nullptr;
	/// ImGui close state — set to false by ImGui when the tab's close X is clicked.
	bool m_pOpen = true;
	/// Whether the live preview pane is visible.
	bool m_previewVisible = false;
	/// Horizontal split between the editor (left) and the preview (right), in [0.1, 0.9].
	float m_splitRatio = 0.5f;
	/// Markdown renderer (used when language == Markdown).
	codeEditor::MarkdownPreview m_mdPreview;
	/// SVG renderer (used when language == Xml).
	codeEditor::SvgPreview m_svgPreview;
	/// Breakpoint lines of the script, read from the ScriptDebugger once a frame for the gutter.
	std::vector<int> m_breakpoints;
	/// Problems of the last type check.
	std::vector<script::ScriptDiagnostic> m_diagnostics;
	/// The text changed since the last type check (set by the editor's delayed change callback).
	bool m_checkPending = false;
	/// The problem list under the editor is unfolded.
	bool m_problemsOpen = false;

	/**
	 * @brief
	 *  Arm the delayed type check of a Lua script on every edit.
	 */
	void updateTypeChecking();

	/**
	 * @brief
	 *  Draw the status line: language, cursor, and the problem count that unfolds the problem list.
	 */
	void renderStatusLine();

	/**
	 * @brief
	 *  Draw the editor, its preview and the status line inside the open window.
	 */
	void renderBody();

	/**
	 * @brief
	 *  Draw the splitter and the preview pane next to the editor.
	 * @param[in] iAvailWidth Width available to the editor and the preview.
	 * @param[in] iPreviewWidth Width of the preview.
	 * @param[in] iBodyHeight Height of the body.
	 */
	void renderPreview(float iAvailWidth, float iPreviewWidth, float iBodyHeight);

	/**
	 * @brief
	 *  Show the breakpoint gutter for a Lua script, hide it for any other language.
	 */
	void updateBreakpointGutter();

	/**
	 * @brief
	 *  Draw the breakpoint of one line in the gutter and toggle it on a click.
	 * @param[in] iLine Line, from 1.
	 * @param[in] iWidth Width of the gutter, in pixels.
	 * @param[in] iHeight Height of the line, in pixels.
	 */
	void drawBreakpoint(int iLine, float iWidth, float iHeight) const;
};

}// namespace owl::nest
