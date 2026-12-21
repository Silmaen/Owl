/**
 * @file EditHistory.h
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"

#include <cstddef>
#include <deque>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace owl::scene {

/**
 * @brief
 *  An undo and redo stack of the edits a game lets its player make (a level editor, a base builder): each entry is a
 *  named pair of actions. It belongs to the game and knows nothing of Owl Nest, whose `UndoManager` stays the editor's.
 *
 * A new edit empties the redo stack; the stack keeps the `getMaxDepth()` latest edits. Edits between `beginGroup` and
 * `endGroup` are one entry, undone and redone together.
 */
class OWL_API EditHistory final {
public:
	/// What an entry runs to apply or to revert an edit.
	using Action = std::function<void()>;

	/**
	 * @brief
	 *  Create an empty history.
	 * @param[in] iMaxDepth Number of edits kept.
	 */
	explicit EditHistory(size_t iMaxDepth = g_defaultDepth);

	/// Number of edits kept by default.
	static constexpr size_t g_defaultDepth = 100;

	/**
	 * @brief
	 *  Run an edit and record it.
	 * @param[in] iName Name of the edit, what an Undo button shows.
	 * @param[in] iRedo Applies the edit; run now, and again by `redo`.
	 * @param[in] iUndo Reverts the edit.
	 */
	void apply(const std::string& iName, const Action& iRedo, const Action& iUndo);

	/**
	 * @brief
	 *  Record an edit already made.
	 * @param[in] iName Name of the edit.
	 * @param[in] iRedo Applies the edit again.
	 * @param[in] iUndo Reverts the edit.
	 */
	void record(const std::string& iName, const Action& iRedo, const Action& iUndo);

	/**
	 * @brief
	 *  Revert the latest edit.
	 * @return True when there was one.
	 */
	auto undo() -> bool;

	/**
	 * @brief
	 *  Apply again the latest edit reverted.
	 * @return True when there was one.
	 */
	auto redo() -> bool;

	/**
	 * @brief
	 *  Start an entry made of several edits; groups nest, the outermost one is the entry.
	 * @param[in] iName Name of the entry.
	 */
	void beginGroup(const std::string& iName);

	/**
	 * @brief
	 *  Close the group: its edits become one entry (nothing for an empty group).
	 * @return True when a group was open.
	 */
	auto endGroup() -> bool;

	/**
	 * @brief
	 *  Whether a group is open.
	 * @return True between `beginGroup` and its `endGroup`.
	 */
	[[nodiscard]] auto isGrouping() const -> bool { return m_depth > 0; }

	/**
	 * @brief
	 *  Whether an edit can be reverted.
	 * @return True when the undo stack is not empty.
	 */
	[[nodiscard]] auto canUndo() const -> bool { return !m_undo.empty(); }

	/**
	 * @brief
	 *  Whether an edit can be applied again.
	 * @return True when the redo stack is not empty.
	 */
	[[nodiscard]] auto canRedo() const -> bool { return !m_redo.empty(); }

	/**
	 * @brief
	 *  Name of the edit `undo` reverts.
	 * @return The name, empty when there is none.
	 */
	[[nodiscard]] auto getUndoName() const -> std::string;

	/**
	 * @brief
	 *  Name of the edit `redo` applies.
	 * @return The name, empty when there is none.
	 */
	[[nodiscard]] auto getRedoName() const -> std::string;

	/**
	 * @brief
	 *  Number of edits that can be reverted.
	 * @return The size of the undo stack.
	 */
	[[nodiscard]] auto getUndoCount() const -> size_t { return m_undo.size(); }

	/**
	 * @brief
	 *  Number of edits that can be applied again.
	 * @return The size of the redo stack.
	 */
	[[nodiscard]] auto getRedoCount() const -> size_t { return m_redo.size(); }

	/**
	 * @brief
	 *  Number of edits kept.
	 * @return The depth.
	 */
	[[nodiscard]] auto getMaxDepth() const -> size_t { return m_maxDepth; }

	/**
	 * @brief
	 *  Change the number of edits kept (at least 1); the oldest ones beyond it are dropped.
	 * @param[in] iMaxDepth The depth.
	 */
	void setMaxDepth(size_t iMaxDepth);

	/**
	 * @brief
	 *  Forget every edit, and close the open group.
	 */
	void clear();

private:
	/// One entry: the steps of an edit or of a group, in the order they were made.
	struct Entry {
		/// Name shown to the player.
		std::string name;
		/// The actions that apply and revert each step.
		std::vector<std::pair<Action, Action>> steps;
	};

	/**
	 * @brief
	 *  Add an edit to the open group or push it as an entry.
	 * @param[in] iName Name of the edit.
	 * @param[in] iRedo Applies the edit.
	 * @param[in] iUndo Reverts the edit.
	 */
	void push(const std::string& iName, const Action& iRedo, const Action& iUndo);

	/// Entries that can be reverted, the latest last.
	std::deque<Entry> m_undo;
	/// Entries that can be applied again, the next one last.
	std::vector<Entry> m_redo;
	/// The group being made.
	Entry m_group;
	/// Nesting of the open groups.
	size_t m_depth{0};
	/// Number of entries kept.
	size_t m_maxDepth;
};

}// namespace owl::scene
