/**
 * @file EditorSettings.cpp
 * @author Silmaen
 * @date 16/02/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "EditorSettings.h"

#include <algorithm>
#include <core/YamlEmitter.h>
#include <cstdint>
#include <fstream>
#include <optional>
#include <string>


namespace owl::nest {

namespace {

auto projectKey(const std::filesystem::path& iProjectDir) -> std::string {
	auto normal = iProjectDir.lexically_normal();
	if (!normal.has_filename() && normal.has_relative_path())
		normal = normal.parent_path();
	return normal.generic_string();
}

auto readSession(const core::YamlNode& iNode) -> ProjectSession {
	ProjectSession session;
	if (const auto docs = iNode["documents"]; docs && docs.isSequence()) {
		for (const auto doc: docs) session.documents.push_back(doc.as<std::string>());
	}
	session.activeDocument = iNode["active"].as<std::string>("");
	session.selectedEntity = iNode["selectedEntity"].as<uint64_t>(0);
	return session;
}

}// namespace

auto ProjectSession::toStored(const std::filesystem::path& iProjectDir, const std::filesystem::path& iFile)
		-> std::string {
	const auto relative = iFile.lexically_normal().lexically_relative(iProjectDir.lexically_normal());
	if (relative.empty() || *relative.begin() == "..")
		return iFile.lexically_normal().generic_string();
	return relative.generic_string();
}

auto ProjectSession::resolve(const std::filesystem::path& iProjectDir, const std::string& iStored)
		-> std::filesystem::path {
	const std::filesystem::path stored{iStored};
	return stored.is_absolute() ? stored : (iProjectDir / stored).lexically_normal();
}

void EditorSettings::setProjectSession(const std::filesystem::path& iProjectDir, const ProjectSession& iSession) {
	projectSessions[projectKey(iProjectDir)] = iSession;
}

auto EditorSettings::getProjectSession(const std::filesystem::path& iProjectDir) const
		-> std::optional<ProjectSession> {
	if (const auto it = projectSessions.find(projectKey(iProjectDir)); it != projectSessions.end())
		return it->second;
	return std::nullopt;
}

void EditorSettings::pushRecentProject(const std::filesystem::path& iProjectDir) {
	const auto canonical = projectKey(iProjectDir);
	// Remove any existing entry for this project.
	std::erase_if(recentProjects, [&canonical](const std::string& iEntry) -> bool { return iEntry == canonical; });
	// Insert at the front.
	recentProjects.insert(recentProjects.begin(), canonical);
	// Cap the list length.
	if (recentProjects.size() > maxRecentProjects)
		recentProjects.resize(maxRecentProjects);
}

void EditorSettings::removeRecentProject(const std::filesystem::path& iProjectDir) {
	const auto canonical = projectKey(iProjectDir);
	std::erase_if(recentProjects, [&canonical](const std::string& iEntry) -> bool { return iEntry == canonical; });
}

namespace {

void readStrings(const core::YamlNode& iNode, std::vector<std::string>& oStrings) {
	if (!iNode || !iNode.isSequence())
		return;
	oStrings.clear();
	for (const auto entry: iNode) oStrings.push_back(entry.as<std::string>());
}

}// namespace

namespace {

// Read `iKey` into `oValue` when the file has it, else leave the default.
template<typename T>
void readKey(const core::YamlNode& iConfig, const char* iKey, T& oValue) {
	if (iConfig[iKey])
		oValue = iConfig[iKey].as<T>();
}

// Read `iKey` into `oValue` clamped to the range, when the file has it.
template<typename T>
void readClamped(const core::YamlNode& iConfig, const char* iKey, T& oValue, const T iMin, const T iMax) {
	if (iConfig[iKey])
		oValue = std::clamp(iConfig[iKey].as<T>(), iMin, iMax);
}

// Read `iKey` into `oValue` raised to `iMin`, when the file has it.
template<typename T>
void readAtLeast(const core::YamlNode& iConfig, const char* iKey, T& oValue, const T iMin) {
	if (iConfig[iKey])
		oValue = std::max(iMin, iConfig[iKey].as<T>());
}

}// namespace

void EditorSettings::loadFromFile(const std::filesystem::path& iFile) {
	if (!exists(iFile))
		return;
	const auto dataDocument = core::YamlDocument::fromFile(iFile);
	const auto data = dataDocument->getRoot();
	if (auto config = data["EditorSettings"]; config) {
		readKey(config, "showStats", showStats);
		readKey(config, "showAllFiles", showAllFiles);
		readKey(config, "logLevel", logLevel);
		if (config["themePreset"]) {
			const auto preset = gui::Theme::presetFromName(config["themePreset"].as<std::string>());
			for (const auto& [candidate, name]: gui::Theme::getPresetNames()) {
				if (candidate == preset)
					themePreset = name;
			}
		}
		readClamped(config, "codeEditorFontSize", codeEditorFontSize, 8, 48);
		readClamped(config, "uiFontSize", uiFontSize, 14, 24);
		readClamped(config, "textScalePercent", textScalePercent, 75, 150);
		readKey(config, "snapEnabled", snapEnabled);
		readAtLeast(config, "snapStep", snapStep, 0.0001f);
		readAtLeast(config, "snapMultiplier", snapMultiplier, 0.0001f);
		readClamped(config, "snapRotationDegrees", snapRotationDegrees, 0.1f, 180.f);
		readKey(config, "snapAutoFromTilemap", snapAutoFromTilemap);
		readKey(config, "showCameraGizmos", showCameraGizmos);
		readKey(config, "graphSnap", graphSnap);
		readKey(config, "showCameraPreview", showCameraPreview);
		readKey(config, "showFrameChip", showFrameChip);
		readKey(config, "showNetworkChip", showNetworkChip);
		readKey(config, "showGrid", showGrid);
		readKey(config, "showHud", showHud);
		readClamped(config, "editorAmbient", editorAmbient, 0.f, 2.f);
		readKey(config, "gridOnGround", gridOnGround);
		readKey(config, "showNavGraph", showNavGraph);
		readKey(config, "showTriggerIcons", showTriggerIcons);
		readKey(config, "playControlsCollapsed", playControlsCollapsed);
		readKey(config, "gizmoWorldSpace", gizmoWorldSpace);
		readClamped(config, "cameraRotatePercent", cameraRotatePercent, 10, 300);
		readClamped(config, "cameraPanPercent", cameraPanPercent, 10, 300);
		readClamped(config, "cameraZoomPercent", cameraZoomPercent, 10, 300);
		readKey(config, "cameraInvertY", cameraInvertY);
		readClamped(config, "cameraDeadZone", cameraDeadZone, 0, 20);
		readClamped(config, "cameraFlySpeed", cameraFlySpeed, 0.1f, 100.f);
		if (config["viewNavigation"])
			viewNavigation = panel::parseViewNavigationMode(config["viewNavigation"].as<std::string>())
									 .value_or(panel::ViewNavigationMode::Standard);
		readClamped(config, "autosaveIntervalSeconds", autosaveIntervalSeconds, 0, 3600);
		readClamped(config, "frameRateLimit", frameRateLimit, 0, 1000);
		readClamped(config, "backgroundFrameRateLimit", backgroundFrameRateLimit, 0, 1000);
		readClamped(config, "idleWaitMs", idleWaitMs, 0, 1000);
		readKey(config, "mcpEnabled", mcpEnabled);
		readClamped(config, "mcpPort", mcpPort, 1024, 65535);
		readKey(config, "runnerServer", runnerServer);
		readKey(config, "signWindowsPfx", signWindowsPfx);
		readKey(config, "signWindowsCommand", signWindowsCommand);
		readKey(config, "signAndroidKeystore", signAndroidKeystore);
		readKey(config, "layoutPreset", layoutPreset);
		readKey(config, "layoutVersion", layoutVersion);
		if (const auto bindings = config["keybindings"]; bindings && bindings.isMap()) {
			keybindingOverrides.clear();
			for (const auto pair: bindings) keybindingOverrides[std::string{pair.getKey()}] = pair.as<std::string>();
		}
		readStrings(config["consoleHistory"], consoleHistory);
		readStrings(config["recentProjects"], recentProjects);
		if (const auto sessions = config["projectSessions"]; sessions && sessions.isSequence()) {
			projectSessions.clear();
			for (const auto session: sessions) {
				if (const auto project = session["project"].as<std::string>(""); !project.empty())
					projectSessions[project] = readSession(session);
			}
		}
	}
}

void EditorSettings::saveToFile(const std::filesystem::path& iFile) const {
	core::YamlEmitter out;
	out << core::yaml::BeginMap;
	out << core::yaml::Key << "EditorSettings" << core::yaml::Value << core::yaml::BeginMap;
	out << core::yaml::Key << "showStats" << core::yaml::Value << showStats;
	out << core::yaml::Key << "showAllFiles" << core::yaml::Value << showAllFiles;
	out << core::yaml::Key << "logLevel" << core::yaml::Value << logLevel;
	out << core::yaml::Key << "themePreset" << core::yaml::Value << themePreset;
	out << core::yaml::Key << "codeEditorFontSize" << core::yaml::Value << codeEditorFontSize;
	out << core::yaml::Key << "uiFontSize" << core::yaml::Value << uiFontSize;
	out << core::yaml::Key << "textScalePercent" << core::yaml::Value << textScalePercent;
	out << core::yaml::Key << "snapEnabled" << core::yaml::Value << snapEnabled;
	out << core::yaml::Key << "snapStep" << core::yaml::Value << snapStep;
	out << core::yaml::Key << "snapMultiplier" << core::yaml::Value << snapMultiplier;
	out << core::yaml::Key << "snapRotationDegrees" << core::yaml::Value << snapRotationDegrees;
	out << core::yaml::Key << "snapAutoFromTilemap" << core::yaml::Value << snapAutoFromTilemap;
	out << core::yaml::Key << "showCameraGizmos" << core::yaml::Value << showCameraGizmos;
	out << core::yaml::Key << "graphSnap" << core::yaml::Value << graphSnap;
	out << core::yaml::Key << "showCameraPreview" << core::yaml::Value << showCameraPreview;
	out << core::yaml::Key << "showFrameChip" << core::yaml::Value << showFrameChip;
	out << core::yaml::Key << "showNetworkChip" << core::yaml::Value << showNetworkChip;
	out << core::yaml::Key << "showGrid" << core::yaml::Value << showGrid;
	out << core::yaml::Key << "showHud" << core::yaml::Value << showHud;
	out << core::yaml::Key << "editorAmbient" << core::yaml::Value << editorAmbient;
	out << core::yaml::Key << "gridOnGround" << core::yaml::Value << gridOnGround;
	out << core::yaml::Key << "showNavGraph" << core::yaml::Value << showNavGraph;
	out << core::yaml::Key << "showTriggerIcons" << core::yaml::Value << showTriggerIcons;
	out << core::yaml::Key << "playControlsCollapsed" << core::yaml::Value << playControlsCollapsed;
	out << core::yaml::Key << "gizmoWorldSpace" << core::yaml::Value << gizmoWorldSpace;
	out << core::yaml::Key << "cameraRotatePercent" << core::yaml::Value << cameraRotatePercent;
	out << core::yaml::Key << "cameraPanPercent" << core::yaml::Value << cameraPanPercent;
	out << core::yaml::Key << "cameraZoomPercent" << core::yaml::Value << cameraZoomPercent;
	out << core::yaml::Key << "cameraInvertY" << core::yaml::Value << cameraInvertY;
	out << core::yaml::Key << "cameraDeadZone" << core::yaml::Value << cameraDeadZone;
	out << core::yaml::Key << "cameraFlySpeed" << core::yaml::Value << cameraFlySpeed;
	out << core::yaml::Key << "viewNavigation" << core::yaml::Value << std::string{panel::getName(viewNavigation)};
	out << core::yaml::Key << "autosaveIntervalSeconds" << core::yaml::Value << autosaveIntervalSeconds;
	out << core::yaml::Key << "frameRateLimit" << core::yaml::Value << frameRateLimit;
	out << core::yaml::Key << "backgroundFrameRateLimit" << core::yaml::Value << backgroundFrameRateLimit;
	out << core::yaml::Key << "idleWaitMs" << core::yaml::Value << idleWaitMs;
	out << core::yaml::Key << "mcpEnabled" << core::yaml::Value << mcpEnabled;
	out << core::yaml::Key << "mcpPort" << core::yaml::Value << mcpPort;
	out << core::yaml::Key << "runnerServer" << core::yaml::Value << runnerServer;
	out << core::yaml::Key << "signWindowsPfx" << core::yaml::Value << signWindowsPfx;
	out << core::yaml::Key << "signWindowsCommand" << core::yaml::Value << signWindowsCommand;
	out << core::yaml::Key << "signAndroidKeystore" << core::yaml::Value << signAndroidKeystore;
	out << core::yaml::Key << "layoutPreset" << core::yaml::Value << layoutPreset;
	out << core::yaml::Key << "layoutVersion" << core::yaml::Value << layoutVersion;
	if (!keybindingOverrides.empty()) {
		out << core::yaml::Key << "keybindings" << core::yaml::Value << core::yaml::BeginMap;
		for (const auto& [id, shortcut]: keybindingOverrides)
			out << core::yaml::Key << id << core::yaml::Value << shortcut;
		out << core::yaml::EndMap;
	}
	if (!consoleHistory.empty()) {
		out << core::yaml::Key << "consoleHistory" << core::yaml::Value << core::yaml::BeginSeq;
		for (const auto& line: consoleHistory) out << core::yaml::DoubleQuoted << line;
		out << core::yaml::EndSeq;
	}
	if (!recentProjects.empty()) {
		out << core::yaml::Key << "recentProjects" << core::yaml::Value << core::yaml::BeginSeq;
		for (const auto& path: recentProjects) out << path;
		out << core::yaml::EndSeq;
	}
	// Sessions of projects that left the recent list are dropped, which bounds the file.
	if (std::ranges::any_of(recentProjects, [this](const std::string& iProject) -> bool {
			return projectSessions.contains(iProject);
		})) {
		out << core::yaml::Key << "projectSessions" << core::yaml::Value << core::yaml::BeginSeq;
		for (const auto& project: recentProjects) {
			const auto it = projectSessions.find(project);
			if (it == projectSessions.end())
				continue;
			out << core::yaml::BeginMap;
			out << core::yaml::Key << "project" << core::yaml::Value << project;
			out << core::yaml::Key << "documents" << core::yaml::Value << core::yaml::BeginSeq;
			for (const auto& doc: it->second.documents) out << doc;
			out << core::yaml::EndSeq;
			out << core::yaml::Key << "active" << core::yaml::Value << it->second.activeDocument;
			out << core::yaml::Key << "selectedEntity" << core::yaml::Value << it->second.selectedEntity;
			out << core::yaml::EndMap;
		}
		out << core::yaml::EndSeq;
	}
	out << core::yaml::EndMap;
	out << core::yaml::EndMap;

	std::ofstream fileOut(iFile);
	fileOut << out.str();
	fileOut.close();
}

}// namespace owl::nest
