/**
 * @file EngineContext.h
 * @author Silmaen
 * @date 08/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "data/localisation/Localisation.h"
#include "input/ActionMap.h"
#include "input/BindingCapture.h"
#include "network/Match.h"
#include "scene/Autosave.h"
#include "scene/SimulationClock.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>

namespace owl::data::dialogue {
class DialogueLibrary;
}// namespace owl::data::dialogue

namespace owl::data::sequence {
class SequenceLibrary;
}// namespace owl::data::sequence

namespace owl::data::table {
class DataTableLibrary;
}// namespace owl::data::table

namespace owl::input {
class Input;
}// namespace owl::input

namespace owl::sound {
class SoundSystem;
}// namespace owl::sound

namespace owl::platform {
class Storefront;
}// namespace owl::platform

namespace owl::network {
class GameSession;
}// namespace owl::network

namespace owl::renderer {
class MaterialLibrary;
class Renderer;
class MeshCache;
class VoxelMeshCache;
}// namespace owl::renderer

namespace owl::scene::ai {
class BehaviourTreeLibrary;
}// namespace owl::scene::ai

namespace owl::scene {
class NetworkHook;
class HudLibrary;
class HudThemeLibrary;
class ScreenTransition;
class ScenePreload;
class SettingsManager;
}// namespace owl::scene

namespace owl::app {

/**
 * @brief
 *  Engine state shared by the scenes of one application, owned by `Application` instead of static storage.
 *
 * Holds the screen transition, the game settings, the project's simulation tick rate, its action map and default HUD,
 * the HUD library, the data tables, the static mesh cache and the voxel mesh cache. The
 * application creates it and releases it before shutting the renderer down; every new scene points at the
 * application's one (`Scene::getEngineContext`). A test that needs one creates its own and gives it to its scenes
 * (`Scene::setEngineContext`), so nothing leaks from a test to the next.
 */
class OWL_API EngineContext final {
public:
	/**
	 * @brief
	 *  Create the context with a fresh state.
	 */
	EngineContext();

	/**
	 * @brief
	 *  Destroy the context (its static and voxel meshes are GPU resources: destroy it while the renderer runs).
	 */
	~EngineContext();

	EngineContext(const EngineContext&) = delete;

	EngineContext(EngineContext&&) = delete;

	auto operator=(const EngineContext&) -> EngineContext& = delete;

	auto operator=(EngineContext&&) -> EngineContext& = delete;

	/**
	 * @brief
	 *  Full-screen transition overlay and level-load orchestrator.
	 * @return The screen transition.
	 */
	[[nodiscard]] auto getScreenTransition() -> scene::ScreenTransition& { return *mp_screenTransition; }

	/**
	 * @brief
	 *  Level loaded ahead of its switch (`scene.preload`), taken by the next load of that level.
	 * @return The preload.
	 */
	[[nodiscard]] auto getScenePreload() -> scene::ScenePreload& { return *mp_scenePreload; }

	/**
	 * @brief
	 *  Game settings (defaults and user overrides).
	 * @return The settings.
	 */
	[[nodiscard]] auto getSettings() -> scene::SettingsManager& { return *mp_settings; }

	/**
	 * @brief
	 *  Static meshes of the `MeshRenderer` components, shared by the entities drawing the same file.
	 * @return The mesh cache.
	 */
	[[nodiscard]] auto getMeshCache() -> renderer::MeshCache& { return *mp_meshCache; }

	/**
	 * @brief
	 *  The `.owlmat` materials, shared by the entities using the same file.
	 * @return The material library.
	 */
	[[nodiscard]] auto getMaterialLibrary() -> renderer::MaterialLibrary& { return *mp_materialLibrary; }

	/**
	 * @brief
	 *  GPU meshes of the voxel worlds.
	 * @return The voxel mesh cache.
	 */
	[[nodiscard]] auto getVoxelMeshCache() -> renderer::VoxelMeshCache& { return *mp_voxelMeshCache; }

	/**
	 * @brief
	 *  The input of the application: its window's devices merged with the injected input (Null until the application
	 *  opens its window).
	 * @return The input.
	 */
	[[nodiscard]] auto getInput() -> input::Input& { return *mp_input; }

	/**
	 * @brief
	 *  The input of the application.
	 * @return The input.
	 */
	[[nodiscard]] auto getInput() const -> const input::Input& { return *mp_input; }

	/**
	 * @brief
	 *  The renderer of the application: its graphics device, every renderer and the loaded textures and shaders (Null
	 *  device until the application opens its graphics API).
	 * @return The renderer.
	 */
	[[nodiscard]] auto getRenderer() -> renderer::Renderer& { return *mp_renderer; }

