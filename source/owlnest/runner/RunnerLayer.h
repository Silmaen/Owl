/**
 * @file RunnerLayer.h
 * @author Silmaen
 * @date 21/12/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "FrameBench.h"
#include "ScenarioTest.h"
#include "SmokeTest.h"

#include <data/assets/pack/ExtensionPermission.h>
#include <data/assets/pack/PackReader.h>
#include <network/Match.h>
#include <owl.h>
#include <scene/Autosave.h>
#include <scene/LevelLoader.h>
#include <scene/LoadingScreen.h>
#include <scene/Replay.h>
#include <scene/SceneSerializer.h>
#include <scene/SimulationClock.h>
#include <script/ScriptEngine.h>
#include <window/Window.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace owl::nest::runner {
/// Configuration loaded from runner.yml.
struct RunnerConfig {
	/// Relative path to the first scene.
	std::string firstScene;
	/// Optional path to an asset pack file.
	std::string packFile;
	/// Folder of the mods (`ModsDirectory`, relative to the game folder): `.owlmod` files and pack folders.
	std::string modsDirectory{"mods"};
	/// Game display name (for window title and save directory).
	std::string gameName;
	/// Game version string.
	std::string version;
	/// Author name.
	std::string author;
	/// Relative path to the game icon.
	std::string icon;
	/// Gamepad mapping file (`GamepadMappings`), in the pack or an asset directory; empty for none.
	std::string gamepadMappings;
	/// HUD asset of the scenes that name none (`DefaultHud`); empty for none.
	std::string defaultHud;
	/// HUD theme of the scenes and HUDs that name none (`DefaultHudTheme`); empty for none.
	std::string defaultHudTheme;
	/// Scene of the mod screen (`ModScreen`); empty for the screen of the engine.
	std::string modScreen;
	/// Permissions the game refuses to every mod, whatever its manifest asks (`RefusedModPermissions`).
	data::assets::pack::PermissionSet refusedModPermissions;
	/// Whether the native plugins of the mods load (`AllowNativePlugins`).
	bool allowNativePlugins{false};
	/// Window width in pixels.
	uint32_t windowWidth{1280};
	/// Window height in pixels.
	uint32_t windowHeight{720};
	/// Whether to start in fullscreen mode.
	bool fullscreen{false};
	/// Whether the window is resizable.
	bool resizable{true};
	/// Fixed simulation tick of the game (`TickRate`, `MaxTicksPerFrame`).
	scene::SimulationSettings simulation;
	/// Garbage collector of the Lua states (`GcGoal`, `GcStepSize`).
	script::ScriptGcSettings scriptGc;
	/// When the game saves itself (`AutosaveInterval`, `AutosaveOnSceneChange`, `AutosaveSlot`).
	scene::AutosaveSettings autosave;
	/// Rules of the game's network matches (`Network`).
	network::MatchRules network;
	/**
	 * @brief
	 *  Renderer-stack definition forwarded from the project's `RendererStack:` block.
	 * The runner consumes it on startup (and after every cross-level teleport) to call `Renderer::setRenderStack`:
	 * without it, packaged games fall back to a single implicit `Renderer2D` and any scene that relies on a custom
	 * stack (raycaster, voxel, screen-overlay UI) renders incorrectly.
	 */
	renderer::RendererStackConfig rendererStack;

	/**
	 * @brief
	 *  Load configuration from a YAML file.
	 */
	void loadYaml(const std::filesystem::path& iPath);

	/**
	 * @brief
	 *  Save configuration to a YAML file.
	 */
	void saveYaml(const std::filesystem::path& iPath) const;
};

/// Replay files of a run (`--record`, `--replay`): both apply to the first scene played.
struct ReplayOptions {
	/// File the session of the first scene is recorded to, empty for none.
	std::filesystem::path record;
	/// File of the session the first scene replays, empty for none.
	std::filesystem::path replay;
};

/**
 * @brief
 *  Layer that plays a game: the packed game of `runner.yml`, a frame bench or a scenario.
 */
