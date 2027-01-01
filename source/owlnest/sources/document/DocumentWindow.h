/**
 * @file DocumentWindow.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <owlgui.h>

namespace owl::nest {

class Document;
class EditorLayer;

/**
 * @brief
 *  Extra settings of the window of a document, on top of the ones every document window has.
 */
struct DocumentWindowOptions {
	/// Window flags added to `ImGuiWindowFlags_NoCollapse`.
	ImGuiWindowFlags flags = 0;
	/// Whether Ctrl+S saves the document while its window is focused.
	bool saveShortcut = true;
};

/**
 * @brief
 *  State of a document window after `beginDocumentWindow`.
 */
struct DocumentWindow {
	/// True when the window is open and not collapsed: its body is to be drawn.
	bool visible = false;
	/// True when the window has the keyboard focus on this frame (always false when not visible).
	bool focused = false;
};

/**
 * @brief
 *  Open the window of a document: title, unsaved marker, dock, focus request, tab menu, activation on focus and Ctrl+S.
 *
 * The caller draws the body while `visible` is true and always calls `ImGui::End()`.
 * @param[in,out] ioDocument The document the window shows.
 * @param[in] iEditor The editor owning the document, null when the document has none.
 * @param[in,out] ioOpen The open state of the window, cleared when the user closes its tab.
 * @param[in] iOptions Extra flags and the Ctrl+S setting of the window.
 * @return The visibility and the focus of the window on this frame.
 */
[[nodiscard]] auto beginDocumentWindow(Document& ioDocument, EditorLayer* iEditor, bool& ioOpen,
									   const DocumentWindowOptions& iOptions = {}) -> DocumentWindow;

}// namespace owl::nest
