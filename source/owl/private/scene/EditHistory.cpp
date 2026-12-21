/**
 * @file EditHistory.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "scene/EditHistory.h"

#include <algorithm>
#include <cstddef>
#include <ranges>
#include <string>
#include <utility>

namespace owl::scene {

EditHistory::EditHistory(const size_t iMaxDepth) : m_maxDepth{std::max<size_t>(iMaxDepth, 1)} {}

void EditHistory::push(const std::string& iName, const Action& iRedo, const Action& iUndo) {
	if (m_depth > 0) {
		m_group.steps.emplace_back(iRedo, iUndo);
		return;
	}
	m_redo.clear();
	Entry entry{.name = iName, .steps = {}};
	entry.steps.emplace_back(iRedo, iUndo);
	m_undo.push_back(std::move(entry));
	while (m_undo.size() > m_maxDepth) m_undo.pop_front();
}

void EditHistory::apply(const std::string& iName, const Action& iRedo, const Action& iUndo) {
	if (iRedo)
		iRedo();
	push(iName, iRedo, iUndo);
}

void EditHistory::record(const std::string& iName, const Action& iRedo, const Action& iUndo) {
	push(iName, iRedo, iUndo);
}

auto EditHistory::undo() -> bool {
	if (m_undo.empty())
		return false;
	auto entry = std::move(m_undo.back());
	m_undo.pop_back();
	for (const auto& step: entry.steps | std::views::reverse)
		if (step.second)
			step.second();
	m_redo.push_back(std::move(entry));
	return true;
}

auto EditHistory::redo() -> bool {
	if (m_redo.empty())
		return false;
	auto entry = std::move(m_redo.back());
	m_redo.pop_back();
	for (const auto& step: entry.steps)
		if (step.first)
			step.first();
	m_undo.push_back(std::move(entry));
	return true;
}

void EditHistory::beginGroup(const std::string& iName) {
	if (m_depth == 0) {
		m_group = Entry{.name = iName, .steps = {}};
	}
	++m_depth;
}

auto EditHistory::endGroup() -> bool {
	if (m_depth == 0)
		return false;
	if (--m_depth > 0)
		return true;
	if (!m_group.steps.empty()) {
		m_redo.clear();
		m_undo.push_back(std::move(m_group));
		while (m_undo.size() > m_maxDepth) m_undo.pop_front();
	}
	m_group = Entry{};
	return true;
}

auto EditHistory::getUndoName() const -> std::string { return m_undo.empty() ? std::string{} : m_undo.back().name; }

auto EditHistory::getRedoName() const -> std::string { return m_redo.empty() ? std::string{} : m_redo.back().name; }

void EditHistory::setMaxDepth(const size_t iMaxDepth) {
	m_maxDepth = std::max<size_t>(iMaxDepth, 1);
	while (m_undo.size() > m_maxDepth) m_undo.pop_front();
}

void EditHistory::clear() {
	m_undo.clear();
	m_redo.clear();
	m_group = Entry{};
	m_depth = 0;
}

}// namespace owl::scene