class RunnerLayer final : public app::layer::Layer {
public:
	RunnerLayer(const RunnerLayer&) = delete;

	RunnerLayer(RunnerLayer&&) = delete;

	auto operator=(const RunnerLayer&) -> RunnerLayer& = delete;

	auto operator=(RunnerLayer&&) -> RunnerLayer& = delete;

	/**
	 * @brief
	 *  Constructor.
	 * @param[in] iSmokeTest Smoke-test options (inactive by default).
	 */
	explicit RunnerLayer(const SmokeTest& iSmokeTest = {});

	/**
	 * @brief
	 *  Constructor for a frame bench run: the scene comes from the options instead of `runner.yml`.
	 * @param[in] iBench The frame bench options.
	 */
	explicit RunnerLayer(const FrameBenchOptions& iBench);

	/**
	 * @brief
	 *  Constructor for a scripted headless run: the scene and the steps come from the scenario.
	 * @param[in] iScenario The scenario.
	 */
	explicit RunnerLayer(ScenarioTest iScenario);

	~RunnerLayer() override = default;

	/**
	 * @brief
	 *  Handle the attach event.
	 */
	void onAttach() override;

	/**
	 * @brief
	 *  Handle the detach event.
	 */
	void onDetach() override;

	/**
	 * @brief
	 *  Hot reload: reload the running scene when its file changed, else hand the file to the scene (tilesets,
	 *  tilemaps, Lua scripts).
	 * @param[in] iFile The changed file.
	 */
	void onAssetFileChanged(const std::filesystem::path& iFile);

	/**
	 * @brief
	 *  Handle the update event.
	 * @param[in] iTimeStep Frame time delta.
	 */
	void onUpdate(const core::Timestep& iTimeStep) override;

	/**
	 * @brief
	 *  Handle the event event.
	 * @param[in,out] ioEvent The incoming event.
	 */
	void onEvent(event::Event& ioEvent) override;

	/**
	 * @brief
	 *  Handle the im gui render event.
	 * @param[in] iTimeStep Frame time delta.
	 */
	void onImGuiRender(const core::Timestep& iTimeStep) override;

	/**
	 * @brief
	 *  Get the active scene.
	 * @return The active scene.
	 */
	[[nodiscard]] auto getActiveScene() const -> const shared<scene::Scene>& { return m_activeScene; }

	/**
	 * @brief
	 *  Record or replay the session of the first scene played.
	 * @param[in] iOptions The replay files.
	 * @return False if the replay file cannot be read.
	 */
	auto setReplayOptions(const ReplayOptions& iOptions) -> bool;

private:
	/**
	 * @brief
	 *  Arm the recording or the replay on the first scene, before its runtime starts.
	 */
	void armReplay();

	/**
	 * @brief
	 *  Check whether the replay of the frame bench is over: its last frame played, or the scene that played it left.
	 * @return True when the frame bench must stop on the replay.
	 */
	[[nodiscard]] auto isReplayOver() const -> bool;

	/**
	 * @brief
	 *  Write the recorded session, once, before the recorded scene stops.
	 */
	void saveRecording();

	/**
	 * @brief
	 *  Handle the key pressed event.
	 * @param[in,out] ioEvent The incoming event.
	 * @return True when the event was consumed.
	 */
	static auto onKeyPressed(const event::KeyPressedEvent& ioEvent) -> bool;

	/**
	 * @brief
	 *  Handle the mouse button pressed event.
	 * @param[in,out] ioEvent The incoming event.
	 * @return True when the event was consumed.
	 */
	static auto onMouseButtonPressed(const event::MouseButtonPressedEvent& ioEvent) -> bool;

