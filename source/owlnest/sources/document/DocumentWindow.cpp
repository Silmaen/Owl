/**
 * @file DocumentWindow.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "DocumentWindow.h"

#include "Document.h"
#include "DocumentManager.h"
#include "EditorLayer.h"

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wreserved-identifier")
#include <imgui.h>
#include <imgui_internal.h>
OWL_DIAG_POP

#include <cstdint>
#include <tuple>

namespace owl::nest {

auto beginDocumentWindow(Document& ioDocument, EditorLayer* iEditor, bool& ioOpen,
						 const DocumentWindowOptions& iOptions) -> DocumentWindow {
	const auto display =
			(iEditor != nullptr) ? iEditor->getDocumentManager().displayTitleFor(&ioDocument) : ioDocument.title();
	const auto winTitle = documentWindowTitle(ioDocument.type(), display, static_cast<uint64_t>(ioDocument.id()));

	ImGuiWindowFlags flags = ImGuiWindowFlags_NoCollapse | iOptions.flags;
	if (ioDocument.isDirty())
		flags |= ImGuiWindowFlags_UnsavedDocument;

	if (const auto dockspaceId = ImGui::GetID("OwlDockSpace");
		const auto* centralNode = ImGui::DockBuilderGetCentralNode(dockspaceId))
		ImGui::SetNextWindowDockID(centralNode->ID, ImGuiCond_FirstUseEver);

	const bool wantFocus = ioDocument.consumeFocusRequest();
	if (wantFocus)
		ImGui::SetNextWindowFocus();
	const bool open = ImGui::Begin(winTitle.c_str(), &ioOpen, flags);
	if (iEditor != nullptr)
		iEditor->renderDocumentTabMenu(ioDocument);
	if (wantFocus) {
		ImGui::SetWindowFocus();
		if (iEditor != nullptr)
			iEditor->getDocumentManager().setActive(&ioDocument);
	}
	if (!open) {
		// A hidden tab has lost the focus: showing it again makes its document the active one.
		std::ignore = ioDocument.updateFocus(false);
		return {};
	}

	const bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
	if (ioDocument.updateFocus(focused) && iEditor != nullptr)
		iEditor->getDocumentManager().setActive(&ioDocument);
	if (focused && ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false) && iOptions.saveShortcut)
		std::ignore = ioDocument.save();
	return {.visible = true, .focused = focused};
}

}// namespace owl::nest
