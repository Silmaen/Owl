/**
 * @file EditorLayerPanels.cpp
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "EditorLayer.h"

#include "AppContext.h"
#include "AssetKind.h"
#include "EditorResources.h"
#include "commands/Macro.h"
#include "commands/WalkAreaCommands.h"
#include "core/Log.h"
#include "document/ActionMapDocument.h"
#include "document/AnimationDocument.h"
#include "document/CodeEditorDocument.h"
#include "document/DataTableDocument.h"
#include "document/DialogueDocument.h"
#include "document/FontDocument.h"
#include "document/HudThemeDocument.h"
#include "document/ImageDocument.h"
#include "document/LocalisationDocument.h"
#include "document/MaterialDocument.h"
#include "document/MeshDocument.h"
#include "document/NodeGraphDocument.h"
#include "document/PluginDocument.h"
#include "document/SequenceDocument.h"
#include "document/SoundDocument.h"
#include "document/TilemapDocument.h"
#include "document/TilesetDocument.h"
#include "document/VisualScriptDocument.h"

#include <debug/LogSink.h>
#include <gui/FontPreviewCache.h>
#include <gui/IconBank.h>
#include <gui/IconFont.h>
#include <gui/component/render.h>
#include <gui/utils.h>
#include <gui/widgets/IconButton.h>
#include <gui/widgets/Menu.h>
#include <gui/widgets/Tooltip.h>
#include <physics/PhysicCommand.h>
#include <platform/AtomicFile.h>
#include <platform/UserDirectory.h>
#include <renderer/ShadowCache.h>
#include <renderer/gpu/RenderDevice.h>
#include <scene/component/components.h>
#include <sound/SoundSystem.h>

#include <imgui_stdlib.h>
#include <magic_enum/magic_enum.hpp>

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wreserved-identifier")
#include <imgui_internal.h>
OWL_DIAG_POP

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace owl::nest {

void EditorLayer::renderCommandPalette() {
	m_commandPalette.pollDoubleShift();
	if (!m_commandPalette.isOpen())
		return;
	if (m_commandPalette.consumeOpened()) {
		m_paletteAssets.clear();
		for (const auto& [title, path]: app::Application::get().getAssetDirectories()) {
			for (const auto& file: panel::CommandPalette::collectAssets(path))
				m_paletteAssets.emplace_back(file, std::filesystem::relative(file, path).generic_string());
		}
	}
	std::vector<panel::PaletteItem> items;
	for (const auto& action: m_actionRegistry.getActions()) {
		if (action.id == "view.commandPalette")
			continue;
		items.push_back({.category = panel::CommandPalette::categoryOf(action.id),
						 .label = action.displayName,
						 .shortcut = m_actionRegistry.getShortcutString(action.id),
						 .run = [this, id = action.id]() -> void { std::ignore = m_actionRegistry.run(id); }});
	}
	const bool playing = getState() != State::Edit;
	for (const auto& spec: m_commands.getCommands()) {
		items.push_back({.category = "Command",
						 .label = spec.name,
						 .shortcut = {},
						 .run = [this, name = spec.name]() -> void {
							 const auto* command = m_commands.find(name);
							 if (command == nullptr)
								 return;
							 if (command->args.empty())
								 runCommandFromUi(name, {});
							 else
								 m_commandForm.open(*command, getSelectedEntity() ? getSelectedEntity().getUUID()
																				  : core::UUID{0});
						 },
						 .enabled = commands::CommandForm::isAvailable(spec, playing)});
	}
	if (const auto& scene = getActiveScene(); scene != nullptr) {
		for (const auto& entity: scene->getAllEntities()) {
			if (!entity.hasComponent<scene::component::Tag>())
				continue;
			items.push_back({.category = "Select",
							 .label = entity.getComponent<scene::component::Tag>().tag,
							 .shortcut = {},
							 .run = [this, entity]() -> void { setSelectedEntity(entity); }});
		}
	}
	for (const auto& [path, name]: m_paletteAssets)
		items.push_back({.category = "Asset", .label = name, .shortcut = {}, .run = [this, path]() -> void {
							 openAssetFile(path);
						 }});
	m_commandPalette.onImGuiRender(items);
}

void EditorLayer::renderCommandForm() {
	if (!m_commandForm.isOpen())
		return;
	std::vector<panel::EntityChoice> entities;
	if (const auto& scene = getActiveScene(); scene != nullptr) {
		for (const auto& entity: scene->getAllEntities()) {
			if (entity.hasComponent<scene::component::Tag>())
				entities.push_back({.uuid = entity.getUUID(), .tag = entity.getComponent<scene::component::Tag>().tag});
		}
	}
	if (const auto submission = m_commandForm.onImGuiRender(entities); submission)
		runCommandFromUi(submission->command, submission->args);
}

void EditorLayer::runCommandFromUi(const std::string& iName, const commands::CommandArgs& iArgs,
								   const commands::CommandSource iSource) {
	const auto result = execute(iName, iArgs, iSource);
	if (!result) {
		m_toasts.push(gui::widgets::ToastKind::Error, std::format("{} failed", iName), result.error().message);
		return;
	}
	m_toasts.push(gui::widgets::ToastKind::Success, result->description.empty() ? iName : result->description,
				  commands::CommandForm::describeData(result->data));
	if (const auto& scene = getActiveScene(); scene != nullptr && result->entity != core::UUID{0}) {
		if (const auto entity = scene->findEntityByUUID(result->entity); entity)
			setSelectedEntity(entity);
	}
}

void EditorLayer::renderBackstage() {
	if (!m_backstage.isOpen())
		return;
	const panel::BackstageContext context{
			.projectName = m_project.isLoaded() ? m_project.name : std::string{},
			.projectDirectory = m_project.projectDirectory,
			.recentProjects = m_settings.recentProjects,
			.sampleProject = m_sampleProject,
			.sampleGames = m_sampleGames,
			.newProject = [this]() -> void { newProject(); },
			.onlineSamples = [this]() -> void { openSampleCatalog(); },
			.openProject = [this]() -> void { openProject(); },
			.openRecent = [this](const std::filesystem::path& iPath) -> void { requestProjectSwitch(iPath); },
			.forgetRecent = [this](const std::filesystem::path& iPath) -> void {
				m_settings.removeRecentProject(iPath);
			},
			.saveProject = [this]() -> void { saveProject(); },
			.saveProjectAs = [this]() -> void { saveProjectAs(); },
			.packGame = [this]() -> void { packGame(); },
			.editorSettings = [this]() -> void { m_settingsPanel.open(); },
			.projectSettings = [this]() -> void { m_projectSettings.open(m_project); },
			.engineSettings = [this]() -> void { m_parameters.open(); },
			.importSettings = [this]() -> void { importSettings(); },
			.help = [this](const std::string& iPage) -> void {
				if (iPage.empty())
					m_helpPanel.open();
				else
					m_helpPanel.open(iPage);
			},
			.closeProject = [this]() -> void { requestProjectSwitch({}); },
			.exit = []() -> void { app::Application::get().close(); }};
	m_backstage.onImGuiRender(context);
}

void EditorLayer::applyLayoutPreset(const LayoutPreset iPreset) {
	m_dockLayout.request(iPreset);
	m_settings.layoutPreset = DockLayout::getPresetName(iPreset);
}

auto EditorLayer::buildStatusInfo() const -> panel::StatusInfo {
	panel::StatusInfo info;
	if (const auto* doc = m_documents.getActive(); doc != nullptr)
		info.document = doc->title();
	if (const auto* playing = findPlayingSceneDocument(); playing != nullptr)
		info.mode = playing->state() == SceneDocument::State::Pause ? panel::StatusInfo::Mode::Pause
																	: panel::StatusInfo::Mode::Play;
	if (const auto* scene = activeSceneDocument(); scene != nullptr && scene == m_documents.getActive()) {
		if (const auto& active = scene->getActiveScene(); active)
			info.entityCount = active->getEntityCount();
	}
	if (m_lastAutosave.has_value())
		info.secondsSinceAutosave =
				std::chrono::duration<float>(std::chrono::steady_clock::now() - *m_lastAutosave).count();
	info.backend = std::string{magic_enum::enum_name(appRenderer().getDevice().getApi())};
	if (auto device = appRenderer().getDevice().getDeviceName(); device != "none")
		info.device = std::move(device);
	if (const auto [ready, total] = m_contentBrowser.getPreviewProgress(); ready < total)
		info.previews = std::pair{ready, total};
	info.warningCount = core::Log::getLogBuffer().getWarningCount();
	info.errorCount = core::Log::getLogBuffer().getErrorCount();
	if (mp_mcp) {
		info.mcp = getMcpIndicator(mp_mcp->getStatus());
		info.mcpEndpoint = mp_mcp->getEndpoint();
		info.mcpTokenFile = mp_mcp->getTokenFile().string();
	}
	return info;
}

void EditorLayer::renderStatusBar() {
	auto info = buildStatusInfo();
	info.notifications = &m_toasts;
	m_statusBar.onImGuiRender(info);
	if (m_statusBar.consumeOpenLogRequest())
		ImGui::SetWindowFocus(panelWindow::log);
	if (m_statusBar.consumeOpenMcpSettingsRequest())
		m_settingsPanel.openMcp();
}

void EditorLayer::renderStats(const core::Timestep& iTimeStep) {
	if (!m_settings.showStats) {
		m_gpuCounters.reset();
		return;
	}
	ImGui::Begin(panelWindow::title(gui::icon::gauge, "Stats", panelWindow::stats).c_str());
	ImGui::Text("%s", std::format("Displayed FPS: {:.1f} (last frame {:.2f} ms)", m_frameMeter.getDisplayFps(),
								  iTimeStep.getMilliseconds())
							  .c_str());
	const auto gpu = m_frameMeter.getGpuMs();
	ImGui::Text("%s", std::format("Frame cost: {:.2f} ms CPU, {}", m_frameMeter.getWorkMs(),
								  gpu.has_value() ? std::format("{:.2f} ms GPU", *gpu) : std::string{"GPU not timed"})
							  .c_str());
	ImGui::Text("%s", std::format("Possible FPS: {:.0f}", m_frameMeter.getPotentialFps()).c_str());
	gui::widgets::itemTooltip(
			"Possible FPS", nullptr,
			"1000 / the slower of CPU and GPU. Capped by the display, the CPU and the GPU lower their clocks: a frame "
			"costs more than at full load, so this is no capacity. Measure at Full Load gives the real rate.");
	if (m_fullLoadProbe.isRunning()) {
		ImGui::TextDisabled("Measuring at full load...");
	} else {
		if (gui::widgets::button("Measure at Full Load", {.glyph = gui::icon::gauge, .label = "Measure at Full Load"}))
			startFullLoadMeasure();
		gui::widgets::itemTooltip("Measure at Full Load", nullptr,
								  "Lift vsync, the frame rate limit and the idle wait for 3 s: 1 s for the clocks to "
								  "rise, then 2 s measured. The fans may spin up meanwhile.");
	}
	if (const auto& result = m_fullLoadProbe.getResult(); result.has_value())
		ImGui::Text("%s", std::format("Full load: {:.0f} fps, {:.2f} ms CPU, {}", result->fps, result->workMs,
									  result->gpuMs.has_value() ? std::format("{:.2f} ms GPU", *result->gpuMs)
																: std::string{"GPU not timed"})
								  .c_str());
	ImGui::Separator();
	ImGui::Text("%s", std::format("Profiler: {}{}", magic_enum::enum_name(debug::getProfilerBackend()),
								  debug::isProfilerConnected() ? " (connected)" : "")
							  .c_str());
#ifdef OWL_TRACKER_ACTIVE
	const auto memory = debug::TrackerAPI::totals();
	ImGui::Text("%s",
				std::format("Current used memory: {}", core::utils::sizeToString(memory.allocatedMemory)).c_str());
	ImGui::Text("%s", std::format("Max used memory: {}", core::utils::sizeToString(memory.memoryPeek)).c_str());
	ImGui::Text("%s", std::format("Allocation calls: {}", memory.allocationCalls).c_str());
	ImGui::Text("%s", std::format("Deallocation calls: {}", memory.deallocationCalls).c_str());
	ImGui::Text("%s", std::format("Frame allocation: {}", memory.allocationCalls - m_lastAllocCalls).c_str());
	ImGui::Text("%s", std::format("Frame deallocation: {}", memory.deallocationCalls - m_lastDeallocCalls).c_str());
	m_lastAllocCalls = memory.allocationCalls;
	m_lastDeallocCalls = memory.deallocationCalls;
#else
	ImGui::TextUnformatted("Memory tracker off (OWL_ENABLE_MEMORY_TRACKER).");
#endif
	ImGui::Separator();
	std::string name = "None";
	if (const auto* vp = activeViewport(); vp != nullptr) {
		if (const auto ent = vp->getHoveredEntity(); ent && ent.hasComponent<scene::component::Tag>())
			name = ent.getComponent<scene::component::Tag>().tag;
	}
	ImGui::Text("Hovered Entity: %s", name.c_str());
	ImGui::Separator();
	const auto stats = appRenderer().get2D().getStats();
	ImGui::Text("Renderer2D Stats:");
	ImGui::Text("Draw Calls: %ud", stats.drawCalls);
	ImGui::Text("Quads: %ud", stats.quadCount);
	ImGui::Text("Vertices: %ud", stats.getTotalVertexCount());
	ImGui::Text("Indices: %ud", stats.getTotalIndexCount());
	if (const auto& scene = getActiveScene(); scene) {
		const auto shadows = scene->getShadowStatistics();
		ImGui::Text("%s", std::format("Shadow cascades: {} drawn, {} reused, {} composed", shadows.cascadesDrawn,
									  shadows.cascadesReused, shadows.cascadesComposed)
								  .c_str());
		ImGui::Text("%s",
					std::format("Local shadows: {} drawn, {} reused", shadows.localDrawn, shadows.localReused).c_str());
		gui::widgets::itemTooltip("Local shadows", nullptr,
								  "Shadow maps of the last frame: a far cascade or a still light keeps its map for "
								  "quality_shadow_cache_frames frames while nothing it covers moves.");
		std::string reasons;
		for (size_t reason = 1; reason < shadows.reasons.size(); ++reason)
			if (shadows.reasons[reason] > 0)
				reasons += std::format("{}{} {}", reasons.empty() ? "" : ", ", shadows.reasons[reason],
									   renderer::getShadowRedrawName(static_cast<renderer::ShadowRedraw>(reason)));
		ImGui::Text("%s", std::format("Shadows drawn for: {}", reasons.empty() ? "none" : reasons).c_str());
		if (const auto bodies = scene->getResidencyStatistics(); bodies.resources > 0) {
			ImGui::Text("%s", std::format("Bodies: {} resident, {} far, {} held, {} released", bodies.full, bodies.far,
										  core::utils::sizeToString(bodies.residentBytes),
										  core::utils::sizeToString(bodies.releasedBytes))
									  .c_str());
			gui::widgets::itemTooltip(
					"Bodies", nullptr,
					"A planet under quality_far_body_pixels on every view for a few seconds gives back "
					"its relief map, its chunks and its layer atlases; quality_body_memory_mb caps "
					"what the planets hold together.");
		}
	}
	const auto vpSize = activeViewportSize();
	ImGui::Text("Viewport size: %u x %u", vpSize.x(), vpSize.y());
	ImGui::Text("Aspect ratio: %f", static_cast<double>(vpSize.ratio()));
	renderGpuCounters();
	ImGui::End();
}

void EditorLayer::updateFramePacing() {
	auto& app = app::Application::get();
	const auto now = panel::FrameMeter::clock::now();
	const double workMs = app.getLastFrameTimings().workMs;
	m_frameMeter.addFrame(workMs, now);
	for (const auto& timing: appRenderer().getDevice().popGpuFrameTimings()) {
		m_frameMeter.addGpu(timing.busyMs);
		m_fullLoadProbe.addGpu(timing.busyMs);
	}
	if (m_fullLoadProbe.isRunning()) {
		if (m_fullLoadProbe.addFrame(workMs, now))
			app.getWindow().setVSync(app.getInitParams().vSync);
		app.setFrameRateLimit(0);
		return;
	}
	// A detached panel is a window of its own (X11): its focus keeps the editor in the foreground.
	const bool focused =
			app.getWindow().isFocused() ||
			(ImGui::GetCurrentContext() != nullptr &&
			 std::ranges::any_of(ImGui::GetPlatformIO().Viewports, [](const ImGuiViewport* iViewport) -> bool {
				 return (iViewport->Flags & ImGuiViewportFlags_IsFocused) != 0;
			 }));
	// A play driven from MCP keeps its pace when the caller's window has the focus.
	const bool background = !focused && !m_playDriver.isActive();
	const int limit = background && m_settings.backgroundFrameRateLimit > 0 ? m_settings.backgroundFrameRateLimit
																			: m_settings.frameRateLimit;
	app.setFrameRateLimit(static_cast<uint32_t>(std::max(limit, 0)));
	if (m_settings.idleWaitMs > 0 && isIdle())
		app.requestIdleWait(std::chrono::milliseconds{m_settings.idleWaitMs});
}

void EditorLayer::startFullLoadMeasure() {
	m_fullLoadProbe.start(panel::FullLoadProbe::clock::now());
	app::Application::get().getWindow().setVSync(false);
}

auto EditorLayer::isIdle() const -> bool {
	if (m_playDriver.isActive() || !m_toasts.getToasts().empty() || gui::FontPreviewCache::get().hasPending() ||
		app::Application::get().getTaskScheduler().hasPendingTasks())
		return false;
	if (const auto [ready, requested] = m_contentBrowser.getPreviewProgress(); ready < requested)
		return false;
	if (std::ranges::any_of(m_documents.list(), [](const auto& iDocument) -> bool {
			return iDocument && iDocument->type() == DocumentType::Scene &&
				   static_cast<const SceneDocument*>(iDocument.get())->state() != SceneDocument::State::Edit;
		}))
		return false;
	if (ImGui::GetCurrentContext() == nullptr)
		return true;
	if (ImGui::IsAnyItemActive() || ImGui::IsAnyMouseDown())
		return false;
	for (int key = ImGuiKey_NamedKey_BEGIN; key < ImGuiKey_NamedKey_END; ++key) {
		// A connected gamepad drives no editor gesture; the mouse buttons are checked above.
		if (key >= ImGuiKey_GamepadStart && key <= ImGuiKey_GamepadRStickDown)
			continue;
		if (ImGui::IsKeyDown(static_cast<ImGuiKey>(key)))
			return false;
	}
	return true;
}

void EditorLayer::renderGpuCounters() {
	ImGui::Separator();
	if (appRenderer().getDevice().getApi() != renderer::gpu::RenderAPI::Type::Vulkan) {
		m_gpuCounters.reset();
		ImGui::TextDisabled("GPU queue counters: Vulkan only.");
		return;
	}
	m_gpuCounters.update(appRenderer().getDevice().getRenderCounters(), panel::GpuCounterMonitor::clock::now());
	const auto& last = m_gpuCounters.getLast();
	const auto peak = m_gpuCounters.getWindowMax();
	ImGui::TextUnformatted("Vulkan (per frame / max 2 s):");
	ImGui::Text("Submits: %llu / %llu", static_cast<unsigned long long>(last.submits),
				static_cast<unsigned long long>(peak.submits));
	ImGui::Text("Queue wait idles: %llu / %llu", static_cast<unsigned long long>(last.queueWaitIdles),
				static_cast<unsigned long long>(peak.queueWaitIdles));
	ImGui::Text("Device wait idles: %llu / %llu", static_cast<unsigned long long>(last.deviceWaitIdles),
				static_cast<unsigned long long>(peak.deviceWaitIdles));
	ImGui::Text("Fence waits: %llu / %llu", static_cast<unsigned long long>(last.fenceWaits),
				static_cast<unsigned long long>(peak.fenceWaits));
	ImGui::Text("Pace wait: %.2f / %.2f ms", last.paceWaitMs, peak.paceWaitMs);
}

}// namespace owl::nest
