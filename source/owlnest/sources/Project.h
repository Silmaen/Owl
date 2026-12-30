/**
 * @file Project.h
 * @author Silmaen
 * @date 09/03/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <core/FormatVersion.h>
#include <data/assets/pack/GameExporter.h>
#include <network/Match.h>
#include <owlgui.h>
#include <renderer/RenderStack.h>
#include <scene/Autosave.h>
#include <scene/SimulationClock.h>
#include <script/ScriptEngine.h>

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace owl::nest {
/**
 * @brief
 *  Structure representing an Owl Nest project.
 */
struct Project {
	/// Project display name.
	std::string name;
	/// Relative path to the first scene.
	std::string firstScene;
	/// Game version string (freeform, e.g., "1.0.0"); empty: the game follows the engine version.
	std::string version;
	/// Engine version that created or last upgraded the project (`engineVersion`), empty for an earlier Owl.
	std::string engineVersion;
	/// Author or studio name.
	std::string author;
	/// Short project description.
	std::string description;
	/// HUD asset (`.owlhud`, relative to an asset folder) of the scenes that name none; empty for none.
	std::string defaultHud;
	/// HUD theme of the scenes and HUDs that name none (`DefaultHudTheme`), relative to an asset folder.
	std::string defaultHudTheme;
	/// Scene of the mod screen (`ModScreen`), relative to an asset folder; empty for the screen of the engine.
	std::string modScreen;
	/// Permissions refused to every mod and plugin, whatever its manifest asks (`RefusedModPermissions`).
	data::assets::pack::PermissionSet refusedModPermissions;
	/// Whether the native plugins of the mods and plugins load (`AllowNativePlugins`, off by default).
	bool allowNativePlugins{false};
	/// Relative path to the project icon (PNG, relative to project directory).
	std::string icon;
	/// Optional gamepad mapping file (SDL_GameControllerDB format), relative to the project directory.
	std::string gamepadMappings;
	/// Android package name of the game (`com.studio.game`); empty, one is made from the name.
	std::string androidPackage;
	/// Game executable of each desktop target (`gameExecutables:`, target name to path relative to the project).
	std::map<std::string, std::string> gameExecutables;
	/// Absolute path to the project root directory.
	std::filesystem::path projectDirectory;

	/// Window configuration settings.
	struct WindowSettings {
		/// Default window width in pixels.
		uint32_t width{1280};
		/// Default window height in pixels.
		uint32_t height{720};
		/// Whether to start in fullscreen mode.
		bool fullscreen{false};
		/// Whether the window is resizable.
		bool resizable{true};
	};
	/// Window settings for the game.
	WindowSettings window;
	/// Whether the exported game draws an ImGui overlay (`imGui:`): its runner creates the ImGui layer and packs its fonts.
	bool imGui{false};

	/// Fixed simulation tick of the game (`simulation:`): rate of `on_tick` and of the physics steps.
	scene::SimulationSettings simulation;
	/// When the game saves itself (`autosave:`): interval, on scene change, slot.
	scene::AutosaveSettings autosave;
	/// Garbage collector of the Lua states (`scripting:` `gcGoal`, `gcStepSize`), never set by a script.
	script::ScriptGcSettings scriptGc;
	/// Rules of the game's network matches (`network:`): model, players, crossplay, minimum machine, replication.
	owl::network::MatchRules network;

	/// Project-level renderer stack definition. Empty → engine falls back to a single Renderer2D.
	renderer::RendererStackConfig rendererStack;

	/// Ids of the extension packs of `extensions/` left out (`disabledExtensions:`); every other pack is enabled.
	std::vector<std::string> disabledExtensions;
	/// Patterns of the assets packed beyond those the scenes reach (`extraAssets:`): what scripts load by a computed name.
	std::vector<std::string> extraAssets;

	/**
	 * @brief
	 *  Enabled extension packs of the project: mounted as plugins by Owl Nest, embedded as mods by Pack Game.
	 * @return The pack folders, sorted.
	 */
	[[nodiscard]] auto getEnabledExtensions() const -> std::vector<std::filesystem::path>;

	/**
	 * @brief
	 *  Format descriptor of `owl_project.yml`, with its migration chain.
	 * @return The project format.
	 */
	[[nodiscard]] static auto format() -> const core::DocumentFormat&;

	/**
	 * @brief
	 *  Load project configuration from a YAML file.
	 *
	 * An older format version is migrated, a newer one is refused.
	 * @param[in] iFile The file to load.
	 * @return True on success; on failure the project is left as it was.
	 */
	[[nodiscard]] auto loadFromFile(const std::filesystem::path& iFile) -> bool;

	/**
	 * @brief
	 *  The project as the text of its `owl_project.yml`.
	 * @return The YAML document `saveToFile` writes.
	 */
	[[nodiscard]] auto toYaml() const -> std::string;

	/**
	 * @brief
	 *  Save project configuration to a YAML file, atomically: a failed save keeps the previous file.
	 * @param[in] iFile The file to save.
	 * @return True on success.
	 */
	[[nodiscard]] auto saveToFile(const std::filesystem::path& iFile) const -> bool;

	/**
	 * @brief
	 *  Check if a project is currently loaded.
	 * @return True if a project directory is set.
	 */
	[[nodiscard]] auto isLoaded() const -> bool { return !projectDirectory.empty(); }

	/**
	 * @brief
	 *  Version of the game: its own `version`, or the engine version when it has none (the Engine Demo and the
	 *  sample games, which follow the engine).
	 * @return The version written in the exported game.
	 */
	[[nodiscard]] auto getGameVersion() const -> std::string;

	/**
	 * @brief
	 *  Game executable the project ships in place of the runner on a target.
	 * @param[in] iTarget The export target (`Host` resolves to this computer's).
	 * @return The absolute path of the executable, empty when the target uses the runner.
	 */
	[[nodiscard]] auto getGameExecutable(data::assets::pack::ExportTarget iTarget) const -> std::filesystem::path;

	/**
	 * @brief
	 *  Android package name of the game: its own `androidPackage`, or `org.owlengine.<name>` from the project name.
	 * @return A valid package name (lower-case letters, digits and underscores, two segments at least).
	 */
	[[nodiscard]] auto getAndroidPackage() const -> std::string;

	/**
	 * @brief
	 *  Add the mappings of the project gamepad mapping file to the input layer (GLFW keeps them until exit).
	 * @return True if the project has no mapping file or if its mappings were added.
	 */
	[[nodiscard]] auto loadGamepadMappings() const -> bool;

	/**
	 * @brief
	 *  Build the game export settings of this project.
	 * @param[in] iOutputDir Parent folder of the exported game.
	 * @param[in] iRunnerDir Folder holding the OwlRunner executable and the shared libraries.
	 * @return The export settings (default pack flags).
	 */
	[[nodiscard]] auto makeExportSettings(const std::filesystem::path& iOutputDir,
										  const std::filesystem::path& iRunnerDir) const
			-> data::assets::pack::ExportSettings;
};

}// namespace owl::nest
