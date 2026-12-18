/**
 * @file CrashReporter.h
 * @author Silmaen
 * @date 17/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include "core/Core.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

/**
 * @brief
 *  Local crash reports: a crash leaves a folder the user passes on, nothing leaves the machine by itself.
 *
 * Once installed, a fatal signal (Linux, Android), an unhandled exception (Windows), an uncaught C++ exception or an
 * abort writes `<root>/<time>-<process>/report.txt` (the details below, the reason, the call stack as module, offset
 * and symbol when the module exports one) and a copy of the log, then lets the system end the process as usual. The
 * WebAssembly build installs nothing.
 */
namespace owl::debug {

/**
 * @brief
 *  A report folder left by a crash.
 */
struct CrashReport {
	/// The report folder.
	std::filesystem::path folder;
	/// What crashed: the reason line of the report (`signal 11 (SIGSEGV) at 0x0`, `uncaught exception: ...`).
	std::string reason;
	/// The application named in the report.
	std::string application;
	/// Seconds since the epoch at the crash, from the folder name.
	int64_t time = 0;
};

/**
 * @brief
 *  Install the crash handlers of the process; a second call only changes the folders.
 * @param[in] iReportRoot Folder of the reports, created at the crash.
 * @param[in] iLogFile Log file copied into each report, and that receives the reason and the stack too; empty for
 *  none.
 */
OWL_API void installCrashReporter(const std::filesystem::path& iReportRoot, const std::filesystem::path& iLogFile);

/**
 * @brief
 *  Restore the handlers found at the installation.
 */
OWL_API void uninstallCrashReporter();

/**
 * @brief
 *  Whether the crash handlers are installed.
 * @return True between installCrashReporter() and uninstallCrashReporter().
 */
[[nodiscard]] OWL_API auto isCrashReporterInstalled() -> bool;

/**
 * @brief
 *  Record a detail written at the top of every report (`application`, `gpu`, `renderer`...); an empty value
 *  removes it.
 *
 * The details are formatted here, never in the crash handler: a crash reads the last complete copy.
 * @param[in] iKey Name of the detail.
 * @param[in] iValue Its value, on one line.
 */
OWL_API void setCrashDetail(std::string_view iKey, std::string_view iValue);

/**
 * @brief
 *  Write a report now, with the stack of the calling thread, as a crash does; the process goes on.
 * @param[in] iReason The reason line of the report.
 * @return The report folder, empty when the reporter is not installed or the folder cannot be written.
 */
OWL_API auto writeCrashReport(std::string_view iReason) -> std::filesystem::path;

/**
 * @brief
 *  The reports of a folder not acknowledged yet, newest first.
 * @param[in] iReportRoot Folder of the reports.
 * @return The reports.
 */
[[nodiscard]] OWL_API auto pendingCrashReports(const std::filesystem::path& iReportRoot) -> std::vector<CrashReport>;

/**
 * @brief
 *  Mark a report as seen: pendingCrashReports() leaves it out, the folder stays.
 * @param[in] iReport The report.
 */
OWL_API void acknowledgeCrashReport(const CrashReport& iReport);

/**
 * @brief
 *  Remove the oldest report folders beyond a count.
 * @param[in] iReportRoot Folder of the reports.
 * @param[in] iKept Number of report folders kept.
 */
OWL_API void pruneCrashReports(const std::filesystem::path& iReportRoot, size_t iKept);

/**
 * @brief
 *  A new-issue page pre-filled with a report: its reason as the title, its details and the first frames of its stack
 *  as the body, and where the folder to attach is.
 * @param[in] iReport The report.
 * @param[in] iNewIssueUrl The new-issue page of the project (`https://github.com/<owner>/<repo>/issues/new`).
 * @return The URL, query encoded.
 */
[[nodiscard]] OWL_API auto crashIssueUrl(const CrashReport& iReport, std::string_view iNewIssueUrl) -> std::string;

}// namespace owl::debug
