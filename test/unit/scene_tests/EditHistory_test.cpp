/**
 * @file EditHistory_test.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <scene/EditHistory.h>

#include <string>
#include <utility>

using owl::scene::EditHistory;

namespace {

struct Counter {
	int value{0};

	[[nodiscard]] auto add(const int iAmount) -> std::pair<EditHistory::Action, EditHistory::Action> {
		return {[this, iAmount]() -> void { value += iAmount; }, [this, iAmount]() -> void { value -= iAmount; }};
	}
};

}// namespace

TEST(EditHistory, AnEditIsAppliedThenRevertedAndAppliedAgain) {
	EditHistory history;
	Counter counter;
	const auto [redo, undo] = counter.add(5);
	history.apply("Add five", redo, undo);
	EXPECT_EQ(counter.value, 5);
	EXPECT_TRUE(history.canUndo());
	EXPECT_EQ(history.getUndoName(), "Add five");
	EXPECT_TRUE(history.undo());
	EXPECT_EQ(counter.value, 0);
	EXPECT_TRUE(history.canRedo());
	EXPECT_EQ(history.getRedoName(), "Add five");
	EXPECT_TRUE(history.redo());
	EXPECT_EQ(counter.value, 5);
	EXPECT_FALSE(history.redo());
}

TEST(EditHistory, ARecordedEditIsNotRunAgainAtOnce) {
	EditHistory history;
	Counter counter;
	counter.value = 3;
	const auto [redo, undo] = counter.add(3);
	history.record("Made", redo, undo);
	EXPECT_EQ(counter.value, 3);
	history.undo();
	EXPECT_EQ(counter.value, 0);
}

TEST(EditHistory, ANewEditEmptiesTheRedoStack) {
	EditHistory history;
	Counter counter;
	for (const int amount: {1, 2}) {
		const auto [redo, undo] = counter.add(amount);
		history.apply("e", redo, undo);
	}
	history.undo();
	EXPECT_EQ(history.getRedoCount(), 1u);
	const auto [redo, undo] = counter.add(10);
	history.apply("f", redo, undo);
	EXPECT_EQ(history.getRedoCount(), 0u);
	EXPECT_EQ(history.getUndoCount(), 2u);
	EXPECT_EQ(counter.value, 11);
}

TEST(EditHistory, AGroupIsOneEntryUndoneInReverse) {
	EditHistory history;
	std::string log;
	history.beginGroup("Move both");
	EXPECT_TRUE(history.isGrouping());
	for (const char letter: {'a', 'b'}) {
		history.apply(
				"step", [&log, letter]() -> void { log += letter; },
				[&log, letter]() -> void { log += static_cast<char>(letter - 32); });
	}
	history.beginGroup("inner");
	EXPECT_TRUE(history.endGroup());
	EXPECT_EQ(history.getUndoCount(), 0u);
	EXPECT_TRUE(history.endGroup());
	EXPECT_FALSE(history.isGrouping());
	EXPECT_EQ(history.getUndoCount(), 1u);
	EXPECT_EQ(history.getUndoName(), "Move both");
	history.undo();
	EXPECT_EQ(log, "abBA");
	history.redo();
	EXPECT_EQ(log, "abBAab");
	EXPECT_FALSE(history.endGroup());
	history.beginGroup("empty");
	EXPECT_TRUE(history.endGroup());
	EXPECT_EQ(history.getUndoCount(), 1u);
}

TEST(EditHistory, TheDepthBoundsTheEntriesKept) {
	EditHistory history{3};
	Counter counter;
	for (int i = 0; i < 5; ++i) {
		const auto [redo, undo] = counter.add(1);
		history.apply("e", redo, undo);
	}
	EXPECT_EQ(history.getUndoCount(), 3u);
	history.setMaxDepth(2);
	EXPECT_EQ(history.getUndoCount(), 2u);
	EXPECT_EQ(history.getMaxDepth(), 2u);
	history.setMaxDepth(0);
	EXPECT_EQ(history.getMaxDepth(), 1u);
	history.clear();
	EXPECT_FALSE(history.canUndo());
	EXPECT_FALSE(history.canRedo());
	EXPECT_TRUE(history.getUndoName().empty());
	EXPECT_FALSE(history.undo());
}