	/**
	 * @brief
	 *  The renderer of the application.
	 * @return The renderer.
	 */
	[[nodiscard]] auto getRenderer() const -> const renderer::Renderer& { return *mp_renderer; }

	/**
	 * @brief
	 *  Replace the renderer (the application, once its graphics API is chosen).
	 * @param[in] iRenderer The new renderer; null gives a Null one back.
	 */
	void setRenderer(uniq<renderer::Renderer> iRenderer);

	/**
	 * @brief
	 *  The sound of the application: back-end, mixer and loaded sounds (Null until the application opens its back-end).
	 * @return The sound.
	 */
	[[nodiscard]] auto getSound() -> sound::SoundSystem& { return *mp_sound; }

	/**
	 * @brief
	 *  The sound of the application.
	 * @return The sound.
	 */
	[[nodiscard]] auto getSound() const -> const sound::SoundSystem& { return *mp_sound; }

	/**
	 * @brief
	 *  Replace the sound (the application, once its back-end is chosen).
	 * @param[in] iSound The new sound; null gives a Null sound back.
	 */
	void setSound(uniq<sound::SoundSystem> iSound);

	/**
	 * @brief
	 *  Replace the input (the application, once its window is open).
	 * @param[in] iInput The new input; null gives the Null input back.
	 */
	void setInput(uniq<input::Input> iInput);

	/**
	 * @brief
	 *  When the game saves itself (the project's `autosave:` block, changed by `save.set_autosave`).
	 * @return The autosave policy (off unless the project sets one).
	 */
	[[nodiscard]] auto getAutosaveSettings() const -> const scene::AutosaveSettings& { return m_autosave; }

	/**
	 * @brief
	 *  Set the autosave policy.
	 * @param[in] iSettings The policy.
	 */
	void setAutosaveSettings(const scene::AutosaveSettings& iSettings) { m_autosave = iSettings; }

	/**
	 * @brief
	 *  Fixed simulation tick of the game, given to every scene's clock at `Scene::onStartRuntime()`.
	 * @return The simulation settings (60 Hz unless the project sets another rate).
	 */
	[[nodiscard]] auto getSimulationSettings() const -> const scene::SimulationSettings& { return m_simulation; }

	/**
	 * @brief
	 *  Set the fixed simulation tick of the game (the project's `simulation:` block); scenes started from now on use it.
	 * @param[in] iSettings The settings, clamped into their accepted range.
	 */
	void setSimulationSettings(const scene::SimulationSettings& iSettings) { m_simulation = iSettings.clamped(); }

	/**
	 * @brief
	 *  Action map of the game, read by the scenes when they sample the input.
	 * @return The map: the built-in actions until a project map is set.
	 */
	[[nodiscard]] auto getActionMap() const -> const shared<const input::ActionMap>& { return m_actionMap; }

	/**
	 * @brief
	 *  Set the action map of the game (the project's `input_actions.yml`); scenes read it from their next sample.
	 * @param[in] iMap The project map, completed with the built-in actions it does not define.
	 */
	void setActionMap(const input::ActionMap& iMap) {
		m_baseActionMap = mkShared<const input::ActionMap>(iMap.withDefaults());
		m_actionMap = m_baseActionMap;
	}

	/**
	 * @brief
	 *  Keep the bindings the player changes in a file, and read the ones it already holds.
	 *
	 * The file replaces the game's map from now on; a missing or unreadable one (logged) leaves the map as it is.
	 * @param[in] iFile The player's bindings file (an `input_actions.yml`), empty to stop keeping them.
	 */
	void setUserBindingsFile(const std::filesystem::path& iFile);

	/**
	 * @brief
	 *  Wait for the next input of the player and bind it to an action.
	 * @param[in] iAction The action to rebind.
	 * @param[in] iBindingIndex Index of the binding to replace; the binding count adds one.
	 * @param[in] iBaseline Device state now: what is held is ignored until released.
	 * @return False (logged) for an unknown action or binding index.
	 */
	auto beginRebind(const std::string& iAction, std::size_t iBindingIndex, const input::InputState& iBaseline) -> bool;

	/**
	 * @brief
	 *  Stop waiting for an input.
	 */
	void cancelRebind() { m_rebindCapture.cancel(); }

	/**
	 * @brief
	 *  Whether an input is awaited to rebind an action.
	 * @return True between `beginRebind` and the captured input or `cancelRebind`.
	 */
	[[nodiscard]] auto isRebinding() const -> bool { return m_rebindCapture.isArmed(); }

