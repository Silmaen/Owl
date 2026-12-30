/**
 * @file ProjectSettings.cpp
 * @author Silmaen
 * @date 09/03/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "ProjectSettings.h"

#include "../AssetKind.h"

#include <core/Core.h>
#include <gui/IconBank.h>
#include <gui/IconFont.h>
#include <gui/widgets/Combo.h>
#include <gui/widgets/IconButton.h>
#include <gui/widgets/PropertyGrid.h>
#include <imgui_stdlib.h>
#include <magic_enum/magic_enum.hpp>
#include <network/Match.h>
#include <renderer/RenderLayerFactory.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <ranges>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

namespace owl::nest::panel {

namespace {
constexpr auto g_popupName = "Project Settings";

auto drawRendererStackEditor(renderer::RendererStackConfig& ioStack) -> void {
	const auto availableTypes = renderer::RenderLayerFactory::registeredTypes();
	auto& entries = ioStack.entries;

	int moveUp = -1;
	int moveDown = -1;
	int removeAt = -1;

	for (int i = 0; i < static_cast<int>(entries.size()); ++i) {
		auto& e = entries[static_cast<size_t>(i)];
		ImGui::PushID(i);
		ImGui::SetNextItemWidth(140.f);
		const char* typePreview = e.typeKey.empty() ? "(none)" : e.typeKey.c_str();
		if (gui::widgets::beginCombo("##type", typePreview)) {
			for (const auto& t: availableTypes) {
				const bool selected = (e.typeKey == t);
				if (ImGui::Selectable(t.c_str(), selected))
					e.typeKey = t;
				if (selected)
					ImGui::SetItemDefaultFocus();
			}
			ImGui::EndCombo();
		}
		ImGui::SameLine();
		const float side = ImGui::GetFrameHeight();
		const float spacing = ImGui::GetStyle().ItemSpacing.x;
		ImGui::SetNextItemWidth(std::max(side, ImGui::GetContentRegionAvail().x - (side + spacing) * 3.f));
		ImGui::InputTextWithHint("##name", "Layer name", &e.name);
		ImGui::SameLine();
		if (gui::widgets::iconButton("##up", {.glyph = gui::icon::chevronUp, .tooltip = "Move up", .disabled = i == 0}))
			moveUp = i;
		ImGui::SameLine();
		if (gui::widgets::iconButton("##down", {.glyph = gui::icon::chevronDown,
												.tooltip = "Move down",
												.disabled = i + 1 == static_cast<int>(entries.size())}))
			moveDown = i;
		ImGui::SameLine();
		if (gui::widgets::iconButton("##remove", {.glyph = gui::icon::trash2, .tooltip = "Remove the layer"}))
			removeAt = i;
		ImGui::PopID();
	}

	if (moveUp > 0) {
		const auto idx = static_cast<size_t>(moveUp);
		std::swap(entries[idx], entries[idx - 1]);
	}
	if (moveDown >= 0 && moveDown + 1 < static_cast<int>(entries.size())) {
		const auto idx = static_cast<size_t>(moveDown);
		std::swap(entries[idx], entries[idx + 1]);
	}
	if (removeAt >= 0)
		entries.erase(entries.begin() + removeAt);

	if (gui::widgets::button("##addLayer", {.glyph = gui::icon::plus, .label = "Add Layer"})) {
		renderer::RendererStackEntry entry;
		entry.typeKey = availableTypes.empty() ? std::string{"Renderer2D"} : availableTypes.front();
		// Generate a default unique name layer_N.
		int idx = 0;
		std::string candidate;
		do { candidate = std::format("layer_{}", idx++); } while (ioStack.find(candidate) != nullptr);
		entry.name = candidate;
		entries.push_back(std::move(entry));
	}
	ImGui::SameLine();
	ImGui::AlignTextToFramePadding();
	ImGui::TextDisabled("An empty stack draws with a single Renderer2D.");
}

void drawSimulationSettings(scene::SimulationSettings& ioSimulation) {
	const scene::SimulationSettings defaults;
	std::ignore = gui::widgets::propertyFloat("Tick Rate", ioSimulation.tickRate, defaults.tickRate, 1.f, "%.0f Hz",
											  "Fixed simulation ticks per second, whatever the frame rate: rate of "
											  "the Lua on_tick and of the physics steps.");
	auto maxTicks = static_cast<int>(ioSimulation.maxTicksPerFrame);
	if (gui::widgets::propertyInt("Max Ticks per Frame", maxTicks, static_cast<int>(defaults.maxTicksPerFrame), 1,
								  static_cast<int>(scene::SimulationSettings::maxTicksLimit), "%d",
								  "Time beyond this many ticks in one frame is dropped: the game slows down instead "
								  "of stalling."))
		ioSimulation.maxTicksPerFrame = static_cast<uint32_t>(maxTicks);
	ioSimulation = ioSimulation.clamped();
}

void drawScriptingSettings(script::ScriptGcSettings& ioGc) {
	const script::ScriptGcSettings defaults;
	auto goal = static_cast<int>(ioGc.goal);
	if (gui::widgets::propertyInt("GC Goal", goal, static_cast<int>(defaults.goal),
								  static_cast<int>(script::ScriptGcSettings::minGoal),
								  static_cast<int>(script::ScriptGcSettings::maxGoal), "%d %%",
								  "Heap size, in percent of the live data after a cycle, at which the Lua garbage "
								  "collector starts the next one: higher runs it less often and keeps more memory."))
		ioGc.goal = static_cast<uint32_t>(goal);
	auto step = static_cast<int>(ioGc.stepSizeKb);
	if (gui::widgets::propertyInt("GC Step Size", step, static_cast<int>(defaults.stepSizeKb), 1,
								  static_cast<int>(script::ScriptGcSettings::maxStepSizeKb), "%d KB",
								  "Kilobytes a script allocates between two incremental steps of the collector: "
								  "larger steps are fewer and longer."))
		ioGc.stepSizeKb = static_cast<uint32_t>(step);
	ioGc = ioGc.clamped();
}

void drawModPermissions(data::assets::pack::PermissionSet& ioRefused, bool& ioAllowNativePlugins) {
	using data::assets::pack::ExtensionPermission;
	constexpr std::array<std::pair<ExtensionPermission, const char*>, 4> rows{
			{{ExtensionPermission::Network, "Mods may host, join and message a multiplayer session (`net`)."},
			 {ExtensionPermission::UserFiles,
			  "Mods may read and write the user folder: saves, settings, user prefabs, the mod choices."},
			 {ExtensionPermission::Store, "Mods may unlock achievements, set statistics and use the cloud files."},
			 {ExtensionPermission::HostFunctions, "Mods may call the functions the game gives to its scripts."}}};
	for (const auto& [permission, tooltip]: rows) {
		bool allowed = !ioRefused.has(permission);
		const auto label = std::format("Allow {}", data::assets::pack::getPermissionName(permission));
		if (gui::widgets::propertyBool(label.c_str(), allowed, true, tooltip)) {
			if (allowed)
				ioRefused.remove(permission);
			else
				ioRefused.add(permission);
		}
	}
	std::ignore = gui::widgets::propertyBool(
			"Allow nativePlugins", ioAllowNativePlugins, false,
			"Mods and plugins may load the native plugins they carry: compiled code running with the rights of the "
			"game. Off by default.");
}

void drawAutosaveSettings(scene::AutosaveSettings& ioAutosave) {
	const scene::AutosaveSettings defaults;
	std::ignore =
			gui::widgets::propertyFloat("Interval", ioAutosave.intervalSeconds, defaults.intervalSeconds, 1.f, "%.0f s",
										"Seconds between two automatic saves; 0 for no timed save. A script "
										"changes it with save.set_autosave.");
	ioAutosave.intervalSeconds = std::max(0.f, ioAutosave.intervalSeconds);
	std::ignore = gui::widgets::propertyBool("On Scene Change", ioAutosave.onSceneChange, defaults.onSceneChange,
											 "Save when a scene starts: a level change or a load.");
	auto slot = static_cast<int>(ioAutosave.slot);
	if (gui::widgets::propertyInt("Slot", slot, static_cast<int>(defaults.slot), 0, 9999, "%d",
								  "Save slot the automatic saves write, apart from the slots the player picks."))
		ioAutosave.slot = static_cast<uint32_t>(slot);
}

// An unsigned rule row with its reset, within a range.
void drawRuleCount(const char* iLabel, uint32_t& ioValue, const uint32_t iDefault, const int iMin, const int iMax,
				   const char* iTooltip) {
	auto value = static_cast<int>(ioValue);
	if (gui::widgets::propertyInt(iLabel, value, static_cast<int>(iDefault), iMin, iMax, "%d", iTooltip))
		ioValue = static_cast<uint32_t>(value);
}

void drawNetworkRules(network::MatchRules& ioRules) {
	const network::MatchRules defaults;
	gui::widgets::propertyLabel("Model", "Authoritative: the host simulates and sends snapshots (action games). "
										 "Lockstep: every machine simulates every tick from the inputs of all the "
										 "players (strategy, management).");
	if (gui::widgets::beginCombo("##netModel", std::string{magic_enum::enum_name(ioRules.model)}.c_str())) {
		for (const auto model: magic_enum::enum_values<network::NetModel>()) {
			if (ImGui::Selectable(std::string{magic_enum::enum_name(model)}.c_str(), ioRules.model == model))
				ioRules.model = model;
		}
		ImGui::EndCombo();
	}
	std::ignore = gui::widgets::propertyReset(false);
	drawRuleCount("Max Players", ioRules.maxPlayers, defaults.maxPlayers, 1, 64,
				  "Most players of a match, the host included.");
	std::ignore = gui::widgets::propertyBool("Crossplay", ioRules.crossplay, defaults.crossplay,
											 "Off: the host refuses the players who do not play like it (keyboard and "
											 "mouse, gamepad, touch).");
	drawRuleCount("Minimum Threads", ioRules.minimum.cpuThreads, defaults.minimum.cpuThreads, 0, 256,
				  "Hardware threads a player's machine needs to start a match; 0 for none.");
	std::ignore = gui::widgets::propertyFloat("Slowest Frame", ioRules.minimum.frameMs, defaults.minimum.frameMs, 0.1f,
											  "%.1f ms",
											  "Mean frame duration a player's machine must stay under to start a "
											  "match; 0 for none.");
	drawRuleCount("Input Delay", ioRules.inputDelay, defaults.inputDelay, 1, 30,
				  "Lockstep: ticks between an input and the tick it plays in, which hides the latency.");
	drawRuleCount("Hash Interval", ioRules.hashInterval, defaults.hashInterval, 1, 3600,
				  "Lockstep: ticks between two world hash comparisons (desync detection).");
	std::ignore = gui::widgets::propertyFloat("Snapshot Rate", ioRules.snapshotRate, defaults.snapshotRate, 0.5f,
											  "%.0f /s", "Authoritative: snapshots sent to each client per second.");
	std::ignore = gui::widgets::propertyFloat("Interpolation Delay", ioRules.interpolationDelay,
											  defaults.interpolationDelay, 0.005f, "%.3f s",
											  "Authoritative: how far in the past a client shows the received "
											  "entities, so that it always has two snapshots to blend.");
	drawRuleCount("Snapshot Budget", ioRules.snapshotBudget, defaults.snapshotBudget, 1, 1024,
				  "Authoritative: most entities of a snapshot; the interest management keeps the nearest and most "
				  "overdue.");
	std::ignore = gui::widgets::propertyFloat("Lag Compensation", ioRules.lagCompensationWindow,
											  defaults.lagCompensationWindow, 0.01f, "%.2f s",
											  "Authoritative: seconds of hit sphere history the host rewinds a shot "
											  "into.");
	std::ignore = gui::widgets::propertyFloat("Correction Threshold", ioRules.correctionThreshold,
											  defaults.correctionThreshold, 0.01f, "%.2f",
											  "Authoritative: distance between a predicted entity and the host's "
											  "one above which the client corrects it.");
	ioRules = ioRules.clamped();
}

// A row choosing a project-wide asset (default HUD, default HUD theme) among the files of the project.
void drawDefaultAsset(const char* iLabel, const char* iTooltip, const char* iId, std::string& ioPath,
					  const std::vector<std::string>& iAvailable) {
	gui::widgets::propertyLabel(iLabel, iTooltip);
	if (gui::widgets::beginCombo(iId, ioPath.empty() ? "(none)" : ioPath.c_str())) {
		if (ImGui::Selectable("(none)", ioPath.empty()))
			ioPath.clear();
		for (const auto& asset: iAvailable) {
			if (ImGui::Selectable(asset.c_str(), ioPath == asset))
				ioPath = asset;
		}
		ImGui::EndCombo();
	}
	if (gui::widgets::propertyReset(!ioPath.empty()))
		ioPath.clear();
}

// Desktop targets that can ship the game's own executable in place of the runner.
constexpr std::array<std::string_view, 3> g_gameExecutableTargets = {"linux-x64", "linux-arm64", "windows-x64"};

}// namespace

void ProjectSettings::open(const Project& iProject) {
	m_localProject = iProject;
	m_nameBuffer = iProject.name;
	m_versionBuffer = iProject.version;
	m_authorBuffer = iProject.author;
	m_androidPackageBuffer = iProject.androidPackage;
	for (size_t i = 0; i < g_gameExecutableTargets.size(); ++i)
		m_gameExecutableBuffers.at(i) = [&]() -> std::string {
			const auto found = iProject.gameExecutables.find(std::string{g_gameExecutableTargets.at(i)});
			return found == iProject.gameExecutables.end() ? std::string{} : found->second;
		}();
	m_descriptionBuffer = iProject.description;
	m_iconBuffer = iProject.icon;
	m_gamepadMappingsBuffer = iProject.gamepadMappings;
	m_extraAssetsBuffer.clear();
	for (const auto& pattern: iProject.extraAssets)
		m_extraAssetsBuffer += (m_extraAssetsBuffer.empty() ? "" : ", ") + pattern;
	m_hasResult = false;
	m_availableHuds = listAssets(iProject.projectDirectory, ".owlhud");
	m_availableHudThemes = listAssets(iProject.projectDirectory, ".owlhudtheme");
	scanScenes();
	m_selectedSceneIndex = -1;
	for (int i = 0; i < static_cast<int>(m_availableScenes.size()); ++i) {
		if (m_availableScenes[static_cast<size_t>(i)] == iProject.firstScene) {
			m_selectedSceneIndex = i;
			break;
		}
	}
	m_pendingOpen = true;
}

auto ProjectSettings::consumeResult() -> Project {
	m_hasResult = false;
	return m_localProject;
}

void ProjectSettings::scanScenes() {
	m_availableScenes.clear();
	if (m_localProject.projectDirectory.empty())
		return;
	const auto& projectDir = m_localProject.projectDirectory;
	for (const auto& entry: std::filesystem::recursive_directory_iterator(projectDir)) {
		if (!entry.is_regular_file())
			continue;
		if (entry.path().extension() != ".owl")
			continue;
		m_availableScenes.push_back(std::filesystem::relative(entry.path(), projectDir).string());
	}
	std::ranges::sort(m_availableScenes);
}

void ProjectSettings::renderGeneralTab() {
	if (gui::widgets::beginProperties("##general")) {
		std::ignore = gui::widgets::propertyText("Name", m_nameBuffer, "Project name");
		gui::widgets::propertyLabel("First Scene", "Scene the game opens on.");
		const char* preview = m_selectedSceneIndex >= 0
									  ? m_availableScenes[static_cast<size_t>(m_selectedSceneIndex)].c_str()
									  : "(none)";
		if (gui::widgets::beginCombo("##firstScene", preview)) {
			if (ImGui::Selectable("(none)", m_selectedSceneIndex < 0))
				m_selectedSceneIndex = -1;
			for (int i = 0; i < static_cast<int>(m_availableScenes.size()); ++i) {
				const bool isSelected = m_selectedSceneIndex == i;
				if (ImGui::Selectable(m_availableScenes[static_cast<size_t>(i)].c_str(), isSelected))
					m_selectedSceneIndex = i;
				if (isSelected)
					ImGui::SetItemDefaultFocus();
			}
			ImGui::EndCombo();
		}
		std::ignore = gui::widgets::propertyReset(false);
		drawDefaultAsset("Default HUD", "HUD of the scenes that name none (their `Hud:` key).", "##defaultHud",
						 m_localProject.defaultHud, m_availableHuds);
		drawDefaultAsset("Default HUD Theme",
						 "Theme of the widgets of the scenes and HUDs that name none (their `HudTheme:` key).",
						 "##defaultHudTheme", m_localProject.defaultHudTheme, m_availableHudThemes);
		drawDefaultAsset("Mod Screen",
						 "Scene the game opens with `mods.open_screen` to choose its mods; none for the screen of the "
						 "engine.",
						 "##modScreen", m_localProject.modScreen, m_availableScenes);
		const auto engineVersion = getVersionString();
		std::ignore = gui::widgets::propertyText("Version", m_versionBuffer, engineVersion.c_str(),
												 "Version of the game; empty, it follows the engine version.");
		std::ignore = gui::widgets::propertyText("Author", m_authorBuffer);
		std::ignore = gui::widgets::propertyText("Description", m_descriptionBuffer);
		std::ignore = gui::widgets::propertyText("Icon", m_iconBuffer, "icon.png",
												 "Image of the game window, relative to the project.");
		std::ignore = gui::widgets::propertyText(
				"Android Package", m_androidPackageBuffer, m_localProject.getAndroidPackage().c_str(),
				"Identity of the game on Android (com.studio.game); two games with the same one replace each other.");
		for (size_t i = 0; i < g_gameExecutableTargets.size(); ++i)
			std::ignore = gui::widgets::propertyText(
					std::format("Game Executable ({})", g_gameExecutableTargets.at(i)).c_str(),
					m_gameExecutableBuffers.at(i), "(the runner)",
					"The game's own C++ program, relative to the project: exported in place of the runner for this "
					"target, with the libraries beside it.");
		std::ignore = gui::widgets::propertyText(
				"Extra Assets", m_extraAssetsBuffer, "scenes/levels/*.owl, prefabs/**",
				"Patterns of assets packed with what they reference, separated by commas: what scripts load by a "
				"computed name. `*` matches within a folder, `**` across folders.");
		gui::widgets::endProperties();
	}
}

void ProjectSettings::renderWindowTab() {
	if (gui::widgets::beginProperties("##window")) {
		const Project::WindowSettings defaults;
		auto widthI = static_cast<int>(m_localProject.window.width);
		auto heightI = static_cast<int>(m_localProject.window.height);
		if (gui::widgets::propertyInt("Width", widthI, static_cast<int>(defaults.width), 320, 7680, "%d px"))
			m_localProject.window.width = static_cast<uint32_t>(widthI);
		if (gui::widgets::propertyInt("Height", heightI, static_cast<int>(defaults.height), 240, 4320, "%d px"))
			m_localProject.window.height = static_cast<uint32_t>(heightI);
		std::ignore = gui::widgets::propertyBool("Fullscreen", m_localProject.window.fullscreen, defaults.fullscreen);
		std::ignore = gui::widgets::propertyBool("Resizable", m_localProject.window.resizable, defaults.resizable);
		std::ignore = gui::widgets::propertyBool(
				"ImGui Overlay", m_localProject.imGui, false,
				"The exported game creates an ImGui layer and packs its fonts; off for a game drawing its "
				"interface with HUDs only.");
		gui::widgets::endProperties();
	}
}

void ProjectSettings::renderInputTab() {
	if (gui::widgets::beginProperties("##input")) {
		std::ignore = gui::widgets::propertyText(
				"Gamepad Mappings", m_gamepadMappingsBuffer, "gamecontrollerdb.txt",
				"Optional SDL_GameControllerDB file, relative to the project: extra or corrected gamepad "
				"mappings, packed with the game.");
		gui::widgets::endProperties();
	}
	if (gui::widgets::button("##editActions", {.glyph = gui::icon::gamepad2,
											   .label = "Edit Input Actions",
											   .tooltip = "Open input_actions.yml: actions and their bindings",
											   .description = "Closes this dialog without applying its changes."})) {
		m_actionMapRequested = true;
		ImGui::CloseCurrentPopup();
	}
}

void ProjectSettings::renderFooter() {
	const float buttonWidth = ImGui::CalcTextSize("Cancel").x + ImGui::GetFontSize() +
							  ImGui::GetStyle().ItemInnerSpacing.x + ImGui::GetStyle().FramePadding.x * 2.0f;
	const float totalWidth = buttonWidth * 2.0f + ImGui::GetStyle().ItemSpacing.x;
	ImGui::SetCursorPosX((ImGui::GetWindowSize().x - totalWidth) * 0.5f);
	if (gui::widgets::button("OK##projSettings",
							 {.glyph = gui::icon::check, .label = "OK", .primary = true, .width = buttonWidth})) {
		m_localProject.name = m_nameBuffer;
		m_localProject.firstScene =
				m_selectedSceneIndex >= 0 ? m_availableScenes[static_cast<size_t>(m_selectedSceneIndex)] : "";
		m_localProject.version = m_versionBuffer;
		m_localProject.author = m_authorBuffer;
		m_localProject.androidPackage = m_androidPackageBuffer;
		m_localProject.gameExecutables.clear();
		for (size_t i = 0; i < g_gameExecutableTargets.size(); ++i)
			if (!m_gameExecutableBuffers.at(i).empty())
				m_localProject.gameExecutables[std::string{g_gameExecutableTargets.at(i)}] =
						m_gameExecutableBuffers.at(i);
		m_localProject.description = m_descriptionBuffer;
		m_localProject.icon = m_iconBuffer;
		m_localProject.gamepadMappings = m_gamepadMappingsBuffer;
		m_localProject.extraAssets.clear();
		for (const auto part: std::views::split(m_extraAssetsBuffer, ',')) {
			const std::string pattern{part.begin(), part.end()};
			const auto first = pattern.find_first_not_of(' ');
			const auto last = pattern.find_last_not_of(' ');
			if (first != std::string::npos)
				m_localProject.extraAssets.push_back(pattern.substr(first, last - first + 1));
		}
		m_hasResult = true;
		ImGui::CloseCurrentPopup();
	}
	ImGui::SameLine();
	if (gui::widgets::button("Cancel", {.glyph = gui::icon::x, .label = "Cancel", .width = buttonWidth})) {
		ImGui::CloseCurrentPopup();
	}
}

namespace {

// A tab of the dialog holding one property grid.
template<typename Draw>
void drawPropertiesTab(const std::string& iLabel, const char* iGridId, const Draw& iDraw) {
	if (!ImGui::BeginTabItem(iLabel.c_str()))
		return;
	if (gui::widgets::beginProperties(iGridId)) {
		iDraw();
		gui::widgets::endProperties();
	}
	ImGui::EndTabItem();
}

}// namespace

void ProjectSettings::onImGuiRender() {
	if (m_pendingOpen) {
		ImGui::OpenPopup(g_popupName);
		m_pendingOpen = false;
	}
	const auto* viewport = ImGui::GetMainViewport();
	ImGui::SetNextWindowSize({std::min(ImGui::GetFontSize() * 38.f, viewport->WorkSize.x * 0.9f),
							  std::min(ImGui::GetFontSize() * 30.f, viewport->WorkSize.y * 0.85f)},
							 ImGuiCond_Appearing);
	if (ImGui::BeginPopupModal(g_popupName)) {
		ImGui::TextDisabled("%s", m_localProject.projectDirectory.string().c_str());
		const float footer = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y * 2.f;
		if (ImGui::BeginChild("##projectBody", {0.f, -footer}) && ImGui::BeginTabBar("##projectTabs")) {
			if (ImGui::BeginTabItem(std::format("{}  General###general", gui::icon::package).c_str())) {
				renderGeneralTab();
				ImGui::EndTabItem();
			}
			if (ImGui::BeginTabItem(std::format("{}  Window###window", gui::icon::appWindow).c_str())) {
				renderWindowTab();
				ImGui::EndTabItem();
			}
			if (ImGui::BeginTabItem(std::format("{}  Input###input", gui::icon::gamepad2).c_str())) {
				renderInputTab();
				ImGui::EndTabItem();
			}
			drawPropertiesTab(std::format("{}  Simulation###simulation", gui::icon::timer), "##simulation",
							  [this]() -> void { drawSimulationSettings(m_localProject.simulation); });
			drawPropertiesTab(std::format("{}  Scripting###scripting", gui::icon::code), "##scripting",
							  [this]() -> void { drawScriptingSettings(m_localProject.scriptGc); });
			drawPropertiesTab(std::format("{}  Saves###saves", gui::icon::save), "##saves",
							  [this]() -> void { drawAutosaveSettings(m_localProject.autosave); });
			drawPropertiesTab(std::format("{}  Network###network", gui::icon::globe), "##network",
							  [this]() -> void { drawNetworkRules(m_localProject.network); });
			if (ImGui::BeginTabItem(std::format("{}  Mods###mods", gui::icon::puzzle).c_str())) {
				ImGui::TextDisabled("A mod reaches what its manifest asks for in `permissions:`, unless refused here.");
				if (gui::widgets::beginProperties("##mods")) {
					drawModPermissions(m_localProject.refusedModPermissions, m_localProject.allowNativePlugins);
					gui::widgets::endProperties();
				}
				ImGui::EndTabItem();
			}
			if (ImGui::BeginTabItem(std::format("{}  Renderer Stack###rendererstack", gui::icon::layers).c_str())) {
				drawRendererStackEditor(m_localProject.rendererStack);
				ImGui::EndTabItem();
			}
			ImGui::EndTabBar();
		}
		ImGui::EndChild();
		ImGui::Separator();
		renderFooter();

		ImGui::EndPopup();
	}
}

}// namespace owl::nest::panel
