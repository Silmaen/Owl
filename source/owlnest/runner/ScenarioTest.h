/**
 * @file ScenarioTest.h
 * @author Silmaen
 * @date 08/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "UndoManager.h"
#include "commands/CommandRegistry.h"
#include "session/HeldInput.h"
#include "session/PluginHost.h"

#include <core/expected.h>
#include <input/Gamepad.h>
#include <input/Touch.h>
#include <owl.h>
#include <scene/Replay.h>
#include <scene/Scene.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

/**
 * @brief
 *  Runner modes and tools.
 */
namespace owl::nest::runner {

/**
 * @brief
 *  One comparison of an expectation: `equals`, `greater` or `less` on a number, or `equals` on a text or a boolean.
 */
struct ScenarioCheck {
	/// Comparison operator.
	enum struct Op : uint8_t {
		Equals,///< Equal (numbers within `tolerance`).
		Greater,///< Strictly greater.
		Less///< Strictly less.
	};
	/// What is compared: `translation.x`, `rotation.z`, `scale.y`, `exists`, or the game-state value.
	std::string field;
	/// The operator.
	Op op{Op::Equals};
	/// Expected number (numbers and booleans).
	double number{0.0};
	/// Expected text, when the expected value is not a number.
	std::optional<std::string> text;
	/// Tolerance of a numeric `equals`.
	double tolerance{1e-4};
};

/// Gamepad state injected by an `input` step (`gamepad:`).
using ScenarioGamepad = session::HeldGamepad;

/// Raw joystick state injected by an `input` step (`joystick:`).
using ScenarioJoystick = session::HeldJoystick;

/// One finger held by an `input` step (`touches:`).
using ScenarioTouch = session::HeldTouch;

/// One action held by an `actions` step.
using ScenarioActionHold = session::ActionHold;

/**
 * @brief
 *  One step of a scenario: play frames (holding inputs), check the world, or edit it through an editor command.
 */
struct ScenarioStep {
	/// Frames to play; 0 for an expectation.
	uint32_t frames{0};
	/// Keys held while the frames play.
	std::vector<uint16_t> keys;
	/// Mouse buttons held while the frames play.
	std::vector<uint8_t> mouseButtons;
	/// Mouse position while the frames play, if set.
	std::optional<math::vec2> mousePos;
	/// Actions held while the frames play (`actions:`); already turned into the inputs above.
	std::vector<ScenarioActionHold> actions;
	/// Gamepad held while the frames play, if set.
	std::optional<ScenarioGamepad> gamepad;
	/// Raw joystick held while the frames play, if set.
	std::optional<ScenarioJoystick> joystick;
	/// Fingers held while the frames play (`touches:`, the slot is the index in the list).
	std::vector<ScenarioTouch> touches;
	/// Characters typed on the first frame of the step (`text:`), in UTF-8.
	std::string text;
	/// Mouse wheel offset (x horizontal, y vertical) of every frame of the step (`wheel:`), zero for none.
	math::vec2 wheel{0.f, 0.f};
	/// Picture of the current frame written by the step (`capture:`), absolute; empty for none.
	std::filesystem::path capture;
	/// Entity checked, by tag; empty with `player`, `gameState` or `setting`.
	std::string entity;
	/// Check the primary player instead of a named entity.
	bool player{false};
	/// Game-state key checked, empty for an entity check.
	std::string gameState;
	/// Settings key checked (the `SettingsManager` of the scene's engine context), empty for an entity check.
	std::string setting;
	/// State of the replay checked (`replay:`): `synced` (no divergence so far) or `finished` (every frame, in sync).
	std::string replay;
	/// World hash expected (`world_hash:`).
	std::optional<uint64_t> worldHash;
	/// Asset whose source is checked (`asset:`, a path relative to the asset root), empty otherwise.
	std::string asset;
	/// Expected source of `asset` (`provider:`): the id of the extension pack serving it, or `game`.
	std::string provider;
	/// Layer of the renderer stack checked (`render_layer:`, an instance name), empty otherwise.
	std::string renderLayer;
	/// Whether `renderLayer` is expected in the stack (`exists:`, true by default).
	bool renderLayerExists{true};
	/// Name of the layer expected right before `renderLayer` (`after:`), empty for no check.
	std::string renderLayerAfter;
	/// Comparisons of an expectation.
	std::vector<ScenarioCheck> checks;
	/// Editor command run by the step (`command:`), empty otherwise.
	std::string command;
	/// Arguments of the command.
	commands::CommandArgs args;
	/// True when no built-in command has this name: a command of an Owl Nest plugin, found when the step runs.
	bool pluginCommand{false};
	/// Arguments of a plugin command, as text until its declaration is known.
	std::vector<std::pair<std::string, std::string>> pluginArgs;
	/// Macro file replayed by the step (`macro:`, relative to the scenario file), empty otherwise.
	std::filesystem::path macro;
	/// Commands undone by the step (`undo: N`).
	uint32_t undo{0};
	/// Commands redone by the step (`redo: N`).
	uint32_t redo{0};
	/// Line of the step in the file, for the messages.
	int line{0};
};

/**
 * @brief
 *  Scripted headless run: a scene, then steps that play frames with injected inputs and check the world.
 * The `.owltest` YAML format is described in `doc/pages/editor.md` (Scripted headless runs).
 */
class ScenarioTest final {
public:
	/**
	 * @brief
	 *  Read a scenario file.
	 * @param[in] iFile The `.owltest` file.
	 * @param[in] iCallerDir Folder the relative pictures of the `capture` steps are written from; empty for the
	 *  current one.
	 * @return The scenario, or the reason it cannot be read.
	 */
	[[nodiscard]] static auto load(const std::filesystem::path& iFile, const std::filesystem::path& iCallerDir = {})
			-> expected<ScenarioTest, std::string>;