	/**
	 * @brief
	 *  Look at the devices of a frame for the awaited input; Escape cancels.
	 *
	 * The new map is saved in the player's bindings file when there is one.
	 * @param[in] iState Device state of the frame.
	 * @return True when an input was captured and the map changed.
	 */
	auto updateRebind(const input::InputState& iState) -> bool;

	/**
	 * @brief
	 *  Give back the bindings of the game's own map and forget the player's file.
	 */
	void resetBindings();

	/**
	 * @brief
	 *  Read the `input_actions.yml` of a project folder and make it the action map of the game.
	 *
	 * A project without the file, or with an unreadable one (logged), plays with the built-in actions.
	 * @param[in] iProjectDirectory The project folder; empty for none.
	 * @return True if the project's own map was loaded.
	 */
	auto loadActionMap(const std::filesystem::path& iProjectDirectory) -> bool;

	/**
	 * @brief
	 *  Make the action map of the game from the text of an `input_actions.yml` (a packed game).
	 * @param[in] iText The YAML text.
	 * @return True if the text was a valid map; the built-in actions are used otherwise.
	 */
	auto loadActionMapFromText(std::string_view iText) -> bool;

	/**
	 * @brief
	 *  The `.owlhud` files loaded so far, shared by the scenes and kept across scene transitions.
	 * @return The HUD library.
	 */
	[[nodiscard]] auto getHudLibrary() -> scene::HudLibrary& { return *mp_hudLibrary; }

	/**
	 * @brief
	 *  The `.owltable` data tables read so far, shared by the scenes and kept across scene transitions.
	 * @return The data table library.
	 */
	[[nodiscard]] auto getDataTables() -> data::table::DataTableLibrary& { return *mp_dataTables; }

	/**
	 * @brief
	 *  The `.owldlg` dialogues read so far and the conversations the scripts play, kept across scene transitions.
	 * @return The dialogue library.
	 */
	[[nodiscard]] auto getDialogues() -> data::dialogue::DialogueLibrary& { return *mp_dialogues; }

	/**
	 * @brief
	 *  The `.owlseq` sequences read so far, shared by the sequence players of every scene.
	 * @return The sequence library.
	 */
	[[nodiscard]] auto getSequences() -> data::sequence::SequenceLibrary& { return *mp_sequences; }

	/**
	 * @brief
	 *  The `.owlbt` behaviour trees read so far, shared by the agents of every scene.
	 * @return The behaviour tree library.
	 */
	[[nodiscard]] auto getBehaviourTrees() -> scene::ai::BehaviourTreeLibrary& { return *mp_behaviourTrees; }

	/**
	 * @brief
	 *  HUD asset of the scenes that name none (the project's `DefaultHud`).
	 * @return The asset path, empty for no default HUD.
	 */
	[[nodiscard]] auto getDefaultHud() const -> const std::string& { return m_defaultHud; }

	/**
	 * @brief
	 *  Set the HUD asset of the scenes that name none.
	 * @param[in] iPath The asset path, empty for none.
	 */
	void setDefaultHud(const std::string& iPath) { m_defaultHud = iPath; }

	/**
	 * @brief
	 *  HUD theme of the scenes and HUDs that name none (the project's `DefaultHudTheme`).
	 * @return The asset path, empty for no default theme.
	 */
	[[nodiscard]] auto getDefaultHudTheme() const -> const std::string& { return m_defaultHudTheme; }

	/**
	 * @brief
	 *  Set the HUD theme of the scenes and HUDs that name none.
	 * @param[in] iPath The asset path, empty for none.
	 */
	void setDefaultHudTheme(const std::string& iPath) { m_defaultHudTheme = iPath; }

	/**
	 * @brief
	 *  Scene of the mod screen opened by `mods.open_screen`: the project's `ModScreen`, else the screen of the engine.
	 * @return The asset path.
	 */
	[[nodiscard]] auto getModScreen() const -> const std::string& {
		return m_modScreen.empty() ? defaultModScreen() : m_modScreen;
	}

	/**
	 * @brief
	 *  Set the scene of the mod screen.
	 * @param[in] iPath The asset path, empty for the screen of the engine.
	 */
	void setModScreen(const std::string& iPath) { m_modScreen = iPath; }

	/**
	 * @brief
	 *  Scene of the mod screen of the engine, shipped in its assets.
	 * @return The asset path (`mods/mod_manager.owl`).
	 */
	[[nodiscard]] static auto defaultModScreen() -> const std::string&;

