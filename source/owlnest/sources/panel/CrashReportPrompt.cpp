/**
 * @file CrashReportPrompt.cpp
 * @author Silmaen
 * @date 17/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "CrashReportPrompt.h"

#include <gui/IconFont.h>
#include <gui/widgets/IconButton.h>
#include <imgui.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <format>
#include <string>

namespace owl::nest::panel {

namespace {
constexpr const char* g_popupName = "Owl Nest Crashed";

auto dateOf(const debug::CrashReport& iReport) -> std::string {
	if (iReport.time <= 0)
		return "unknown date";
	const std::chrono::sys_seconds time{std::chrono::seconds{iReport.time}};
	return std::format("{:%Y-%m-%d %H:%M} UTC", time);
}

}// namespace

void CrashReportPrompt::open(const std::vector<debug::CrashReport>& iReports) {
	m_reports = iReports;
	m_selected = 0;
	m_open = !m_reports.empty();
	m_openRequested = m_open;
}

auto CrashReportPrompt::getSelected() const -> const debug::CrashReport& {
	static const debug::CrashReport none{};
	return m_reports.empty() ? none : m_reports[std::min(m_selected, m_reports.size() - 1)];
}

void CrashReportPrompt::select(const size_t iIndex) {
	m_selected = m_reports.empty() ? 0 : std::min(iIndex, m_reports.size() - 1);
}

auto CrashReportPrompt::onImGuiRender() -> Choice {
	if (!m_open)
		return Choice::None;
	if (m_openRequested) {
		ImGui::OpenPopup(g_popupName);
		m_openRequested = false;
	}
	Choice choice = Choice::None;
	if (ImGui::BeginPopupModal(g_popupName, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
		ImGui::TextUnformatted("An earlier run of Owl Nest ended with a crash and left a report on this computer.");
		ImGui::TextUnformatted("Nothing was sent: attach the report folder to an issue to help fix it.");
		ImGui::Spacing();
		for (size_t index = 0; index < m_reports.size(); ++index) {
			const auto& report = m_reports[index];
			const auto label =
					std::format("{}  {}##crash{}", dateOf(report),
								report.reason.empty() ? std::string{"unknown reason"} : report.reason, index);
			if (ImGui::Selectable(label.c_str(), index == m_selected))
				m_selected = index;
		}
		ImGui::Spacing();
		ImGui::TextDisabled("%s", getSelected().folder.string().c_str());
		ImGui::Spacing();
		const float width = ImGui::GetFontSize() * 9.f;
		if (gui::widgets::button("Open Folder",
								 {.glyph = gui::icon::folderOpen, .label = "Open Folder", .width = width}))
			choice = Choice::OpenFolder;
		ImGui::SameLine();
		if (gui::widgets::button(
					"Report on GitHub",
					{.glyph = gui::icon::externalLink, .label = "Report on GitHub", .primary = true, .width = width}))
			choice = Choice::ReportIssue;
		ImGui::SameLine();
		if (gui::widgets::button("Close", {.glyph = gui::icon::x, .label = "Close", .width = width})) {
			choice = Choice::Close;
			m_open = false;
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	}
	return choice;
}

}// namespace owl::nest::panel
