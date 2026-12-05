/**
 * @file Backstage.cpp
 * @author Silmaen
 * @date 11/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "Backstage.h"

#include <core/Core.h>
#include <gui/IconBank.h>
#include <gui/IconFont.h>
#include <gui/UiLayer.h>
#include <gui/utils.h>
#include <gui/widgets/IconButton.h>
#include <gui/widgets/Tooltip.h>

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <format>
#include <functional>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

namespace owl::nest::panel {

namespace {

auto toU32(const math::vec4& iColor) -> ImU32 { return ImGui::GetColorU32(gui::vec(iColor)); }

// Navigation entry: glyph and label on a full-width row; returns true on click.
auto navItem(const char* iIcon, const char* iLabel, const bool iEnabled = true, const char* iShortcut = nullptr)
		-> bool {
	const auto& theme = gui::UiLayer::getTheme();
	const float height = ImGui::GetFrameHeight() + 6.f;
	const float width = ImGui::GetContentRegionAvail().x;
	ImGui::BeginDisabled(!iEnabled);
	const bool clicked = ImGui::InvisibleButton(iLabel, {width, height});
	const auto min = ImGui::GetItemRectMin();
	auto* draw = ImGui::GetWindowDrawList();
	if (ImGui::IsItemHovered())
		draw->AddRectFilled(min, {min.x + width, min.y + height}, toU32(theme.surface2), theme.frameRounding);
	const auto color = iEnabled ? theme.text : theme.textDisabled;
	const float textY = std::floor(min.y + (height - ImGui::GetTextLineHeight()) * 0.5f);
	const float pad = ImGui::GetStyle().FramePadding.x + 2.f;
	const float iconSize = ImGui::GetFontSize();
	if (const auto icon = gui::IconBank::instance().getIcon(iIcon, iconSize); icon.has_value()) {
		const ImVec2 iconMin{std::floor(min.x + pad), std::floor(min.y + (height - iconSize) * 0.5f)};
		// The style alpha greys the icon of a disabled entry.
		draw->AddImage(static_cast<ImTextureID>(icon->textureId), iconMin, {iconMin.x + iconSize, iconMin.y + iconSize},
					   gui::vec(icon->uv0), gui::vec(icon->uv1), ImGui::GetColorU32(IM_COL32_WHITE));
	}
	draw->AddText({min.x + pad + ImGui::GetFontSize() * 1.6f, textY}, toU32(color), iLabel);
	if (iShortcut != nullptr) {
		const auto size = ImGui::CalcTextSize(iShortcut);
		draw->AddText({min.x + width - pad - size.x, textY}, toU32(theme.textDisabled), iShortcut);
	}
	ImGui::EndDisabled();
	return clicked && iEnabled;
}

// Large card with a glyph, a title and a line of description; returns true on click.
auto card(const char* iIcon, const char* iTitle, const char* iDescription, const float iWidth) -> bool {
	const auto& theme = gui::UiLayer::getTheme();
	const float height = ImGui::GetFontSize() * 4.2f;
	const bool clicked = ImGui::InvisibleButton(iTitle, {iWidth, height});
	const bool hovered = ImGui::IsItemHovered();
	const auto min = ImGui::GetItemRectMin();
	const ImVec2 max{min.x + iWidth, min.y + height};
	auto* draw = ImGui::GetWindowDrawList();
	draw->AddRectFilled(min, max, toU32(theme.surface2), theme.windowRounding * 1.5f);
	draw->AddRect(min, max, toU32(hovered ? gui::Theme::withAlpha(theme.accent, 0.6f) : theme.line),
				  theme.windowRounding * 1.5f);
	const float pad = ImGui::GetFontSize();
	const float iconSize = std::round(ImGui::GetFontSize() * 1.5f);
	if (const auto icon = gui::IconBank::instance().getIcon(iIcon, iconSize); icon.has_value())
		draw->AddImage(static_cast<ImTextureID>(icon->textureId), {std::floor(min.x + pad), std::floor(min.y + pad)},
					   {std::floor(min.x + pad) + iconSize, std::floor(min.y + pad) + iconSize}, gui::vec(icon->uv0),
					   gui::vec(icon->uv1));
	const float glyphWidth = iconSize;
	gui::UiLayer::pushTextStyle(gui::TextStyle::Strong);
	draw->AddText({min.x + pad + glyphWidth + pad * 0.5f, min.y + pad}, toU32(theme.text), iTitle);
	gui::UiLayer::popTextStyle();
	draw->PushClipRect(min, max, true);
	draw->AddText(nullptr, 0.f, {min.x + pad + glyphWidth + pad * 0.5f, min.y + pad + ImGui::GetTextLineHeight() + 4.f},
				  toU32(theme.textMuted), iDescription, nullptr, iWidth - glyphWidth - pad * 2.5f);
	draw->PopClipRect();
	return clicked;
}

// What a click on a project row asks for.
enum struct RowAction : uint8_t { None, Open, Forget };

// Project row: a name over its folder, with a button to forget it when `iForgettable`.
auto projectRow(const std::string& iName, const std::string& iDetail, const float iWidth, const bool iForgettable)
		-> RowAction {
	const auto& theme = gui::UiLayer::getTheme();
	RowAction action = RowAction::None;
	ImGui::PushID(iDetail.c_str());
	const float rowHeight = ImGui::GetTextLineHeight() * 2.f + 12.f;
	const auto origin = ImGui::GetCursorScreenPos();
	ImGui::SetNextItemAllowOverlap();
	if (ImGui::InvisibleButton("##row", {iWidth, rowHeight}))
		action = RowAction::Open;
	auto* draw = ImGui::GetWindowDrawList();
	if (ImGui::IsItemHovered())
		draw->AddRectFilled(origin, {origin.x + iWidth, origin.y + rowHeight}, toU32(theme.surface2),
							theme.frameRounding);
	gui::UiLayer::pushTextStyle(gui::TextStyle::Strong);
	draw->AddText({origin.x + 10.f, origin.y + 6.f}, toU32(theme.text), iName.c_str());
	gui::UiLayer::popTextStyle();
	draw->AddText({origin.x + 10.f, origin.y + 8.f + ImGui::GetTextLineHeight()}, toU32(theme.textDisabled),
				  iDetail.c_str());
	if (iForgettable) {
		ImGui::SetCursorScreenPos({origin.x + iWidth - ImGui::GetFrameHeight() - 6.f,
								   origin.y + (rowHeight - ImGui::GetFrameHeight()) * 0.5f});
		if (gui::widgets::iconButton("forget", {.glyph = gui::icon::x, .tooltip = "Remove from the list"}))
			action = RowAction::Forget;
	}
	ImGui::SetCursorScreenPos({origin.x, origin.y + rowHeight});
	ImGui::Dummy({0.f, 0.f});
	ImGui::PopID();
	return action;
}

void sectionTitle(const char* iTitle) {
	ImGui::Dummy({0.f, ImGui::GetFontSize()});
	gui::UiLayer::pushTextStyle(gui::TextStyle::Caption);
	ImGui::TextColored(gui::vec(gui::UiLayer::getTheme().textDisabled), "%s", iTitle);
	gui::UiLayer::popTextStyle();
}

void call(const std::function<void()>& iAction) {
	if (iAction)
		iAction();
}

}// namespace

auto findSampleProject(const std::vector<std::filesystem::path>& iStartDirectories, const uint32_t iMaxDepth)
		-> std::optional<std::filesystem::path> {
	for (const auto& start: iStartDirectories) {
		std::filesystem::path dir = start;
		for (uint32_t depth = 0; depth <= iMaxDepth && !dir.empty(); ++depth) {
			std::error_code error;
			if (const auto candidate = dir / "engine_demo"; exists(candidate / "owl_project.yml", error))
				return candidate.lexically_normal();
			if (dir == dir.parent_path())
				break;
			dir = dir.parent_path();
		}
	}
	return std::nullopt;
}

auto findSampleGames(const std::filesystem::path& iSampleProject) -> std::vector<std::filesystem::path> {
	std::vector<std::filesystem::path> games;
	if (iSampleProject.empty())
		return games;
	std::error_code error;
	const auto samples = iSampleProject.parent_path() / "samples";
	for (const auto& entry: std::filesystem::directory_iterator(samples, error)) {
		std::error_code fileError;
		if (entry.is_directory(fileError) && exists(entry.path() / "owl_project.yml", fileError))
			games.push_back(entry.path().lexically_normal());
	}
	std::ranges::sort(games);
	return games;
}

namespace {

void runAction(bool& ioAct, const std::function<void()>& iAction) {
	call(iAction);
	ioAct = true;
}

void renderNavigation(const BackstageContext& iContext, const gui::Theme& theme, const bool hasProject, bool& ioOpen,
					  bool& ioAct) {
	const float navWidth = ImGui::GetFontSize() * 14.f;
	ImGui::PushStyleColor(ImGuiCol_ChildBg, gui::vec(theme.surface0));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {10.f, 12.f});
	ImGui::BeginChild("##backstageNav", {navWidth, 0.f}, ImGuiChildFlags_AlwaysUseWindowPadding);
	{
		gui::UiLayer::pushTextStyle(gui::TextStyle::Strong);
		ImGui::PushStyleColor(ImGuiCol_Text, gui::vec(theme.accent));
		if (navItem("ribbon_back", "Back to the editor"))
			ioOpen = false;
		ImGui::PopStyleColor();
		gui::UiLayer::popTextStyle();
		ImGui::Spacing();
		if (navItem("ribbon_folder_new", "New project"))
			runAction(ioAct, iContext.newProject);
		if (navItem("ribbon_open", "Open project"))
			runAction(ioAct, iContext.openProject);
		if (navItem("ribbon_import", "Online sample games"))
			runAction(ioAct, iContext.onlineSamples);
		ImGui::Separator();
		if (navItem("ribbon_save", "Save project", hasProject))
			runAction(ioAct, iContext.saveProject);
		if (navItem("ribbon_save", "Save project as...", hasProject))
			runAction(ioAct, iContext.saveProjectAs);
		if (navItem("ribbon_pack", "Package the game", hasProject))
			runAction(ioAct, iContext.packGame);
		ImGui::Separator();
		if (navItem("ribbon_settings", "Editor settings"))
			runAction(ioAct, iContext.editorSettings);
		if (navItem("ribbon_tune", "Project settings", hasProject))
			runAction(ioAct, iContext.projectSettings);
		if (navItem("ribbon_stats", "Engine parameters"))
			runAction(ioAct, iContext.engineSettings);
		if (navItem("ribbon_import", "Import settings..."))
			runAction(ioAct, iContext.importSettings);
		if (navItem("ribbon_help", "Help", true, "F1")) {
			if (iContext.help)
				iContext.help({});
			ioAct = true;
		}
		ImGui::Separator();
		if (navItem("ribbon_close", "Close project", hasProject))
			runAction(ioAct, iContext.closeProject);
		if (navItem("ribbon_exit", "Exit"))
			runAction(ioAct, iContext.exit);
		const auto version = std::format("Owl Engine {}", getVersionFullString());
		const float lineHeight = ImGui::GetTextLineHeightWithSpacing();
		if (ImGui::GetContentRegionAvail().y > lineHeight)
			ImGui::SetCursorPosY(ImGui::GetCursorPosY() + ImGui::GetContentRegionAvail().y - lineHeight);
		ImGui::TextColored(gui::vec(theme.textDisabled), "%s", version.c_str());
	}
	ImGui::EndChild();
	ImGui::PopStyleVar();
	ImGui::PopStyleColor();
}

void renderRecentProjects(const BackstageContext& iContext, const gui::Theme& theme, const float maxWidth,
						  bool& ioAct) {
	if (iContext.recentProjects.empty()) {
		ImGui::TextColored(gui::vec(theme.textMuted), "No recent project yet.");
		return;
	}
	std::filesystem::path toForget;
	for (const auto& recent: iContext.recentProjects) {
		const std::filesystem::path path{recent};
		switch (projectRow(path.filename().string(), recent, maxWidth, true)) {
			case RowAction::Open:
				if (iContext.openRecent)
					iContext.openRecent(path);
				ioAct = true;
				break;
			case RowAction::Forget:
				toForget = path;
				break;
			case RowAction::None:
				break;
		}
	}
	if (!toForget.empty() && iContext.forgetRecent)
		iContext.forgetRecent(toForget);
}

void renderHome(const BackstageContext& iContext, const gui::Theme& theme, const bool hasProject, bool& ioAct) {
	ImGui::SameLine(0.f, 0.f);
	const float pad = ImGui::GetFontSize() * 2.f;
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {pad, pad});
	ImGui::BeginChild("##backstageHome", {0.f, 0.f}, ImGuiChildFlags_AlwaysUseWindowPadding);
	{
		gui::UiLayer::pushTextStyle(gui::TextStyle::Title);
		ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.5f);
		ImGui::TextUnformatted(hasProject ? iContext.projectName.c_str() : "Welcome to Owl Nest");
		ImGui::PopFont();
		gui::UiLayer::popTextStyle();
		ImGui::PushStyleColor(ImGuiCol_Text, gui::vec(theme.textMuted));
		if (hasProject)
			ImGui::TextUnformatted(iContext.projectDirectory.string().c_str());
		else
			ImGui::TextUnformatted("Create a project or open one to start.");
		ImGui::PopStyleColor();
		ImGui::Dummy({0.f, ImGui::GetFontSize()});

		const float maxWidth = std::min(ImGui::GetContentRegionAvail().x, ImGui::GetFontSize() * 54.f);
		const float spacing = ImGui::GetStyle().ItemSpacing.x * 1.5f;
		const float cards = iContext.sampleProject.empty() ? 3.f : 4.f;
		const float cardWidth = std::floor((maxWidth - (cards - 1.f) * spacing) / cards);
		if (card("ribbon_folder_new", "New project", "A template for every rendering style.", cardWidth))
			runAction(ioAct, iContext.newProject);
		ImGui::SameLine(0.f, spacing);
		if (card("ribbon_open", "Open project", "An owl_project.yml or its folder.", cardWidth))
			runAction(ioAct, iContext.openProject);
		ImGui::SameLine(0.f, spacing);
		if (card("ribbon_book", "Getting started", "A short tour of the editor.", cardWidth)) {
			if (iContext.help)
				iContext.help("getting_started");
			ioAct = true;
		}
		if (!iContext.sampleProject.empty()) {
			ImGui::SameLine(0.f, spacing);
			if (card("ribbon_play", "Engine Demo", "Every engine feature in one demo.", cardWidth) &&
				iContext.openRecent) {
				iContext.openRecent(iContext.sampleProject);
				ioAct = true;
			}
		}

		sectionTitle("SAMPLE GAMES");
		if (gui::widgets::button("onlineSamples",
								 {.glyph = gui::icon::download,
								  .label = "Browse the online sample games...",
								  .tooltip =
										  "The sample games of this version on the delivery site: their sources as a "
										  "new project, or the game built for any platform."}))
			runAction(ioAct, iContext.onlineSamples);
		if (!iContext.sampleGames.empty()) {
			// A sample game may also be a recent project: each list gets its own ID scope.
			ImGui::PushID("sample_games");
			for (const auto& game: iContext.sampleGames) {
				if (projectRow(game.filename().string(), game.string(), maxWidth, false) == RowAction::Open) {
					if (iContext.openRecent)
						iContext.openRecent(game);
					ioAct = true;
				}
			}
			ImGui::PopID();
		}

		sectionTitle("RECENT PROJECTS");
		renderRecentProjects(iContext, theme, maxWidth, ioAct);
	}
	ImGui::EndChild();
	ImGui::PopStyleVar();
}

}// namespace

void Backstage::onImGuiRender(const BackstageContext& iContext) {
	if (!m_open)
		return;
	const auto& theme = gui::UiLayer::getTheme();
	const ImGuiViewport* viewport = ImGui::GetMainViewport();
	ImGui::SetNextWindowPos(viewport->WorkPos);
	ImGui::SetNextWindowSize(viewport->WorkSize);
	ImGui::SetNextWindowViewport(viewport->ID);
	ImGui::SetNextWindowFocus();
	constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking |
									   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove;
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.f, 0.f});
	ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.f);
	ImGui::PushStyleColor(ImGuiCol_WindowBg, gui::vec(theme.surface1));
	const bool visible = ImGui::Begin("##backstage", nullptr, flags);
	ImGui::PopStyleColor();
	ImGui::PopStyleVar(2);
	if (!visible) {
		ImGui::End();
		return;
	}
	if (ImGui::IsKeyPressed(ImGuiKey_Escape, false))
		m_open = false;
	const bool hasProject = !iContext.projectName.empty();
	bool act = false;

	renderNavigation(iContext, theme, hasProject, m_open, act);

	renderHome(iContext, theme, hasProject, act);
	ImGui::End();
	if (act)
		m_open = false;
}

}// namespace owl::nest::panel