	/**
	 * @brief
	 *  Read the renderer a scenario plays on from the command line (`--backend vulkan|opengl|null`).
	 * @param[in] iArgc Number of arguments.
	 * @param[in] iArgv The arguments.
	 * @return The render API, the Null one without the option, or the reason it cannot be read.
	 */
	[[nodiscard]] static auto parseScenarioBackend(int iArgc, char** iArgv)
			-> expected<renderer::gpu::RenderAPI::Type, std::string>;

	/**
	 * @brief
	 *  Parse a key name (`input::names::parseKey`: `A`..`Z`, `D0`..`D9`, `Space`, `Enter`, `Escape`, `Left`, `F1`...)
	 *  or a numeric key code.
	 * @param[in] iName The name.
	 * @return The key code, or nothing for an unknown name.
	 */
	[[nodiscard]] static auto parseKey(const std::string& iName) -> std::optional<uint16_t>;

	/**
	 * @brief
	 *  Get the scene to load.
	 * @return The scene file (absolute).
	 */
	[[nodiscard]] auto getScene() const -> const std::filesystem::path& { return m_scene; }

	/**
	 * @brief
	 *  Get the project the scene belongs to: the `project` key of the file, else the folder above the scene that holds an
	 *  `owl_project.yml`.
	 * @return The project directory, empty when none was found.
	 */
	[[nodiscard]] auto getProject() const -> const std::filesystem::path& { return m_project; }

	/**
	 * @brief
	 *  Get the extra asset folders of the scenario (`assets` key), searched besides the project, for test fixtures.
	 * @return The folders (absolute).
	 */
	[[nodiscard]] auto getAssets() const -> const std::vector<std::filesystem::path>& { return m_assets; }

	/**
	 * @brief
	 *  Get the extension packs mounted as mods (`mods` key): `.owlmod` files, pack folders or folders of packs.
	 * @return The paths (absolute).
	 */
	[[nodiscard]] auto getMods() const -> const std::vector<std::filesystem::path>& { return m_mods; }

	/**
	 * @brief
	 *  Get the fixed time step.
	 * @return The time step of every frame.
	 */
	[[nodiscard]] auto getTimeStep() const -> const core::Timestep& { return m_step; }

	/**
	 * @brief
	 *  Session the scene replays (`replay:`, relative to the scenario file).
	 * @return The replay, null when the scenario has none.
	 */
	[[nodiscard]] auto getReplay() const -> const shared<const scene::Replay>& { return mp_replay; }

