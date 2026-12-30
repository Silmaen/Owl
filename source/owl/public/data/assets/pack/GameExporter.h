/**
 * @file GameExporter.h
 * @author Silmaen
 * @date 05/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "AssetScanner.h"
#include "ExportReport.h"
#include "ExtensionPermission.h"
#include "core/expected.h"
#include "math/vectors.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace owl::data::assets::pack {
/**
 * @brief
 *  Platform an export is made for.
 */
enum struct ExportTarget : uint8_t {
	/// The platform of the exporting Owl Nest: the runner executable and its libraries join the game.
	Host,
	/// Android arm64: shaders baked as SPIR-V 1.3, no executable; the folder becomes the `assets/` of the APK.
	Android,
	/// The browser: WGSL shaders, the Web runner page as `index.html` and the `files.json` it fetches.
	Web,
	/// Linux x64: the runner executable, its libraries and `launch.sh`.
	LinuxX64,
	/// Linux arm64: the runner executable, its libraries and `launch.sh`.
	LinuxArm64,
	/// Windows x64: the runner executable and its DLLs.
	WindowsX64,
};

/**
 * @brief
 *  The desktop target of the platform this code runs on.
 * @return `LinuxX64`, `LinuxArm64` or `WindowsX64`.
 */
OWL_API auto getHostExportTarget() -> ExportTarget;

/**
 * @brief
 *  The target an export makes: `Host` resolved to the desktop target of this platform, the others as they are.
 * @param[in] iTarget The target asked for.
 * @return The target, never `Host`.
 */
OWL_API auto resolveExportTarget(ExportTarget iTarget) -> ExportTarget;

/**
 * @brief
 *  Everything needed to export a game: project metadata, window defaults and locations.
 */
struct OWL_API ExportSettings {
	/// Game display name (also the base name of the output folder, pack and executable).
	std::string gameName;
	/// First scene, relative to an asset directory (extension optional).
	std::string firstScene;
	/// Game version string.
	std::string version;
	/// Author or studio name.
	std::string author;
	/// Short game description.
	std::string description;
	/// Game icon, relative to the project directory or to an asset directory; empty for the Owl logo.
	std::string icon;
	/// HUD asset of the scenes that name none (`DefaultHud`), relative to an asset directory, forwarded to `runner.yml`.
	std::string defaultHud;
	/// HUD theme of the scenes and HUDs that name none (`DefaultHudTheme`), forwarded to `runner.yml`.
	std::string defaultHudTheme;
	/// Scene of the mod screen (`ModScreen`), forwarded to `runner.yml` and packed; empty for the screen of the engine.
	std::string modScreen;
	/// Permissions refused to every mod (`RefusedModPermissions`), forwarded to `runner.yml`.
	PermissionSet refusedModPermissions{};// NOLINT(readability-redundant-member-init) designated inits omit it
	/// Whether the native plugins of the mods load (`AllowNativePlugins`), forwarded to `runner.yml`.
	bool allowNativePlugins{false};
	/// Gamepad mapping file, relative to the project directory, packed and named in `runner.yml`; empty for none.
	std::string gamepadMappings;
	/// Project root directory (holds `game_settings.yml`).
	std::filesystem::path projectDirectory;
	/// Parent folder of the exported game; the game lands in `outputDirectory / sanitized(gameName)`.
	std::filesystem::path outputDirectory;
	/// Folder of the runner to bundle: its executable and libraries, the page of a Web build (unused for Android).
	std::filesystem::path runnerDirectory;
	/// Platform of the exported game.
	ExportTarget target{ExportTarget::Host};
	/// Default window size in pixels.
	math::vec2ui windowSize{1280, 720};
	/// Whether the game starts in fullscreen mode.
	bool fullscreen{false};
	/// Whether the game window is resizable.
	bool resizable{true};
	/// Fixed simulation ticks per second (`scene::SimulationSettings::tickRate`), forwarded to `runner.yml`.
	float tickRate{60.f};
	/// Maximum number of ticks per frame (`scene::SimulationSettings::maxTicksPerFrame`), forwarded to `runner.yml`.
	uint32_t maxTicksPerFrame{8};
	/// Garbage collector goal of the Lua states, in percent (`script::ScriptGcSettings::goal`), forwarded to `runner.yml`.
	uint32_t gcGoal{200};
	/// Garbage collector step size of the Lua states, in kilobytes, forwarded to `runner.yml`.
	uint32_t gcStepSizeKb{1};
	/// Project renderer stack as YAML (`RendererStackConfig::toYaml`), forwarded to `runner.yml`; empty for none.
	std::string rendererStackYaml;
	/// Network match rules as YAML (`network::MatchRules::toYaml`), forwarded to `runner.yml`; empty for the defaults.
	std::string networkRulesYaml;
	/// Whether the game draws an ImGui overlay: the runner creates its ImGui layer and the pack holds its fonts.
	bool imGui{false};
	/// Seconds between two autosaves (`scene::AutosaveSettings::intervalSeconds`), 0 for none, forwarded to `runner.yml`.
	float autosaveInterval{0.f};
	/// Whether the game saves when a scene starts (`scene::AutosaveSettings::onSceneChange`).
	bool autosaveOnSceneChange{false};
	/// Slot of the autosave (`scene::AutosaveSettings::slot`).
	uint32_t autosaveSlot{99};
	/// Pack flags (compression, obfuscation).
	PackFlags packFlags{PackFlags::Default};
	/// Cook cache directory; empty for `<projectDirectory>/.owl/cache/cooked`.
	std::filesystem::path cookCacheDirectory;
	/// Extension packs embedded as mods: each folder (or `.owlmod`) written to `mods/<id>.owlmod` of the game.
	std::vector<std::filesystem::path>
			extensionSources{};// NOLINT(readability-redundant-member-init) callers may omit it
	/**
	 * Executable of the game's own C++ program, shipped in place of the runner by the desktop targets (its folder
	 * gives the shared libraries); empty for the runner. Ignored by the Android and Web targets.
	 */
	std::filesystem::path gameExecutable{};// NOLINT(readability-redundant-member-init) callers may omit it
	/// Patterns of assets packed beyond those the scenes reach, with what they reference (`scanExtraAssets`).
	std::vector<std::string> extraAssets{};// NOLINT(readability-redundant-member-init) callers may omit it
};

