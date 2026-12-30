/**
 * @file Project.cpp
 * @author Silmaen
 * @date 09/03/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "Project.h"

#include "AppContext.h"
#include "ProjectUpgrade.h"
#include "RunnerStore.h"
#include "core/Log.h"

#include <core/Core.h>
#include <core/YamlEmitter.h>
#include <data/assets/pack/ExtensionManifest.h>
#include <data/assets/pack/ExtensionRegistry.h>
#include <input/Input.h>
#include <platform/AtomicFile.h>


#include <array>
#include <cctype>
#include <exception>
#include <fstream>
#include <sstream>
#include <utility>
#include <vector>

namespace owl::nest {

namespace {


void readWindowSettings(const core::YamlNode& iNode, Project::WindowSettings& oWindow) {
	if (iNode["width"])
		oWindow.width = iNode["width"].as<uint32_t>();
	if (iNode["height"])
		oWindow.height = iNode["height"].as<uint32_t>();
	if (iNode["fullscreen"])
		oWindow.fullscreen = iNode["fullscreen"].as<bool>();
	if (iNode["resizable"])
		oWindow.resizable = iNode["resizable"].as<bool>();
}

void readSimulationSettings(const core::YamlNode& iNode, scene::SimulationSettings& oSimulation) {
	if (iNode["tickRate"])
		oSimulation.tickRate = iNode["tickRate"].as<float>();
	if (iNode["maxTicksPerFrame"])
		oSimulation.maxTicksPerFrame = iNode["maxTicksPerFrame"].as<uint32_t>();
	oSimulation = oSimulation.clamped();
}

void readScriptGcSettings(const core::YamlNode& iNode, script::ScriptGcSettings& oGc) {
	if (iNode["gcGoal"])
		oGc.goal = iNode["gcGoal"].as<uint32_t>();
	if (iNode["gcStepSize"])
		oGc.stepSizeKb = iNode["gcStepSize"].as<uint32_t>();
	oGc = oGc.clamped();
}

void readAutosaveSettings(const core::YamlNode& iNode, scene::AutosaveSettings& oAutosave) {
	if (iNode["interval"])
		oAutosave.intervalSeconds = iNode["interval"].as<float>();
	if (iNode["onSceneChange"])
		oAutosave.onSceneChange = iNode["onSceneChange"].as<bool>();
	if (iNode["slot"])
		oAutosave.slot = iNode["slot"].as<uint32_t>();
}

void readProjectConfig(const core::YamlNode& iConfig, Project& oProject) {
	if (iConfig["name"])
		oProject.name = iConfig["name"].as<std::string>();
	if (iConfig["firstScene"])
		oProject.firstScene = iConfig["firstScene"].as<std::string>();
	if (iConfig["DefaultHud"])
		oProject.defaultHud = iConfig["DefaultHud"].as<std::string>();
	if (iConfig["DefaultHudTheme"])
		oProject.defaultHudTheme = iConfig["DefaultHudTheme"].as<std::string>();
	if (iConfig["ModScreen"])
		oProject.modScreen = iConfig["ModScreen"].as<std::string>();
	if (const auto refused = iConfig["RefusedModPermissions"]; refused && refused.isSequence())
		oProject.refusedModPermissions =
				data::assets::pack::PermissionSet::fromNames(refused.as<std::vector<std::string>>(), "owl_project.yml");
	if (iConfig["AllowNativePlugins"])
		oProject.allowNativePlugins = iConfig["AllowNativePlugins"].as<bool>();
	if (iConfig["version"])
		oProject.version = iConfig["version"].as<std::string>();
	if (iConfig["engineVersion"])
		oProject.engineVersion = iConfig["engineVersion"].as<std::string>();
	if (iConfig["author"])
		oProject.author = iConfig["author"].as<std::string>();
	if (iConfig["androidPackage"])
		oProject.androidPackage = iConfig["androidPackage"].as<std::string>();
	if (const auto executables = iConfig["gameExecutables"]; executables && executables.isMap())
		for (const auto entry: executables)
			oProject.gameExecutables[std::string{entry.getKey()}] = entry.as<std::string>();
	if (iConfig["description"])
		oProject.description = iConfig["description"].as<std::string>();
	if (iConfig["icon"])
		oProject.icon = iConfig["icon"].as<std::string>();
	if (iConfig["gamepadMappings"])
		oProject.gamepadMappings = iConfig["gamepadMappings"].as<std::string>();
	if (const auto win = iConfig["window"]; win)
		readWindowSettings(win, oProject.window);
	if (iConfig["imGui"])
		oProject.imGui = iConfig["imGui"].as<bool>();
	if (const auto simulation = iConfig["simulation"]; simulation)
		readSimulationSettings(simulation, oProject.simulation);
	if (const auto autosave = iConfig["autosave"]; autosave)
		readAutosaveSettings(autosave, oProject.autosave);
	if (const auto scripting = iConfig["scripting"]; scripting)
		readScriptGcSettings(scripting, oProject.scriptGc);
	if (const auto rules = iConfig["network"]; rules)
		oProject.network = owl::network::MatchRules::fromYaml(rules.emit());
	if (const auto stack = iConfig["RendererStack"]; stack)
		oProject.rendererStack = renderer::RendererStackConfig::fromYaml(stack.emit());
	if (const auto disabled = iConfig["disabledExtensions"]; disabled && disabled.isSequence())
		for (const auto id: disabled) oProject.disabledExtensions.push_back(id.as<std::string>());
	if (const auto extra = iConfig["extraAssets"]; extra && extra.isSequence())
		oProject.extraAssets = extra.as<std::vector<std::string>>();
}

}// namespace

auto Project::format() -> const core::DocumentFormat& { return project_upgrade::projectFormat(); }

auto Project::loadFromFile(const std::filesystem::path& iFile) -> bool {
	const std::ifstream in(iFile, std::ios::binary);
	if (!in.is_open()) {
		OWL_ERROR("Project: Cannot open '{}'.", iFile.string())
		return false;
	}
	std::stringstream buffer;
	buffer << in.rdbuf();
	std::string text = buffer.str();
	if (const auto fileFormat = core::upgradeDocumentText(project_upgrade::projectFormat(), text, iFile.string());
		!fileFormat) {
		OWL_ERROR("Project: Cannot load '{}': {}.", iFile.string(), describe(fileFormat.error()))
		return false;
	}
	Project loaded = *this;
	try {
		if (const core::YamlDocument document{text}; document.getRoot()["OwlProject"])
			readProjectConfig(document.getRoot()["OwlProject"], loaded);
	} catch (const std::exception& iEx) {
		OWL_ERROR("Project: Cannot load '{}': {}.", iFile.string(), iEx.what())
		return false;
	}
	loaded.projectDirectory = iFile.parent_path();
	*this = std::move(loaded);
	return true;
}

auto Project::getGameVersion() const -> std::string { return version.empty() ? getVersionString() : version; }

auto Project::getAndroidPackage() const -> std::string {
	if (!androidPackage.empty())
		return androidPackage;
	std::string segment;
	for (const char c: name) {
		if (std::isalnum(static_cast<unsigned char>(c)) != 0)
			segment += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		else if (!segment.empty() && segment.back() != '_')
			segment += '_';
	}
	while (segment.ends_with('_')) segment.pop_back();
	if (segment.empty() || std::isdigit(static_cast<unsigned char>(segment.front())) != 0)
		segment = "game" + segment;
	return "org.owlengine." + segment;
}

auto Project::loadGamepadMappings() const -> bool {
	if (gamepadMappings.empty())
		return true;
	return appInput().loadGamepadMappings(projectDirectory / gamepadMappings);
}

auto Project::makeExportSettings(const std::filesystem::path& iOutputDir, const std::filesystem::path& iRunnerDir) const
		-> data::assets::pack::ExportSettings {
	return {.gameName = name,
			.firstScene = firstScene,
			.version = getGameVersion(),
			.author = author,
			.description = description,
			.icon = icon,
			.defaultHud = defaultHud,
			.defaultHudTheme = defaultHudTheme,
			.modScreen = modScreen,
			.refusedModPermissions = refusedModPermissions,
			.allowNativePlugins = allowNativePlugins,
			.gamepadMappings = gamepadMappings,
			.projectDirectory = projectDirectory,
			.outputDirectory = iOutputDir,
			.runnerDirectory = iRunnerDir,
			.windowSize = {window.width, window.height},
			.fullscreen = window.fullscreen,
			.resizable = window.resizable,
			.tickRate = simulation.tickRate,
			.maxTicksPerFrame = simulation.maxTicksPerFrame,
			.gcGoal = scriptGc.goal,
			.gcStepSizeKb = scriptGc.stepSizeKb,
			.rendererStackYaml = rendererStack.isEmpty() ? std::string{} : rendererStack.toYaml(),
			.networkRulesYaml = network == owl::network::MatchRules{} ? std::string{} : network.toYaml(),
			.imGui = imGui,
			.autosaveInterval = autosave.intervalSeconds,
			.autosaveOnSceneChange = autosave.onSceneChange,
			.autosaveSlot = autosave.slot,
			.packFlags = data::assets::pack::PackFlags::Default,
			.cookCacheDirectory = {},
			.extensionSources = getEnabledExtensions(),
			.extraAssets = extraAssets};
}

auto Project::getGameExecutable(const data::assets::pack::ExportTarget iTarget) const -> std::filesystem::path {
	const auto targetName = std::string{RunnerStore::getTargetName(data::assets::pack::resolveExportTarget(iTarget))};
	const auto found = gameExecutables.find(targetName);
	if (found == gameExecutables.end() || found->second.empty())
		return {};
	return (projectDirectory / found->second).lexically_normal();
}

auto Project::getEnabledExtensions() const -> std::vector<std::filesystem::path> {
	if (projectDirectory.empty())
		return {};
	return data::assets::pack::ExtensionRegistry::listSources(
			projectDirectory / data::assets::pack::g_projectExtensionsFolder, disabledExtensions);
}

auto Project::toYaml() const -> std::string {
	core::YamlEmitter out;
	out << core::yaml::BeginMap;
	out << core::yaml::Key << std::string{core::g_FormatVersionKey} << core::yaml::Value
		<< project_upgrade::projectFormat().currentVersion();
	out << core::yaml::Key << "OwlProject" << core::yaml::Value << core::yaml::BeginMap;
	out << core::yaml::Key << "name" << core::yaml::Value << name;
	out << core::yaml::Key << "firstScene" << core::yaml::Value << firstScene;
	if (!engineVersion.empty())
		out << core::yaml::Key << "engineVersion" << core::yaml::Value << engineVersion;
	if (!defaultHud.empty())
		out << core::yaml::Key << "DefaultHud" << core::yaml::Value << defaultHud;
	if (!defaultHudTheme.empty())
		out << core::yaml::Key << "DefaultHudTheme" << core::yaml::Value << defaultHudTheme;
	if (!modScreen.empty())
		out << core::yaml::Key << "ModScreen" << core::yaml::Value << modScreen;
	if (!refusedModPermissions.isEmpty())
		out << core::yaml::Key << "RefusedModPermissions" << core::yaml::Value << core::yaml::Flow
			<< refusedModPermissions.getNames();
	if (allowNativePlugins)
		out << core::yaml::Key << "AllowNativePlugins" << core::yaml::Value << true;
	if (!version.empty())
		out << core::yaml::Key << "version" << core::yaml::Value << version;
	if (!author.empty())
		out << core::yaml::Key << "author" << core::yaml::Value << author;
	if (!androidPackage.empty())
		out << core::yaml::Key << "androidPackage" << core::yaml::Value << androidPackage;
	if (!gameExecutables.empty()) {
		out << core::yaml::Key << "gameExecutables" << core::yaml::Value << core::yaml::BeginMap;
		for (const auto& [target, path]: gameExecutables) out << core::yaml::Key << target << core::yaml::Value << path;
		out << core::yaml::EndMap;
	}
	if (!description.empty())
		out << core::yaml::Key << "description" << core::yaml::Value << description;
	if (!icon.empty())
		out << core::yaml::Key << "icon" << core::yaml::Value << icon;
	if (!gamepadMappings.empty())
		out << core::yaml::Key << "gamepadMappings" << core::yaml::Value << gamepadMappings;
	out << core::yaml::Key << "window" << core::yaml::Value << core::yaml::BeginMap;
	out << core::yaml::Key << "width" << core::yaml::Value << window.width;
	out << core::yaml::Key << "height" << core::yaml::Value << window.height;
	out << core::yaml::Key << "fullscreen" << core::yaml::Value << window.fullscreen;
	out << core::yaml::Key << "resizable" << core::yaml::Value << window.resizable;
	out << core::yaml::EndMap;// window
	if (imGui)
		out << core::yaml::Key << "imGui" << core::yaml::Value << true;
	if (simulation != scene::SimulationSettings{}) {
		out << core::yaml::Key << "simulation" << core::yaml::Value << core::yaml::BeginMap;
		out << core::yaml::Key << "tickRate" << core::yaml::Value << simulation.tickRate;
		out << core::yaml::Key << "maxTicksPerFrame" << core::yaml::Value << simulation.maxTicksPerFrame;
		out << core::yaml::EndMap;// simulation
	}
	if (scriptGc != script::ScriptGcSettings{}) {
		out << core::yaml::Key << "scripting" << core::yaml::Value << core::yaml::BeginMap;
		out << core::yaml::Key << "gcGoal" << core::yaml::Value << scriptGc.goal;
		out << core::yaml::Key << "gcStepSize" << core::yaml::Value << scriptGc.stepSizeKb;
		out << core::yaml::EndMap;// scripting
	}
	if (autosave != scene::AutosaveSettings{}) {
		out << core::yaml::Key << "autosave" << core::yaml::Value << core::yaml::BeginMap;
		out << core::yaml::Key << "interval" << core::yaml::Value << autosave.intervalSeconds;
		out << core::yaml::Key << "onSceneChange" << core::yaml::Value << autosave.onSceneChange;
		out << core::yaml::Key << "slot" << core::yaml::Value << autosave.slot;
		out << core::yaml::EndMap;// autosave
	}
	if (network != owl::network::MatchRules{})
		out << core::yaml::Key << "network" << core::yaml::Value << core::YamlDocument{network.toYaml()}.getRoot();
	if (!rendererStack.isEmpty())
		out << core::yaml::Key << "RendererStack" << core::yaml::Value
			<< core::YamlDocument{rendererStack.toYaml()}.getRoot();
	if (!disabledExtensions.empty())
		out << core::yaml::Key << "disabledExtensions" << core::yaml::Value << core::yaml::Flow << disabledExtensions;
	if (!extraAssets.empty())
		out << core::yaml::Key << "extraAssets" << core::yaml::Value << core::yaml::Flow << extraAssets;
	out << core::yaml::EndMap;// OwlProject
	out << core::yaml::EndMap;
	return out.str();
}

auto Project::saveToFile(const std::filesystem::path& iFile) const -> bool {
	if (const auto written = platform::writeFileAtomic(iFile, toYaml()); !written) {
		OWL_ERROR("Project: Cannot save '{}': {}.", iFile.string(), describe(written.error()))
		return false;
	}
	return true;
}

}// namespace owl::nest