	/**
	 * @brief
	 *  Get the steps.
	 * @return The steps, in order.
	 */
	[[nodiscard]] auto getSteps() const -> const std::vector<ScenarioStep>& { return m_steps; }

	/// Writes the picture of the current frame to a file: the failure message, empty on success.
	using CaptureSink = std::function<std::string(const std::filesystem::path&)>;

	/**
	 * @brief
	 *  Advance before a frame: run the expectations, the commands and the captures due now on the state left by the
	 *  previous frames, then set the inputs of the frame to play.
	 * @param[in] iScene The running scene, changed by the `command`, `undo` and `redo` steps.
	 * @param[in] iCapture Writes the pictures of the `capture` steps; a capture step fails without it.
	 * @return True when the scenario is over (no frame left to play).
	 */
	auto beginFrame(const shared<scene::Scene>& iScene, const CaptureSink& iCapture = {}) -> bool;

	/**
	 * @brief
	 *  Load the Owl Nest plugins of the mounted extension packs: their commands serve the `command` steps.
	 */
	void loadPlugins();

	/**
	 * @brief
	 *  Check one expectation step against a scene.
	 * @param[in] iStep The expectation.
	 * @param[in] iScene The scene.
	 * @return An empty string when it holds, the failure message otherwise.
	 */
	[[nodiscard]] static auto check(const ScenarioStep& iStep, const scene::Scene& iScene) -> std::string;

private:
	/**
	 * @brief
	 *  Run a step that plays no frame: an expectation, a command, a macro, an undo, a redo or a capture.
	 * @param[in] iStep The step.
	 * @param[in] iScene The running scene.
	 * @param[in] iCapture Writes the picture of a `capture` step.
	 * @return The failure message, empty on success.
	 */
	[[nodiscard]] auto runStep(const ScenarioStep& iStep, const shared<scene::Scene>& iScene,
							   const CaptureSink& iCapture) -> std::string;

public:
	/**
	 * @brief
	 *  Get the number of expectations that failed so far.
	 * @return The failure count.
	 */
	[[nodiscard]] auto getFailureCount() const -> uint32_t { return m_failures; }

	/**
	 * @brief
	 *  Get the number of expectations checked so far.
	 * @return The check count.
	 */
	[[nodiscard]] auto getCheckCount() const -> uint32_t { return m_checks; }

	/**
	 * @brief
	 *  Get the index of the current step.
	 * @return The index, the step count once the scenario is over.
	 */
	[[nodiscard]] auto getStepIndex() const -> size_t { return m_index; }

private:
	/// Scene to load.
	std::filesystem::path m_scene;
	/// Project of the scene.
	std::filesystem::path m_project;
	/// Extra asset folders.
	std::vector<std::filesystem::path> m_assets;
	/// Extension packs mounted as mods.
	std::vector<std::filesystem::path> m_mods;
	/// Fixed time step.
	core::Timestep m_step;
	/// Session the scene replays, null for none.
	shared<const scene::Replay> mp_replay;
	/// Steps, in order.
	std::vector<ScenarioStep> m_steps;
	/// Index of the current step.
	size_t m_index{0};
	/// Frames left in the current play step.
	uint32_t m_framesLeft{0};
	/// Where each finger of the last play step went down: a finger held over consecutive steps keeps it, so it drags.
	std::array<std::optional<math::vec2>, input::g_TouchCount> m_touchOrigins{};
	/// Expectations checked.
	uint32_t m_checks{0};
	/// Expectations failed.
	uint32_t m_failures{0};
	/// Editor commands the `command` steps run (the same registry as Owl Nest).
	commands::CommandRegistry m_commands;
	/// Undo history of the commands run.
	uniq<SceneUndoManager> m_undo = mkUniq<SceneUndoManager>();
	/// Owl Nest plugins of the mounted packs, adding their commands to `m_commands` (null until `loadPlugins`).
	uniq<session::PluginHost> mp_plugins;
};

}// namespace owl::nest::runner