	/**
	 * @brief
	 *  Level the mod screen goes back to (`mods.open_screen`).
	 * @return The asset path, empty when the screen was not opened by `mods.open_screen`.
	 */
	[[nodiscard]] auto getModReturnLevel() const -> const std::string& { return m_modReturnLevel; }

	/**
	 * @brief
	 *  Set the level the mod screen goes back to.
	 * @param[in] iPath The asset path.
	 */
	void setModReturnLevel(const std::string& iPath) { m_modReturnLevel = iPath; }

	/**
	 * @brief
	 *  The `.owlhudtheme` files read so far, shared by the scenes and HUDs.
	 * @return The theme library.
	 */
	[[nodiscard]] auto getHudThemeLibrary() -> scene::HudThemeLibrary& { return *mp_hudThemeLibrary; }

	/**
	 * @brief
	 *  Localisation of the game: its languages and string tables.
	 * @return The localisation, empty when the project has none.
	 */
	[[nodiscard]] auto getLocalisation() const -> const data::localisation::Localisation& { return m_localisation; }

	/**
	 * @brief
	 *  Replace the localisation; the current language is resolved again against it.
	 * @param[in] iLocalisation The localisation.
	 */
	void setLocalisation(data::localisation::Localisation iLocalisation);

	/**
	 * @brief
	 *  Read the project's `localisation.yml`, from the project folder, else from the open pack.
	 * @param[in] iProjectDirectory Project root, empty to read the pack only.
	 * @return False when no localisation was found (the localisation is then empty).
	 */
	auto loadLocalisation(const std::filesystem::path& iProjectDirectory) -> bool;

	/**
	 * @brief
	 *  Language the texts are shown in.
	 * @return Its code, empty when the game has no language.
	 */
	[[nodiscard]] auto getLanguage() const -> const std::string& { return m_language; }

	/**
	 * @brief
	 *  Choose the language of the texts; an unknown one falls back (`Localisation::resolveLanguage`).
	 * @param[in] iCode The language code.
	 */
	void setLanguage(std::string_view iCode);

	/**
	 * @brief
	 *  Text of a key in the current language (`Localisation::translate`).
	 * @param[in] iKey The key.
	 * @return The text, or the key when it has none: a view valid until the localisation or `iKey` changes.
	 */
	[[nodiscard]] auto translate(std::string_view iKey) const -> std::string_view;

	/**
	 * @brief
	 *  Font of the HUD texts in the current language.
	 * @return Its asset path, empty when the language keeps the font of each text.
	 */
	[[nodiscard]] auto getLanguageFont() const -> const std::string&;

	/**
	 * @brief
	 *  Counter increased by every change of the localisation or the language, so that a text shown knows to update.
	 * @return The counter.
	 */
	[[nodiscard]] auto getLocalisationGeneration() const -> uint64_t { return m_localisationGeneration; }

	/**
	 * @brief
	 *  The network session of the game, created on first use with the game's name and rules; it goes on across the
	 *  levels.
	 * @return The session.
	 */
	[[nodiscard]] auto getNetworkSession() -> network::GameSession&;

	/**
	 * @brief
	 *  Whether the game has a network session.
	 * @return True once `getNetworkSession()` created one, until `resetNetworkSession()`.
	 */
	[[nodiscard]] auto hasNetworkSession() const -> bool { return mp_networkSession != nullptr; }

	/**
	 * @brief
	 *  The network session as the scenes see it (`Scene::onStartRuntime`).
	 * @return The session, nullptr when the game has none.
	 */
	[[nodiscard]] auto getNetworkHook() const -> shared<scene::NetworkHook>;

	/**
	 * @brief
	 *  Leave the network session and forget it (the editor's Play stops, the runner quits).
	 */
	void resetNetworkSession();

	/**
	 * @brief
	 *  Rules of the game's matches, from the project; the next session takes them.
	 * @param[in] iRules The rules.
	 */
	void setNetworkRules(const network::MatchRules& iRules) { m_networkRules = iRules.clamped(); }

	/**
	 * @brief
	 *  Rules of the game's matches.
	 * @return The rules.
	 */
	[[nodiscard]] auto getNetworkRules() const -> const network::MatchRules& { return m_networkRules; }

	/**
	 * @brief
	 *  Name and version a network session presents: a server refuses the clients of another game or version.
	 * @param[in] iGameId Name of the game (the project name).
	 * @param[in] iVersion Version of the game's messages.
	 */
	void setNetworkGame(const std::string& iGameId, uint32_t iVersion);

