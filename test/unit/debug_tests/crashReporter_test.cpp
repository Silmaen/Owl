/**
 * @file crashReporter_test.cpp
 * @author Silmaen
 * @date 17/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <debug/CrashReporter.h>

#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

using namespace owl::debug;

namespace {

[[maybe_unused]] auto readAll(const std::filesystem::path& iFile) -> std::string {
	std::ifstream stream{iFile, std::ios::binary};
	return {std::istreambuf_iterator<char>{stream}, std::istreambuf_iterator<char>{}};
}

auto freshFolder(const std::string& iName) -> std::filesystem::path {
	const auto folder = std::filesystem::temp_directory_path() / "owl_crash_tests" / iName;
	std::filesystem::remove_all(folder);
	std::filesystem::create_directories(folder);
	return folder;
}

void fakeReport(const std::filesystem::path& iRoot, const std::string& iName, const std::string& iReason) {
	std::filesystem::create_directories(iRoot / iName);
	std::ofstream{iRoot / iName / "report.txt"} << "Owl crash report\napplication: Game\nreason: " << iReason
												<< "\nstack:\n";
}

class CrashReporterTest : public ::testing::Test {
protected:
	void TearDown() override {
		uninstallCrashReporter();
		setCrashDetail("application", "");
	}
};

}// namespace

TEST_F(CrashReporterTest, ReportHoldsDetailsReasonStackAndLog) {
#ifdef OWL_PLATFORM_WEB
	GTEST_SKIP() << "The browser has no crash handler: the reporter is not installed.";
#else
	owl::core::Log::init(owl::core::Log::Level::Off);
	const auto root = freshFolder("report");
	const auto log = root.parent_path() / "report.log";
	std::ofstream{log} << "first line of the log\n";
	installCrashReporter(root / "reports", log);
	ASSERT_TRUE(isCrashReporterInstalled());
	setCrashDetail("application", "Crash Test");
	setCrashDetail("gpu", "line one\nline two");

	const auto folder = writeCrashReport("test reason");

	ASSERT_FALSE(folder.empty());
	const auto report = readAll(folder / "report.txt");
	EXPECT_NE(report.find("application: Crash Test\n"), std::string::npos);
	EXPECT_NE(report.find("gpu: line one line two\n"), std::string::npos);
	EXPECT_NE(report.find("engine: "), std::string::npos);
	EXPECT_NE(report.find("system: "), std::string::npos);
	EXPECT_NE(report.find("reason: test reason\nstack:\n  #0 "), std::string::npos);
	const auto copy = readAll(folder / "Owl.log");
	EXPECT_NE(copy.find("first line of the log"), std::string::npos);
	EXPECT_NE(copy.find("reason: test reason"), std::string::npos);
	std::filesystem::remove(log);
#endif
}

TEST_F(CrashReporterTest, NothingWrittenWithoutReporter) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	EXPECT_FALSE(isCrashReporterInstalled());
	EXPECT_TRUE(writeCrashReport("no reporter").empty());
}

TEST_F(CrashReporterTest, PendingReportsNewestFirstUntilAcknowledged) {
	const auto root = freshFolder("pending");
	fakeReport(root, "100-1", "old");
	fakeReport(root, "300-1", "new");
	fakeReport(root, "200-1", "middle");
	std::filesystem::create_directories(root / "not-a-report");

	auto reports = pendingCrashReports(root);

	ASSERT_EQ(reports.size(), 3u);
	EXPECT_EQ(reports[0].reason, "new");
	EXPECT_EQ(reports[0].application, "Game");
	EXPECT_EQ(reports[0].time, 300);
	EXPECT_EQ(reports[2].reason, "old");
	acknowledgeCrashReport(reports[0]);
	reports = pendingCrashReports(root);
	ASSERT_EQ(reports.size(), 2u);
	EXPECT_EQ(reports[0].reason, "middle");
	EXPECT_TRUE(exists(root / "300-1" / "report.txt"));
}

TEST_F(CrashReporterTest, PruningKeepsNewestReports) {
	const auto root = freshFolder("prune");
	for (const auto* name: {"10-1", "40-1", "20-1", "30-1"}) fakeReport(root, name, name);

	pruneCrashReports(root, 2);

	EXPECT_FALSE(exists(root / "10-1"));
	EXPECT_FALSE(exists(root / "20-1"));
	EXPECT_TRUE(exists(root / "30-1"));
	EXPECT_TRUE(exists(root / "40-1"));
}

TEST_F(CrashReporterTest, IssueUrlCarriesReasonReportAndFolder) {
	const auto root = freshFolder("issue");
	fakeReport(root, "500-7", "signal 11 (SIGSEGV) at 0x0");
	const auto reports = pendingCrashReports(root);
	ASSERT_EQ(reports.size(), 1u);

	const auto url = crashIssueUrl(reports[0], "https://example.org/issues/new");

	EXPECT_TRUE(url.starts_with("https://example.org/issues/new?title=Crash%3A%20signal%2011%20%28SIGSEGV%29"));
	EXPECT_NE(url.find("&body=%60%60%60%0AOwl%20crash%20report"), std::string::npos);
	EXPECT_NE(url.find("500-7"), std::string::npos);
	EXPECT_EQ(url.find(' '), std::string::npos);
	EXPECT_EQ(url.find('\n'), std::string::npos);
}

TEST_F(CrashReporterTest, LongReportCutInIssue) {
	const auto root = freshFolder("long");
	fakeReport(root, "1-1", "long");
	{
		std::ofstream report{root / "1-1" / "report.txt", std::ios::app};
		for (int i = 0; i < 2000; ++i) report << "  #" << i << " 0x1234 /a/very/long/module/path.so (symbol)\n";
	}
	const auto url = crashIssueUrl(pendingCrashReports(root)[0], "https://example.org/new");
	EXPECT_LT(url.size(), 20000u);
	EXPECT_NE(url.find("%0A...%0A"), std::string::npos);
}

#if defined(OWL_PLATFORM_LINUX) && !defined(OWL_SANITIZER)
TEST_F(CrashReporterTest, FatalSignalLeavesReport) {
	// A fork: the child keeps the temporary folder of this process, a re-run would get one of its own.
	GTEST_FLAG_SET(death_test_style, "fast");
	const auto root = freshFolder("signal");
	EXPECT_EXIT(
			{
				installCrashReporter(root, {});
				setCrashDetail("application", "Doomed");
				std::raise(SIGSEGV);
				std::exit(0);
			},
			::testing::KilledBySignal(SIGSEGV), "");
	const auto reports = pendingCrashReports(root);
	ASSERT_EQ(reports.size(), 1u);
	EXPECT_EQ(reports[0].application, "Doomed");
	EXPECT_TRUE(reports[0].reason.starts_with("signal 11 (SIGSEGV)"));
	EXPECT_NE(readAll(reports[0].folder / "report.txt").find("  #0 "), std::string::npos);
}
#endif

TEST_F(CrashReporterTest, ReportWithWindowsLineEndsIsRead) {
	const auto root = freshFolder("crlf");
	std::filesystem::create_directories(root / "100-1");
	std::ofstream{root / "100-1" / "report.txt", std::ios::binary}
			<< "Owl crash report\r\napplication: Game\r\nreason: abort\r\nstack:\r\n";
	const auto reports = pendingCrashReports(root);
	ASSERT_EQ(reports.size(), 1u);
	EXPECT_EQ(reports[0].reason, "abort");
	EXPECT_EQ(reports[0].application, "Game");
}
