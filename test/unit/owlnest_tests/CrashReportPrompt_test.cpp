/**
 * @file CrashReportPrompt_test.cpp
 * @author Silmaen
 * @date 17/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "panel/CrashReportPrompt.h"
#include "testHelper.h"

#include <gtest/gtest.h>

#include <vector>

using owl::debug::CrashReport;
using owl::nest::panel::CrashReportPrompt;

namespace {
auto report(const char* iFolder) -> CrashReport {
	CrashReport result;
	result.folder = iFolder;
	return result;
}
}// namespace

TEST(CrashReportPrompt, OpensOnlyWithReports) {
	CrashReportPrompt prompt;
	prompt.open({});
	EXPECT_FALSE(prompt.isOpen());
	EXPECT_TRUE(prompt.getSelected().folder.empty());
	prompt.open({report("a")});
	EXPECT_TRUE(prompt.isOpen());
}

TEST(CrashReportPrompt, SelectsTheNewestThenTheChosenOne) {
	CrashReportPrompt prompt;
	prompt.open({report("new"), report("old")});
	EXPECT_EQ(prompt.getSelected().folder, "new");
	prompt.select(1);
	EXPECT_EQ(prompt.getSelected().folder, "old");
	prompt.select(7);
	EXPECT_EQ(prompt.getSelected().folder, "old");
	prompt.open({report("again")});
	EXPECT_EQ(prompt.getSelected().folder, "again");
}

TEST(CrashReportPrompt, ReportsGoToTheRepositoryOfOwl) {
	EXPECT_TRUE(owl::nest::panel::g_newIssueUrl.starts_with("https://github.com/"));
	EXPECT_TRUE(owl::nest::panel::g_newIssueUrl.ends_with("/issues/new"));
}
