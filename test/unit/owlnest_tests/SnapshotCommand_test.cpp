/**
 * @file SnapshotCommand_test.cpp
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "SnapshotCommand.h"
#include "UndoManager.h"
#include "testHelper.h"

#include <gtest/gtest.h>

#include <string>

using namespace owl;
using namespace owl::nest;

namespace {
using TextCommand = SnapshotCommand<std::string>;
}

TEST(SnapshotCommand, UndoAndRedoRestoreTheTwoStates) {
	UndoManager<std::string> history;
	std::string text{"after"};
	history.push(mkUniq<TextCommand>("before", "after", "Edit"));
	history.undo(text);
	EXPECT_EQ(text, "before");
	history.redo(text);
	EXPECT_EQ(text, "after");
	EXPECT_EQ(history.undoDescription(), "Edit");
}

TEST(SnapshotCommand, MergeableEditsOfTheSameKindCollapseIntoOne) {
	UndoManager<std::string> history;
	std::string text{"c"};
	history.push(mkUniq<TextCommand>("a", "b", "Drag", true));
	history.push(mkUniq<TextCommand>("b", "c", "Drag", true));
	history.undo(text);
	EXPECT_EQ(text, "a");
	EXPECT_FALSE(history.canUndo());
	history.redo(text);
	EXPECT_EQ(text, "c");
}

TEST(SnapshotCommand, EditsWithAnotherDescriptionOrNoMergeStaySeparate) {
	UndoManager<std::string> history;
	history.push(mkUniq<TextCommand>("a", "b", "Drag", true));
	history.push(mkUniq<TextCommand>("b", "c", "Drop", true));
	history.push(mkUniq<TextCommand>("c", "d", "Drop"));
	history.push(mkUniq<TextCommand>("d", "e", "Drop"));
	std::string text{"e"};
	history.undo(text);
	EXPECT_EQ(text, "d");
	history.undo(text);
	EXPECT_EQ(text, "c");
	history.undo(text);
	EXPECT_EQ(text, "b");
	history.undo(text);
	EXPECT_EQ(text, "a");
	EXPECT_FALSE(history.canUndo());
}
