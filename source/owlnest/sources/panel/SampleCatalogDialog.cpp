/**
 * @file SampleCatalogDialog.cpp
 * @author Silmaen
 * @date 05/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "SampleCatalogDialog.h"

#include "AppContext.h"
#include "NewProjectDialog.h"

#include <app/Application.h>
#include <core/Log.h>
#include <core/task/Task.h>
#include <gui/IconFont.h>
#include <gui/UiLayer.h>
#include <gui/utils.h>
#include <gui/widgets/Badge.h>
#include <gui/widgets/IconButton.h>
#include <gui/widgets/PropertyGrid.h>
#include <gui/widgets/SectionHeader.h>
#include <imgui.h>
#include <imgui_stdlib.h>
#include <platform/FileDialog.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <format>
#include <mutex>
#include <optional>
#include <string>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

namespace owl::nest::panel {

namespace {

constexpr const char* g_popupName = "Online Sample Games";

auto toU32(const math::vec4& iColor) -> ImU32 { return ImGui::GetColorU32(gui::vec(iColor)); }

// The thumbnail, or a well with an image glyph while there is none.
void drawPreview(ImDrawList* ioDraw, const shared<renderer::gpu::Texture2D>& iTexture, const ImVec2& iMin,
				 const ImVec2& iMax, const float iRounding) {
	const auto& theme = gui::UiLayer::getTheme();
	if (const auto texture = gui::imTexture(iTexture); texture.has_value()) {
		ioDraw->AddImageRounded(*texture, iMin, iMax, {0.f, 1.f}, {1.f, 0.f}, IM_COL32_WHITE, iRounding);
		return;
	}
	ioDraw->AddRectFilled(iMin, iMax, toU32(theme.well), iRounding);
	const auto size = ImGui::CalcTextSize(gui::icon::image);
	ioDraw->AddText({std::floor((iMin.x + iMax.x - size.x) * 0.5f), std::floor((iMin.y + iMax.y - size.y) * 0.5f)},
					toU32(theme.textDisabled), gui::icon::image);
}

// Progress of a job: fraction of the total, cancelled when asked.
auto makeProgress(AsyncProgressState& ioState) -> packaging::DownloadProgress {
	return [&ioState](const uint64_t iReceived, const uint64_t iTotal) -> bool {
		if (iTotal > 0)
			ioState.progress.store(static_cast<float>(iReceived) / static_cast<float>(iTotal));
		return !ioState.cancelRequested.load();
	};
}

auto megabytes(const uint64_t iSize) -> double { return static_cast<double>(iSize) / 1e6; }

}// namespace

void SampleCatalogDialog::open(const std::string& iServer, const std::filesystem::path& iParentDirectory,
							   const std::filesystem::path& iCacheDirectory) {
	m_open = true;
	m_openRequested = true;
	if (m_parentDirectory.empty())
		m_parentDirectory = iParentDirectory.string();
	m_cacheDirectory = iCacheDirectory;
	if (m_server != iServer || (!m_catalog && !isBusy())) {
		m_server = iServer;
		m_catalog.reset();
		m_thumbnails.clear();
		startCatalog();
	}
}

auto SampleCatalogDialog::isBusy() const -> bool { return m_job != nullptr; }

void SampleCatalogDialog::startCatalog() {
	m_catalogError.reset();
	m_message.clear();
	auto job = mkShared<Job>();
	m_job = job;
	job->state.setMessage(std::format("Fetching the sample catalog from {}...", m_server));
	app::Application::get().getTaskScheduler().pushTask(core::task::Task(
			[job, server = m_server]() -> void {
				auto catalog = fetchSampleCatalog(server, makeProgress(job->state));
				const std::lock_guard<std::mutex> lock(job->mutex);
				job->catalog = std::move(catalog);
			},
			[job]() -> void { job->done.store(true); }));
}

void SampleCatalogDialog::startThumbnails() {
	if (!m_catalog)
		return;
	std::vector<std::pair<std::string, std::filesystem::path>> missing;
	for (size_t i = 0; i < m_catalog->samples.size(); ++i)
		if (const auto file = getThumbnailFile(i); !file.empty() && !exists(file))
			missing.emplace_back(m_catalog->samples[i].thumbnail, file);
	if (missing.empty())
		return;
	auto job = mkShared<Job>();
	m_thumbnailJob = job;
	app::Application::get().getTaskScheduler().pushTask(core::task::Task(
			[job, files = std::move(missing)]() -> void {
				for (const auto& [url, file]: files) {
					if (job->state.cancelRequested.load())
						break;
					std::ignore = packaging::downloadToFile(url, file, makeProgress(job->state));
				}
			},
			[job]() -> void { job->done.store(true); }));
}

void SampleCatalogDialog::startSourceDownload() {
	if (!m_catalog || m_selected >= m_catalog->samples.size() || isBusy())
		return;
	auto job = mkShared<Job>();
	m_job = job;
	m_message.clear();
	const auto& sample = m_catalog->samples[m_selected];
	const auto directory = std::filesystem::path{m_parentDirectory} / m_projectName;
	job->state.setMessage(std::format("Downloading the sources of {}...", sample.name));
	app::Application::get().getTaskScheduler().pushTask(core::task::Task(
			[job, sample, directory]() -> void {
				const auto installed = installSampleSource(sample, directory, makeProgress(job->state));
				const std::lock_guard<std::mutex> lock(job->mutex);
				if (installed) {
					job->written = *installed;
					job->isProject = true;
					job->state.setMessage(std::format("{} unpacked into {}.", sample.name, installed->string()));
				} else {
					job->state.setError(std::format("The sources of {} were not downloaded: {}.", sample.name,
													getErrorMessage(installed.error())));
				}
			},
			[job]() -> void { job->done.store(true); }));
}

void SampleCatalogDialog::startBuildDownload(const std::string& iTarget) {
	if (!m_catalog || m_selected >= m_catalog->samples.size() || isBusy())
		return;
	const auto& sample = m_catalog->samples[m_selected];
	const auto found = sample.platforms.find(iTarget);
	if (found == sample.platforms.end())
		return;
	const auto folder = platform::FileDialog::pickFolder();
	if (folder.empty())
		return;
	auto job = mkShared<Job>();
	m_job = job;
	m_message.clear();
	const auto label = getSampleTargetLabel(iTarget);
	job->state.setMessage(std::format("Downloading {} for {}...", sample.name, label));
	app::Application::get().getTaskScheduler().pushTask(core::task::Task(
			[job, file = found->second, destination = folder / found->second.file, name = sample.name,
			 label]() -> void {
				const auto downloaded = downloadSampleFile(file, destination, makeProgress(job->state));
				const std::lock_guard<std::mutex> lock(job->mutex);
				if (downloaded) {
					job->written = destination;
					job->state.setMessage(std::format("{} for {} saved as {}.", name, label, destination.string()));
				} else {
					job->state.setError(std::format("{} for {} was not downloaded: {}.", name, label,
													getErrorMessage(downloaded.error())));
				}
			},
			[job]() -> void { job->done.store(true); }));
}

auto SampleCatalogDialog::pollJob() -> std::optional<std::filesystem::path> {
	if (m_thumbnailJob && m_thumbnailJob->done.load()) {
		m_thumbnailJob.reset();
		m_thumbnails.clear();
	}
	if (!m_job || !m_job->done.load())
		return std::nullopt;
	const auto job = std::move(m_job);
	m_job.reset();
	const std::lock_guard<std::mutex> lock(job->mutex);
	if (job->catalog) {
		if (*job->catalog) {
			m_catalog = std::move(**job->catalog);
			m_selected = 0;
			m_projectName = m_catalog->samples.empty() ? std::string{} : m_catalog->samples.front().id;
			OWL_INFO("Sample catalog: {} samples of Owl {} listed.", m_catalog->samples.size(),
					 m_catalog->engineVersion)
			startThumbnails();
		} else {
			m_catalogError = job->catalog->error();
		}
		return std::nullopt;
	}
	m_messageIsError = job->state.hasError.load();
	m_message = m_messageIsError ? job->state.getError() : job->state.getMessage();
	if (job->isProject && !job->written.empty())
		return job->written;
	return std::nullopt;
}

auto SampleCatalogDialog::getThumbnailFile(const size_t iIndex) const -> std::filesystem::path {
	if (!m_catalog || iIndex >= m_catalog->samples.size() || m_catalog->samples[iIndex].thumbnail.empty())
		return {};
	const auto& sample = m_catalog->samples[iIndex];
	const auto extension = std::filesystem::path{sample.thumbnail}.extension().string();
	return m_cacheDirectory / m_catalog->engineVersion / (sample.id + (extension.empty() ? ".png" : extension));
}

auto SampleCatalogDialog::getThumbnail(const size_t iIndex) -> shared<renderer::gpu::Texture2D> {
	if (const auto found = m_thumbnails.find(iIndex); found != m_thumbnails.end())
		return found->second;
	shared<renderer::gpu::Texture2D> texture;
	std::error_code ec;
	if (const auto file = getThumbnailFile(iIndex); !file.empty() && exists(file, ec))
		texture = renderer::gpu::Texture2D::create(appRenderer().getDevice(), file);
	if (texture || !m_thumbnailJob)
		m_thumbnails.emplace(iIndex, texture);
	return texture;
}

void SampleCatalogDialog::renderCards(const float iHeight) {
	const auto& theme = gui::UiLayer::getTheme();
	const float em = ImGui::GetFontSize();
	ImGui::BeginChild("##sampleCards", {0.f, iHeight});
	const float spacing = std::round(em * 0.75f);
	const float available = ImGui::GetContentRegionAvail().x;
	const float minWidth = em * 11.f;
	const auto columns = std::max(1.f, std::floor((available + spacing) / (minWidth + spacing)));
	const float cardWidth = std::floor((available - (columns - 1.f) * spacing) / columns);
	const float previewHeight = std::floor(cardWidth * 9.f / 16.f);
	const float lineHeight = ImGui::GetTextLineHeight();
	const float pad = std::round(em * 0.6f);
	const float cardHeight = previewHeight + pad * 3.f + lineHeight * 2.f;
	const float rounding = theme.windowRounding * 1.5f;
	auto* draw = ImGui::GetWindowDrawList();
	const auto count = m_catalog->samples.size();
	for (size_t index = 0; index < count; ++index) {
		const auto& sample = m_catalog->samples[index];
		if (index % static_cast<size_t>(columns) != 0)
			ImGui::SameLine(0.f, spacing);
		ImGui::PushID(static_cast<int>(index));
		if (ImGui::InvisibleButton("##card", {cardWidth, cardHeight}) && m_selected != index) {
			m_selected = index;
			m_projectName = sample.id;
		}
		const bool hovered = ImGui::IsItemHovered();
		const bool selected = m_selected == index;
		const auto min = ImGui::GetItemRectMin();
		const ImVec2 max{min.x + cardWidth, min.y + cardHeight};
		draw->AddRectFilled(min, max, toU32(selected ? theme.surface3 : theme.surface2), rounding);
		drawPreview(draw, getThumbnail(index), min, {max.x, min.y + previewHeight}, rounding);
		float y = min.y + previewHeight + pad;
		gui::UiLayer::pushTextStyle(gui::TextStyle::Strong);
		draw->AddText({min.x + pad, y}, toU32(theme.text), sample.name.c_str());
		gui::UiLayer::popTextStyle();
		y += lineHeight + pad * 0.5f;
		const auto subtitle = std::format("{}{}{} platforms", sample.level, sample.level.empty() ? "" : " - ",
										  sample.platforms.size());
		draw->AddText({min.x + pad, y}, toU32(theme.textMuted), subtitle.c_str());
		draw->AddRect(min, max, toU32(selected || hovered ? theme.accent : theme.line), rounding, 0,
					  selected ? 2.f : 1.f);
		ImGui::PopID();
	}
	if (count == 0)
		gui::widgets::notice("The catalog lists no sample game yet.", gui::widgets::BadgeKind::Info);
	ImGui::EndChild();
}

void SampleCatalogDialog::renderSources() {
	const auto& sample = m_catalog->samples[m_selected];
	if (!gui::widgets::sectionHeader("Sources", gui::icon::folder, false).open)
		return;
	if (!sample.source) {
		gui::widgets::notice("The catalog has no sources for this sample.", gui::widgets::BadgeKind::Info);
		gui::widgets::endSection();
		return;
	}
	const bool compatible = isSourceCompatible(sample.engineVersion, getVersionString());
	if (gui::widgets::beginProperties("##sampleSources")) {
		std::ignore = gui::widgets::propertyText("Name", m_projectName, sample.id.c_str(),
												 "Name of the project folder the sources are unpacked into.");
		gui::widgets::propertyLabel("Location", "Folder that will hold the project folder.");
		const float buttonWidth = ImGui::GetFrameHeight();
		ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - buttonWidth - ImGui::GetStyle().ItemSpacing.x);
		ImGui::InputTextWithHint("##location", "Parent folder", &m_parentDirectory);
		ImGui::SameLine();
		if (gui::widgets::iconButton("browse", {.glyph = gui::icon::folderOpen, .tooltip = "Pick the folder"})) {
			if (const auto picked = platform::FileDialog::pickFolder(); !picked.empty())
				m_parentDirectory = picked.string();
		}
		std::ignore = gui::widgets::propertyReset(false);
		gui::widgets::propertyLabel("Archive");
		ImGui::Text("%.1f MB", megabytes(sample.source->size));
		std::ignore = gui::widgets::propertyReset(false);
		gui::widgets::endProperties();
	}
	const auto issue = validateNewProject(m_projectName, m_parentDirectory);
	if (!compatible)
		gui::widgets::notice(std::format("Made with Owl {}: this Owl Nest {} cannot open it.", sample.engineVersion,
										 getVersionString())
									 .c_str(),
							 gui::widgets::BadgeKind::Warning);
	else if (issue != NewProjectIssue::None)
		gui::widgets::notice(std::string{describe(issue)}.c_str(), gui::widgets::BadgeKind::Error);
	if (gui::widgets::button("downloadSources",
							 {.glyph = gui::icon::download,
							  .label = "Download and Open",
							  .tooltip = "Download the sources, check them and open them as a new project.",
							  .primary = true,
							  .disabled = !compatible || issue != NewProjectIssue::None || isBusy()}))
		startSourceDownload();
	gui::widgets::endSection();
}

void SampleCatalogDialog::renderBuilds() {
	const auto& sample = m_catalog->samples[m_selected];
	if (!gui::widgets::sectionHeader("Built games", gui::icon::package, false).open)
		return;
	if (sample.platforms.empty()) {
		gui::widgets::notice("No built game for this sample.", gui::widgets::BadgeKind::Info);
		gui::widgets::endSection();
		return;
	}
	std::optional<std::string> requested;
	if (gui::widgets::beginProperties("##sampleBuilds")) {
		for (const auto& [target, file]: sample.platforms) {
			ImGui::PushID(target.c_str());
			gui::widgets::propertyLabel(getSampleTargetLabel(target).c_str(), file.file.c_str());
			if (gui::widgets::button("download",
									 {.glyph = gui::icon::download,
									  .label = "Download...",
									  .tooltip = "Pick a folder and save the game there, checked against the catalog.",
									  .disabled = isBusy()}))
				requested = target;
			ImGui::SameLine();
			ImGui::TextColored(gui::vec(gui::UiLayer::getTheme().textMuted), "%.1f MB", megabytes(file.size));
			std::ignore = gui::widgets::propertyReset(false);
			ImGui::PopID();
		}
		gui::widgets::endProperties();
	}
	if (requested)
		startBuildDownload(*requested);
	gui::widgets::endSection();
}

void SampleCatalogDialog::renderDetails(const float iWidth) {
	const auto& theme = gui::UiLayer::getTheme();
	const auto& sample = m_catalog->samples[m_selected];
	const float previewHeight = std::floor(iWidth * 9.f / 16.f);
	const auto origin = ImGui::GetCursorScreenPos();
	drawPreview(ImGui::GetWindowDrawList(), getThumbnail(m_selected), origin,
				{origin.x + iWidth, origin.y + previewHeight}, theme.windowRounding * 1.5f);
	ImGui::Dummy({iWidth, previewHeight});
	ImGui::Spacing();
	gui::UiLayer::pushTextStyle(gui::TextStyle::Title);
	ImGui::TextUnformatted(sample.name.c_str());
	gui::UiLayer::popTextStyle();
	if (!sample.level.empty()) {
		gui::widgets::badge(sample.level.c_str(), gui::widgets::BadgeKind::Accent);
		ImGui::SameLine();
	}
	gui::widgets::badge(std::format("Owl {}", sample.engineVersion).c_str());
	ImGui::PushStyleColor(ImGuiCol_Text, gui::vec(theme.textMuted));
	ImGui::PushTextWrapPos(0.f);
	ImGui::TextUnformatted(sample.description.c_str());
	ImGui::PopTextWrapPos();
	ImGui::PopStyleColor();
	ImGui::Spacing();
	renderSources();
	renderBuilds();
}

void SampleCatalogDialog::renderStatus() {
	const auto& theme = gui::UiLayer::getTheme();
	if (m_job) {
		const auto message = m_job->state.getMessage();
		ImGui::TextUnformatted(message.c_str());
		ImGui::ProgressBar(m_job->state.progress.load(), {-ImGui::GetFrameHeight() * 5.f, 0.f});
		ImGui::SameLine();
		if (gui::widgets::button("cancelDownload", {.glyph = gui::icon::x, .label = "Cancel"}))
			m_job->state.cancelRequested.store(true);
		return;
	}
	if (m_message.empty())
		return;
	ImGui::PushTextWrapPos(0.f);
	ImGui::TextColored(gui::vec(m_messageIsError ? theme.error : theme.success), "%s", m_message.c_str());
	ImGui::PopTextWrapPos();
}

auto SampleCatalogDialog::onImGuiRender() -> std::optional<std::filesystem::path> {
	auto toOpen = pollJob();
	if (!m_open)
		return std::nullopt;
	if (m_openRequested) {
		ImGui::OpenPopup(g_popupName);
		m_openRequested = false;
	}
	const float em = ImGui::GetFontSize();
	const ImGuiViewport* viewport = ImGui::GetMainViewport();
	ImGui::SetNextWindowSize(
			{std::min(em * 70.f, viewport->WorkSize.x * 0.94f), std::min(em * 44.f, viewport->WorkSize.y * 0.92f)},
			ImGuiCond_Appearing);
	ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
	if (!ImGui::BeginPopupModal(g_popupName, nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse)) {
		m_open = false;
		return toOpen;
	}
	const auto& theme = gui::UiLayer::getTheme();
	const auto& style = ImGui::GetStyle();
	const float footerHeight = ImGui::GetFrameHeight() * 2.f + style.ItemSpacing.y * 4.f + style.WindowPadding.y;
	const float bodyHeight = std::max(em * 10.f, ImGui::GetContentRegionAvail().y - footerHeight);
	bool close = toOpen.has_value() || (!ImGui::IsAnyItemActive() && ImGui::IsKeyPressed(ImGuiKey_Escape, false));

	if (m_catalog && !m_catalog->samples.empty()) {
		const float detailsWidth = std::max(em * 24.f, ImGui::GetContentRegionAvail().x * 0.4f);
		ImGui::BeginChild("##sampleList",
						  {ImGui::GetContentRegionAvail().x - detailsWidth - style.ItemSpacing.x, bodyHeight});
		renderCards(bodyHeight);
		ImGui::EndChild();
		ImGui::SameLine();
		ImGui::PushStyleColor(ImGuiCol_ChildBg, gui::vec(theme.surface0));
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {em * 0.8f, em * 0.8f});
		ImGui::BeginChild("##sampleDetails", {0.f, bodyHeight}, ImGuiChildFlags_AlwaysUseWindowPadding);
		renderDetails(ImGui::GetContentRegionAvail().x);
		ImGui::EndChild();
		ImGui::PopStyleVar();
		ImGui::PopStyleColor();
	} else {
		ImGui::BeginChild("##sampleEmpty", {0.f, bodyHeight});
		if (m_catalogError) {
			gui::widgets::notice(std::format("{}.", getErrorMessage(*m_catalogError)).c_str(),
								 gui::widgets::BadgeKind::Error);
			ImGui::TextColored(gui::vec(theme.textMuted), "%s",
							   getSampleCatalogUrl(m_server, getVersionString()).c_str());
			if (gui::widgets::button("retry", {.glyph = gui::icon::refreshCw, .label = "Retry", .disabled = isBusy()}))
				startCatalog();
		} else if (m_catalog) {
			gui::widgets::notice("The catalog lists no sample game yet.", gui::widgets::BadgeKind::Info);
		}
		ImGui::EndChild();
	}

	ImGui::Separator();
	renderStatus();
	const float buttonWidth = em * 7.f;
	ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - buttonWidth);
	if (gui::widgets::button("Close", {.glyph = gui::icon::x, .label = "Close", .width = buttonWidth}))
		close = true;
	if (close) {
		m_open = false;
		ImGui::CloseCurrentPopup();
	}
	ImGui::EndPopup();
	return toOpen;
}

}// namespace owl::nest::panel
