/**
 * @file CrashReportPrompt.h
 * @author Silmaen
 * @date 17/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include <debug/CrashReporter.h>

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace owl::nest::panel {

/// New-issue page of Owl's repository, where a crash report is attached.
constexpr std::string_view g_newIssueUrl = "https://github.com/Silmaen/Owl/issues/new";

/**
 * @brief
 *  Modal shown at start when an earlier run crashed: what crashed, where its report folder is, and the way to pass it
 *  on (open the folder, open a pre-filled GitHub issue); nothing is sent by Owl Nest.
 */
class CrashReportPrompt final {
public:
	/**
	 * @brief
	 *  What the user asked this frame.
	 */
	enum struct Choice : uint8_t {
		None,///< Nothing this frame.
		OpenFolder,///< Show the folder of the selected report.
		ReportIssue,///< Open the pre-filled issue page of the selected report.
		Close,///< Close the modal: the reports shown are acknowledged.
	};

	/**
	 * @brief
	 *  Show the modal for these reports.
	 * @param[in] iReports The reports not acknowledged yet, newest first.
	 */
	void open(const std::vector<debug::CrashReport>& iReports);

	/**
	 * @brief
	 *  Check whether the modal is shown.
	 * @return True while open.
	 */
	[[nodiscard]] auto isOpen() const -> bool { return m_open; }

	/**
	 * @brief
	 *  The reports shown.
	 * @return The reports, newest first.
	 */
	[[nodiscard]] auto getReports() const -> const std::vector<debug::CrashReport>& { return m_reports; }

	/**
	 * @brief
	 *  The report the buttons act on.
	 * @return The selected report; the newest by default.
	 */
	[[nodiscard]] auto getSelected() const -> const debug::CrashReport&;

	/**
	 * @brief
	 *  Select the report the buttons act on.
	 * @param[in] iIndex Index in getReports(), clamped.
	 */
	void select(size_t iIndex);

	/**
	 * @brief
	 *  Draw the modal.
	 * @return What the user asked this frame.
	 */
	auto onImGuiRender() -> Choice;

private:
	/// The reports shown, newest first.
	std::vector<debug::CrashReport> m_reports;
	/// Index of the selected report.
	size_t m_selected = 0;
	/// True while the modal is shown.
	bool m_open = false;
	/// True until the ImGui popup is opened.
	bool m_openRequested = false;
};

}// namespace owl::nest::panel