	/**
	 * @brief
	 *  Handle teleport request.
	 */
	void handleTeleportRequest();
	/**
	 * @brief
	 *  Place the player at the teleport target of a freshly started scene, with the stored velocity rotated.
	 */
	void applyPendingTeleport();
	/**
	 * @brief
	 *  Clear the frame, size the active scene and run it: start it when edited, else play it or its transition.
	 * @param[in] iTimeStep The frame time step.
	 */
	void updateActiveScene(const core::Timestep& iTimeStep);
	/**
	 * @brief
	 *  Advance the started scene: the screen transition when one is in flight, else a frame of the game.
	 * @param[in] iTimeStep The frame time step.
	 */
	void updateStartedScene(const core::Timestep& iTimeStep);
	/**
	 * @brief
	 *  Run one frame of the game: inputs, scene update, quit, level change and save or load requests.
	 * @param[in] iTimeStep The frame time step.
	 */
	void updateGameFrame(const core::Timestep& iTimeStep);

	/**
	 * @brief
	 *  Swap to the level the loader built: the old one stops only once the new one loaded.
	 * @param[in] iResult The level built by `m_levelLoader`.
	 */
	void finishTransition(const scene::LevelLoader::Result& iResult);

	/**
	 * @brief
	 *  Build the engine's `RenderStack` from `m_config.rendererStack` filtered by the active scene's
	 *  `EnabledRenderers`, and install it via `Renderer::setRenderStack`.
	 * Called at startup and after every scene swap so per-scene overrides apply after a teleport.
	 */
	void installRenderStack();

	/**
	 * @brief
	 *  Add the mappings of `m_config.gamepadMappings`, read from an asset directory or the open pack.
	 */
	void loadGamepadMappings() const;

	/**
	 * @brief
	 *  Load the game's `input_actions.yml` from an asset directory or the open pack; the built-in actions otherwise.
	 */
	void loadActionMap() const;

	/**
	 * @brief
	 *  Load the game's `localisation.yml` from an asset directory or the open pack; no translation otherwise.
	 */
	void loadLocalisation() const;

	/**
	 * @brief
	 *  Load a scene straight from a source project (frame bench, scenario): project assets, renderer stack and
	 *  game settings (no user settings, so the run does not depend on the machine), null input, the scene.
	 * @param[in] iProject The project directory, empty for none.
	 * @param[in] iScene The scene file.
	 * @param[in] iMode Name of the mode, for the messages.
	 * @return True when the scene was loaded; otherwise the exit code is 2 and the application closes.
	 */
	auto attachSourceScene(const std::filesystem::path& iProject, const std::filesystem::path& iScene,
						   std::string_view iMode) -> bool;

	/**
	 * @brief
	 *  Frame bench start-up: project assets and renderer stack, scene, null input, timings.
	 */
	void attachFrameBench();

	/**
	 * @brief
	 *  Mount extension packs as mods, before the first scene loads.
	 * @param[in] iPaths `.owlmod` files, pack folders (holding `extension.yml`) or folders of packs.
	 */
	static void mountMods(const std::vector<std::filesystem::path>& iPaths);

	/**
	 * @brief
	 *  Scenario step at the top of `onUpdate`: run the due expectations, set the inputs, stop when it is over.
	 * @return False when the scenario is over and the frame must be skipped.
	 */
	auto stepScenario() -> bool;

	/**
	 * @brief
	 *  Write the frame bench report, set the exit code and stop the application.
	 * @param[in] iInterrupted True when the run stopped before the end.
	 */
	void finishFrameBench(bool iInterrupted);

	/**
	 * @brief
	 *  Frame bench step at the top of `onUpdate`: close the previous frame, stop when the bench is done.
	 * @return False when the bench is over and the frame must be skipped.
	 */
	auto stepFrameBench() -> bool;

	/**
	 * @brief
	 *  Read the offscreen capture target back and write it as the `--capture` PNG.
	 * @return True on success.
	 */
	[[nodiscard]] auto writeCapture() const -> bool;

	/**
	 * @brief
	 *  Write the capture target as the picture of a scenario `capture` step; the Null renderer has none, so it skips.
	 * @param[in] iFile The PNG to write.
	 * @return Empty on success, else why the step fails.
	 */
	[[nodiscard]] auto captureScenarioFrame(const std::filesystem::path& iFile) const -> std::string;

