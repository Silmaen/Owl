/**
 * @file ProjectSettings.h
 * @author Silmaen
 * @date 09/03/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <owlgui.h>

#include "../Project.h"

#include <array>
#include <string>
#include <utility>
#include <vector>

namespace owl::nest::panel {
/**
 * @brief
 *  Panel for editing project settings.
 */
class ProjectSettings final {
public:
	ProjectSettings(const ProjectSettings&) = default;

	ProjectSettings(ProjectSettings&&) = default;

	auto operator=(const ProjectSettings&) -> ProjectSettings& = default;

	auto operator=(ProjectSettings&&) -> ProjectSettings& = default;

	ProjectSettings() = default;

	~ProjectSettings() = default;

	/**
	 * @brief
	 *  Open the modal dialog for editing the given project.
	 * @param[in] iProject The project to edit.
	 */
	void open(const Project& iProject);

	/**
	 * @brief
	 *  Render the modal dialog.
	 */
	void onImGuiRender();

	/**
	 * @brief
	 *  Check whether the project was modified and accepted.
	 * @return True if changes were applied.
	 */
	[[nodiscard]] auto hasResult() const -> bool { return m_hasResult; }

	/**
	 * @brief
	 *  Consume the result.
	 * @return The edited project.
	 */
	auto consumeResult() -> Project;

	/**
	 * @brief
	 *  Consume the request to open the action map editor (the button of the Input section closes the dialog).
	 * @return True when the editor was asked for since the last call.
	 */
	[[nodiscard]] auto consumeActionMapRequest() -> bool { return std::exchange(m_actionMapRequested, false); }

private:
	/**
	 * @brief
	 *  Scan the project directory for .owl scene files.
	 */
	void scanScenes();

	/**
	 * @brief
	 *  Draw the General tab: name, first scene, default HUD and theme, version, author, description, icon.
	 */
	void renderGeneralTab();

	/**
	 * @brief
	 *  Draw the Window tab: size, fullscreen, resizable, ImGui overlay.
	 */
	void renderWindowTab();

	/**
	 * @brief
	 *  Draw the Input tab: gamepad mappings and the button that opens the input actions.
	 */
	void renderInputTab();

	/**
	 * @brief
	 *  Draw the OK and Cancel buttons; OK copies the edited buffers into the project.
	 */
	void renderFooter();

	/// Local working copy.
	Project m_localProject;
	/// Name buffer for ImGui input.
	std::string m_nameBuffer;
	/// Version buffer.
	std::string m_versionBuffer;
	/// Author buffer.
	std::string m_authorBuffer;
	/// Edited Android package name.
	std::string m_androidPackageBuffer;
	/// Edited game executables, one per desktop target of `g_gameExecutableTargets`.
	std::array<std::string, 3> m_gameExecutableBuffers;
	/// Description buffer.
	std::string m_descriptionBuffer;
	/// Icon path buffer.
	std::string m_iconBuffer;
	/// Gamepad mapping file buffer.
	std::string m_gamepadMappingsBuffer;
	/// Edit buffer of the extra asset patterns, separated by commas.
	std::string m_extraAssetsBuffer;
	/// Selected index in the scene list.
	int m_selectedSceneIndex = -1;
	/// List of available scene paths (relative to project directory).
	std::vector<std::string> m_availableScenes;
	/// `.owlhud` files of the project, relative to its folder.
	std::vector<std::string> m_availableHuds;
	/// HUD themes of the project (`.owlhudtheme`), relative to an asset folder.
	std::vector<std::string> m_availableHudThemes;
	/// Whether the popup should be opened on the next render call.
	bool m_pendingOpen = false;
	/// Whether a result is ready to be consumed.
	bool m_hasResult = false;
	/// Whether the action map editor was asked for.
	bool m_actionMapRequested = false;
};

}// namespace owl::nest::panel
