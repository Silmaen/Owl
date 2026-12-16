/**
 * @file HistoryDocument.h
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "FileDocument.h"

#include <filesystem>

namespace owl::nest {

/**
 * @brief
 *  File document whose edits go through its own `UndoManager` of whole-content snapshots.
 * @tparam Content The content the document edits.
 * @tparam Base The document class to extend, `FileDocument` or a class derived from it.
 *
 * It owns the history, the dirty flag, the undo and redo of the editor's Edit menu and the reset after a load. A
 * document refreshes its views in `onHistoryApplied`.
 */
template<typename Content, typename Base = FileDocument>
class HistoryDocument : public Base {
public:
	/**
	 * @brief
	 *  Whether the history has unsaved edits.
	 * @return True when dirty.
	 */
	[[nodiscard]] auto isDirty() const -> bool override { return m_undo.isDirty(); }

	/**
	 * @brief
	 *  Whether an edit can be undone.
	 * @return True when the history has one.
	 */
	[[nodiscard]] auto canUndo() const -> bool override { return m_undo.canUndo(); }

	/**
	 * @brief
	 *  Whether an edit can be redone.
	 * @return True when the history has one.
	 */
	[[nodiscard]] auto canRedo() const -> bool override { return m_undo.canRedo(); }

	/**
	 * @brief
	 *  Undo the last edit.
	 */
	void performUndo() override {
		beforeHistoryStep();
		if (!m_undo.canUndo())
			return;
		m_undo.undo(historyContent());
		onHistoryApplied();
	}

	/**
	 * @brief
	 *  Redo the last undone edit.
	 */
	void performRedo() override {
		beforeHistoryStep();
		if (!m_undo.canRedo())
			return;
		m_undo.redo(historyContent());
		onHistoryApplied();
	}

protected:
	/**
	 * @brief
	 *  The content `performUndo` and `performRedo` restore.
	 * @return The content.
	 */
	[[nodiscard]] virtual auto historyContent() -> Content& = 0;

	/**
	 * @brief
	 *  Called before an undo or redo, even when there is nothing to undo or redo.
	 */
	virtual void beforeHistoryStep() {}

	/**
	 * @brief
	 *  Called after an undo or redo changed the content.
	 */
	virtual void onHistoryApplied() {}

	/**
	 * @brief
	 *  Forget the history of a content just loaded: it is the saved state.
	 */
	void resetHistory() {
		m_undo.clear();
		m_undo.markSaved();
	}

	/**
	 * @brief
	 *  The file is written: the history is the saved state.
	 * @param[in] iPath The file written.
	 */
	void onSaved(const std::filesystem::path& iPath) override {
		Base::onSaved(iPath);
		m_undo.markSaved();
		onWritten(iPath);
	}

	/**
	 * @brief
	 *  Called once the file is written and the history marked saved.
	 * @param[in] iPath The file written.
	 */
	virtual void onWritten([[maybe_unused]] const std::filesystem::path& iPath) {}

	/// Undo / redo history of the content.
	UndoManager<Content> m_undo;
};

}// namespace owl::nest
