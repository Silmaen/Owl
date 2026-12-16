/**
 * @file SnapshotCommand.h
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "UndoCommand.h"

#include <cstddef>
#include <string>
#include <typeinfo>
#include <utility>

namespace owl::nest {

/**
 * @brief
 *  Undo command of a document whose whole content is copied before and after an edit.
 * @tparam Target The content the document edits; it is copyable and assignable.
 *
 * Mergeable commands of the same description that follow each other inside the merge window collapse into one that
 * keeps the first `before` and the last `after`.
 */
template<typename Target>
class SnapshotCommand final : public UndoCommand<Target> {
public:
	/**
	 * @brief
	 *  Build the command from the two states.
	 * @param[in] iBefore Content before the edit.
	 * @param[in] iAfter Content after the edit.
	 * @param[in] iDescription Text of the undo / redo entry.
	 * @param[in] iMerge True when a following command with the same description may be absorbed.
	 */
	SnapshotCommand(Target iBefore, Target iAfter, std::string iDescription, const bool iMerge = false)
		: m_before{std::move(iBefore)}, m_after{std::move(iAfter)}, m_description{std::move(iDescription)},
		  m_merge{iMerge} {}

	void undo(Target& ioTarget) override { ioTarget = m_before; }

	void redo(Target& ioTarget) override { ioTarget = m_after; }

	[[nodiscard]] auto description() const -> std::string override { return m_description; }

	[[nodiscard]] auto typeId() const -> size_t override {
		return m_merge ? typeid(SnapshotCommand).hash_code() : size_t{0};
	}

	[[nodiscard]] auto mergeWith(const UndoCommand<Target>& iOther) -> bool override {
		const auto* other = dynamic_cast<const SnapshotCommand*>(&iOther);
		if (!m_merge || other == nullptr || !other->m_merge || other->m_description != m_description)
			return false;
		m_after = other->m_after;
		return true;
	}

private:
	/// Content before the edit.
	Target m_before;
	/// Content after the edit.
	Target m_after;
	/// Text of the undo / redo entry.
	std::string m_description;
	/// True when a following command with the same description may be absorbed.
	bool m_merge;
};

}// namespace owl::nest