/**
 * @brief
 *  Reasons an export can fail.
 */
enum struct ExportError : uint8_t {
	/// The scan found no asset to pack.
	NoAssets,
	/// The output folder could not be created.
	OutputDirectory,
	/// The `.owlpack` could not be written.
	PackWrite,
	/// No runner executable in the runner directory, or the game executable does not exist.
	RunnerNotFound,
	/// The runner executable could not be copied.
	RunnerCopy,
	/// The export was cancelled by the caller.
	Cancelled,
	/// An asset could not be cooked (a corrupt image, a compression failure).
	CookFailed,
	/// An extension pack could not be written as a mod of the game.
	ExtensionWrite,
	/// A project file to pack (settings, actions, gamepad mappings, font atlas) could not be read.
	FileRead,
};

/**
 * @brief
 *  Exports a project as a standalone game folder: `.owlpack`, `runner.yml`, `game_info.yml`, runner executable,
 *  shared libraries, icon, launcher and `export_report.yml` (`ExportReport`).
 *
 *  Shared by Owl Nest *Pack Game*, the `OwlNest --export` command line and the end-to-end export test. The asset
 *  scan relies on the application's asset directories, so the project directory must be registered first.
 */
class OWL_API GameExporter final {
public:
	/// Progress callback (fraction in [0, 1], step message).
	using ProgressCallback = std::function<void(float, const std::string&)>;
	/// Cancel check (returns true to abort).
	using CancelCheck = std::function<bool()>;

	/**
	 * @brief
	 *  Scan the project and list what would make the exported game incomplete.
	 * @param[in] iSettings The export settings.
	 * @param[out] oAssets The scanned assets, reusable by exportGame().
	 * @return The warnings (missing references, missing runner); empty when the export is clean.
	 */
	[[nodiscard]] static auto validate(const ExportSettings& iSettings, std::vector<AssetReference>& oAssets)
			-> std::vector<std::string>;

	/**
	 * @brief
	 *  Export the game.
	 * @param[in] iSettings The export settings.
	 * @param[in] iAssets Pre-scanned assets (from validate()); scanned again when empty.
	 * @param[in] iProgress Optional progress callback.
	 * @param[in] iCancel Optional cancel check.
	 * @return The export report (also written in the game folder), or the reason of the failure.
	 */
	[[nodiscard]] static auto exportGame(const ExportSettings& iSettings, const std::vector<AssetReference>& iAssets,
										 const ProgressCallback& iProgress = {}, const CancelCheck& iCancel = {})
			-> expected<ExportReport, ExportError>;

	/**
	 * @brief
	 *  Describe an export error for the user.
	 * @param[in] iError The error.
	 * @return A short human-readable message.
	 */
	[[nodiscard]] static auto getErrorMessage(ExportError iError) -> std::string_view;

	/**
	 * @brief
	 *  Turn a game name into a file name (path separators, reserved characters and spaces become `_`).
	 * @param[in] iName The game name.
	 * @return The sanitized name.
	 */
	[[nodiscard]] static auto sanitizeFilename(const std::string& iName) -> std::string;

	/**
	 * @brief
	 *  Rewrite the absolute `pat:` texture references of a scene or tileset into pack-relative `nam:` ones.
	 * @param[in] iText The YAML text.
	 * @param[in] iAssets The packed assets (disk path to pack path mapping).
	 * @return The rewritten text.
	 */
	[[nodiscard]] static auto relocateAbsolutePaths(const std::string& iText,
													const std::vector<AssetReference>& iAssets) -> std::string;
};

}// namespace owl::data::assets::pack
