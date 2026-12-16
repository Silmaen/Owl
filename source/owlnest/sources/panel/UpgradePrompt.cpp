/**
 * @file UpgradePrompt.cpp
 * @author Silmaen
 * @date 16/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "UpgradePrompt.h"

#include <core/Core.h>
#include <gui/IconFont.h>
#include <gui/widgets/IconButton.h>
#include <imgui.h>

#include <algorithm>
#include <cstddef>
#include <map>
#include <string>
#include <string_view>
#include <utility>

namespace owl::nest::panel {

namespace {
constexpr const char* g_popupName = "Upgrade Project?";
constexpr size_t g_listedFiles = 8;

void listFiles(const UpgradePlan& iPlan, const UpgradeState iState) {
	size_t listed = 0;
	for (const auto& file: iPlan.files) {
		if (file.state != iState)
			continue;
		if (++listed > g_listedFiles) {
			ImGui::BulletText("... and %zu more", iPlan.countOf(iState) - g_listedFiles);
			return;
		}
		ImGui::BulletText("%s  (%s, version %u)", file.path.generic_string().c_str(), std::string{file.format}.c_str(),
						  file.version);
	}
}

void listFormats(const UpgradePlan& iPlan) {
	std::map<std::string_view, std::pair<size_t, uint32_t>> byFormat;
	for (const auto& file: iPlan.files) {
		if (file.state != UpgradeState::Older)
			continue;
		auto& [count, current] = byFormat[file.format];
		++count;
		current = file.current;
	}
	for (const auto& [format, entry]: byFormat)
		ImGui::BulletText("%s: %zu file(s), to version %u", std::string{format}.c_str(), entry.first, entry.second);
}

}// namespace

void UpgradePrompt::open(UpgradePlan iPlan) {
	m_plan = std::move(iPlan);
	m_open = true;
	m_openRequested = true;
}

auto UpgradePrompt::onImGuiRender() -> Choice {
	if (!m_open)
		return Choice::None;
	if (m_openRequested) {
		ImGui::OpenPopup(g_popupName);
		m_openRequested = false;
	}
	Choice choice = Choice::None;
	if (ImGui::BeginPopupModal(g_popupName, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
		const auto recorded = m_plan.recordedEngineVersion.empty() ? std::string{"an earlier Owl"}
																   : "Owl " + m_plan.recordedEngineVersion;
		const auto width = ImGui::GetFontSize() * 10.f;
		if (m_plan.isBlocked()) {
			ImGui::Text("This project holds files written by a newer Owl than %s:", getVersionString().c_str());
			listFiles(m_plan, UpgradeState::Newer);
			ImGui::Spacing();
			ImGui::TextUnformatted("Open it with that version; nothing will be migrated here.");
			ImGui::Spacing();
			if (gui::widgets::button("Close",
									 {.glyph = gui::icon::x, .label = "Close", .primary = true, .width = width}))
				choice = Choice::Skip;
		} else {
			ImGui::Text("This project was written by %s. Owl %s reads it, and can migrate its files:", recorded.c_str(),
						getVersionString().c_str());
			listFormats(m_plan);
			if (m_plan.countOf(UpgradeState::Invalid) > 0) {
				ImGui::Spacing();
				ImGui::TextUnformatted("These files have an unreadable FormatVersion and stay as they are:");
				listFiles(m_plan, UpgradeState::Invalid);
			}
			ImGui::Spacing();
			ImGui::TextUnformatted("The project folder is copied next to it first.");
			ImGui::Spacing();
			if (gui::widgets::button(
						"Back Up and Upgrade",
						{.glyph = gui::icon::save, .label = "Back Up and Upgrade", .primary = true, .width = width}))
				choice = Choice::Upgrade;
			ImGui::SameLine();
			if (gui::widgets::button("Not Now", {.glyph = gui::icon::x, .label = "Not Now", .width = width}))
				choice = Choice::Skip;
		}
		if (choice != Choice::None) {
			m_open = false;
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	}
	return choice;
}

}// namespace owl::nest::panel