	/**
	 * @brief
	 *  Name a network session presents.
	 * @return The game name.
	 */
	[[nodiscard]] auto getNetworkGameId() const -> const std::string& { return m_networkGameId; }

	/**
	 * @brief
	 *  Game store the game runs under: achievements, statistics, cloud files, presence, overlay.
	 * @return The storefront installed by the game, a default one that does nothing otherwise; never null.
	 */
	[[nodiscard]] auto getStorefront() -> platform::Storefront& { return *mp_storefront; }

	/**
	 * @brief
	 *  Install the storefront of the game (its executable derives `platform::Storefront` over its store SDK).
	 * @param[in] iStorefront The storefront; none restores the default one that does nothing.
	 */
	void setStorefront(uniq<platform::Storefront> iStorefront);

private:
	/// Game store of the game, a default one that does nothing unless the game installs its own.
	uniq<platform::Storefront> mp_storefront;
	/// Renderer of the application (declared first: its device outlives every GPU resource of the context).
	uniq<renderer::Renderer> mp_renderer;
	/// Screen transition state.
	uniq<scene::ScreenTransition> mp_screenTransition;
	/// Game settings.
	uniq<scene::SettingsManager> mp_settings;
	/// Static mesh cache.
	uniq<renderer::MeshCache> mp_meshCache;
	/// Material library.
	uniq<renderer::MaterialLibrary> mp_materialLibrary;
	/// Voxel mesh cache.
	uniq<renderer::VoxelMeshCache> mp_voxelMeshCache;
	/// Input of the application.
	uniq<input::Input> mp_input;
	/// Sound of the application.
	uniq<sound::SoundSystem> mp_sound;
	/// Fixed simulation tick of the game.
	scene::SimulationSettings m_simulation;
	/// Autosave policy of the game.
	scene::AutosaveSettings m_autosave;
	/// Action map of the game.
	shared<const input::ActionMap> m_actionMap = input::ActionMap::getDefault();
	/// Map of the game, before the player's changes.
	shared<const input::ActionMap> m_baseActionMap = input::ActionMap::getDefault();
	/// File keeping the player's bindings, empty for none.
	std::filesystem::path m_userBindingsFile;
	/// Wait for the input of a rebinding.
	input::BindingCapture m_rebindCapture;
	/// Action being rebound.
	std::string m_rebindAction;
	/// Binding of that action being replaced.
	std::size_t m_rebindIndex{0};
	/// HUD asset of the scenes that name none.
	std::string m_defaultHud;
	/// HUD theme of the scenes and HUDs that name none.
	std::string m_defaultHudTheme;
	/// Scene of the mod screen of the game; empty for the screen of the engine.
	std::string m_modScreen;
	/// Level the mod screen goes back to.
	std::string m_modReturnLevel;
	/// Loaded HUD themes.
	uniq<scene::HudThemeLibrary> mp_hudThemeLibrary;
	/// Languages and string tables of the game.
	data::localisation::Localisation m_localisation;
	/// Code of the current language.
	std::string m_language;
	/// Strings of the localisation by key.
	std::unordered_map<std::string_view, const data::localisation::LocalisedString*> m_stringIndex;
	/// Language asked for, kept to resolve it again when the localisation changes.
	std::string m_requestedLanguage;
	/// Counter of the localisation changes.
	uint64_t m_localisationGeneration{0};
	/// Data tables read by the scripts.
	uniq<data::table::DataTableLibrary> mp_dataTables;
	/// Dialogues and conversations of the scripts.
	uniq<data::dialogue::DialogueLibrary> mp_dialogues;
	/// Cutscene sequences of the players.
	uniq<data::sequence::SequenceLibrary> mp_sequences;
	/// Behaviour trees of the agents.
	uniq<scene::ai::BehaviourTreeLibrary> mp_behaviourTrees;
	/// Loaded HUD scenes (declared last: they hold GPU resources and are destroyed first).
	uniq<scene::HudLibrary> mp_hudLibrary;
	/// Network session of the game, none until a script or the editor needs one.
	shared<network::GameSession> mp_networkSession;
	/// Rules of the game's matches.
	network::MatchRules m_networkRules;
	/// Name of the game for the network sessions.
	std::string m_networkGameId{"owl.game"};
	/// Version of the game's network messages.
	uint32_t m_networkGameVersion{1};
	/// Level loaded ahead of its switch (declared last: its scene holds GPU resources and is destroyed first).
	uniq<scene::ScenePreload> mp_scenePreload;
};

}// namespace owl::app