	/**
	 * @brief
	 *  Read the entity of the `--pick` pixels from the picking attachment of the capture target, one pixel per frame.
	 */
	void samplePicks();

	/**
	 * @brief
	 *  Run the scene update (cursor capture outside a frame bench, phase timings inside).
	 * @param[in] iTimeStep Time step fed to the scene.
	 */
	void updateSceneRuntime(const core::Timestep& iTimeStep);

	/**
	 * @brief
	 *  Load a scene from the open pack, or from the asset directories, into a fresh active scene.
	 * @param[in] iSceneName Pack path or file path of the scene.
	 * @return True when the scene was loaded.
	 */
	auto loadScene(const std::string& iSceneName) -> bool;

	/**
	 * @brief
	 *  Collect the scenes the smoke test plays: the first scene, then every other scene in the pack.
	 */
	void initSmokeTest();

	/**
	 * @brief
	 *  Count a smoke-test frame and switch to the next scene (or quit) once the scene played enough frames.
	 * @return True when the application is closing.
	 */
	auto stepSmokeTest() -> bool;

	/// The scene playing.
	shared<scene::Scene> m_activeScene;
	/// File the first scene's session is recorded to, cleared once written.
	std::filesystem::path m_recordFile;
	/// Session the first scene replays.
	shared<const scene::Replay> mp_replay;
	/// Whether the first scene already started (the replay options are spent).
	bool m_replayArmed = false;
	/// Scene the replay plays, as long as it is the active one.
	weak<scene::Scene> m_replayScene;
	/// Replay frames played, as of the last frame of the scene that replayed.
	uint64_t m_replayTicks{0};
	/// File of the running scene (empty when it came from a pack), reloaded by the hot reload.
	std::filesystem::path m_scenePath;
	/// Id of the hot reload listener.
	uint32_t m_hotReloadListener = 0;
	/// Size of the window the scene renders into.
	math::vec2ui m_viewportSize = {0, 0};
	/// Configuration read from `runner.yml` and the project.
	RunnerConfig m_config;
	/// Cursor capture of the running scene.
	window::CursorCapture m_cursorCapture;
	/// If true, need to apply velocity after physics init on next frame.
	bool m_pendingTeleportVelocity = false;
	/// Stored velocity to apply after cross-level teleport physics init.
	math::vec2f m_teleportVelocity = {0.f, 0.f};
	/// Stored target name for cross-level teleport (to apply rotation after loading).
	std::string m_teleportTargetName;
	/// Asynchronous load of the level a teleport asks for.
	scene::LevelLoader m_levelLoader;
	/// Loading screen of the scene transitions.
	scene::LoadingScreen m_loadingScreen;
	/// Counts the frames and scene changes against the autosave policy.
	scene::Autosaver m_autosaver;
	/// Frame bench driver (nullptr in a normal run).
	uniq<FrameBench> m_frameBench;
	/// Offscreen target the scene renders into when the frame bench writes a capture.
	shared<renderer::gpu::Framebuffer> m_captureTarget;
	/// Entity id last read at each `--pick` pixel (`-1` for none).
	std::vector<int> m_pickedIds;
	/// Frames sampled by `samplePicks`.
	uint32_t m_pickFrame = 0;
	/// Scripted headless run (nullptr in a normal run).
	uniq<ScenarioTest> m_scenario;
	/// Smoke-test options.
	SmokeTest m_smokeTest;
	/// Fixed time step of the smoke test, when `SmokeTest::timeStepMs` is set.
	core::Timestep m_smokeStep;
	/// Scenes left to play in smoke-test mode, in order.
	std::vector<std::string> m_smokeScenes;
	/// Index of the scene being played in smoke-test mode.
	size_t m_smokeIndex = 0;
	/// Frames played on the current smoke-test scene.
	uint32_t m_smokeFrame = 0;
	/// Scenes that failed to load in smoke-test mode.
	uint32_t m_smokeFailures = 0;
};
}// namespace owl::nest::runner
