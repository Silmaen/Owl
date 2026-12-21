/**
 * @file SceneSettingsCommands.h
 * @author Silmaen
 * @date 06/05/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "../UndoCommand.h"

#include <core/UUID.h>
#include <math/vectors.h>
#include <sound/Mixer.h>

#include <core/YamlEmitter.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace owl::nest::commands {

/**
 * @brief
 *  Undoable edit of a scene's `EnabledRenderers` block (per-scene
 * renderer-stack overrides).
 *
 * Snapshots the entire `EnabledRenderersConfig` as YAML strings (before / after)
 * because the config is small (≤ a handful of layers) and the round-trip is
 * exact. `undo` and `redo` re-parse the matching snapshot via
 * `EnabledRenderersConfig::fromYaml` and assign it onto the scene.
 *
 * Supports merging: when the user is rapidly tweaking a slider in the override
 * editor, consecutive commands within the `UndoManager` 1s window collapse into
 * a single history entry — the per-scene-settings analogue of the
 * `ModifyEntityCommand` coalescing used by the inspector.
 */
class ModifyEnabledRenderersCommand final : public SceneUndoCommand {
public:
	ModifyEnabledRenderersCommand(const ModifyEnabledRenderersCommand&) = delete;
	ModifyEnabledRenderersCommand(ModifyEnabledRenderersCommand&&) = default;
	auto operator=(const ModifyEnabledRenderersCommand&) -> ModifyEnabledRenderersCommand& = delete;
	auto operator=(ModifyEnabledRenderersCommand&&) -> ModifyEnabledRenderersCommand& = default;

	/**
	 * @brief
	 *  Construct from before/after YAML snapshots.
	 * @param[in] iBeforeYaml YAML serialisation of the config prior to the edit.
	 * @param[in] iAfterYaml YAML serialisation of the config after the edit.
	 */
	ModifyEnabledRenderersCommand(std::string iBeforeYaml, std::string iAfterYaml);

	~ModifyEnabledRenderersCommand() override;

	/**
	 * @brief
	 *  Undo.
	 * @param[in,out] ioScene The target scene the action is applied to.
	 */
	void undo(scene::Scene& ioScene) override;
	/**
	 * @brief
	 *  Redo.
	 * @param[in,out] ioScene The target scene the action is applied to.
	 */
	void redo(scene::Scene& ioScene) override;
	/**
	 * @brief
	 *  Description.
	 * @return Human-readable description for menus and tooltips.
	 */
	[[nodiscard]] auto description() const -> std::string override;
	/**
	 * @brief
	 * 	Coalesce two consecutive same-target moves into one undo step.
	 * @param[in] iOther The previously pushed command, candidate for merging.
	 * @return True when the merge succeeded; false otherwise.
	 */
	[[nodiscard]] auto mergeWith(const SceneUndoCommand& iOther) -> bool override;
	/**
	 * @brief
	 * 	Stable identifier of the command type for merge compatibility checks.
	 * @return The command type id.
	 */
	[[nodiscard]] auto typeId() const -> size_t override;

	/**
	 * @brief
	 *  Read-only access to the "before" snapshot (used by tests).
	 * @return The const std string.
	 */
	[[nodiscard]] auto beforeYaml() const -> const std::string& { return m_beforeYaml; }
	/**
	 * @brief
	 *  Read-only access to the "after" snapshot (used by tests).
	 * @return The const std string.
	 */
	[[nodiscard]] auto afterYaml() const -> const std::string& { return m_afterYaml; }

private:
	/**
	 * @brief
	 *  Apply a YAML snapshot onto the scene's `EnabledRenderersConfig`.
	 */
	static void apply(scene::Scene& ioScene, const std::string& iYaml);

	/// YAML snapshot of `EnabledRenderersConfig` before the edit.
	std::string m_beforeYaml;
	/// YAML snapshot of `EnabledRenderersConfig` after the edit.
	std::string m_afterYaml;
};

/**
 * @brief
 *  Undoable edit of a scene's `PhysicsSettings` (sub-steps, solver threads, interpolation).
 *
 * Holds the settings before and after the edit; successive edits within the `UndoManager` merge
 * window collapse into one history entry.
 */
class ModifyPhysicsSettingsCommand final : public SceneUndoCommand {
public:
	ModifyPhysicsSettingsCommand(const ModifyPhysicsSettingsCommand&) = delete;

	ModifyPhysicsSettingsCommand(ModifyPhysicsSettingsCommand&&) = default;

	auto operator=(const ModifyPhysicsSettingsCommand&) -> ModifyPhysicsSettingsCommand& = delete;

	auto operator=(ModifyPhysicsSettingsCommand&&) -> ModifyPhysicsSettingsCommand& = default;

	/**
	 * @brief
	 *  Construct from the settings before and after the edit.
	 * @param[in] iBefore Settings prior to the edit.
	 * @param[in] iAfter Settings after the edit.
	 */
	ModifyPhysicsSettingsCommand(const scene::PhysicsSettings& iBefore, const scene::PhysicsSettings& iAfter);

	~ModifyPhysicsSettingsCommand() override;

	/**
	 * @brief
	 *  Restore the settings prior to the edit.
	 * @param[in,out] ioScene The target scene.
	 */
	void undo(scene::Scene& ioScene) override;

	/**
	 * @brief
	 *  Apply the edited settings again.
	 * @param[in,out] ioScene The target scene.
	 */
	void redo(scene::Scene& ioScene) override;

	/**
	 * @brief
	 *  Description.
	 * @return Human-readable description for menus and tooltips.
	 */
	[[nodiscard]] auto description() const -> std::string override;

	/**
	 * @brief
	 *  Coalesce two consecutive physics-settings edits into one undo step.
	 * @param[in] iOther The previously pushed command, candidate for merging.
	 * @return True when the merge succeeded; false otherwise.
	 */
	[[nodiscard]] auto mergeWith(const SceneUndoCommand& iOther) -> bool override;

	/**
	 * @brief
	 *  Stable identifier of the command type for merge compatibility checks.
	 * @return The command type id.
	 */
	[[nodiscard]] auto typeId() const -> size_t override;

private:
	/// Settings before the edit.
	scene::PhysicsSettings m_before;
	/// Settings after the edit.
	scene::PhysicsSettings m_after;
};

/**
 * @brief
 *  Undoable change of the active reference frame of a scene (`Scene::setActiveFrame`): the world origin and the
 *  placement of the entities with a world position follow it.
 */
class SetActiveFrameCommand final : public SceneUndoCommand {
public:
	SetActiveFrameCommand(const SetActiveFrameCommand&) = delete;

	SetActiveFrameCommand(SetActiveFrameCommand&&) = default;

	auto operator=(const SetActiveFrameCommand&) -> SetActiveFrameCommand& = delete;

	auto operator=(SetActiveFrameCommand&&) -> SetActiveFrameCommand& = default;

	/**
	 * @brief
	 *  Construct from the frames and the world origins before and after.
	 * @param[in] iBefore Active frame before the change.
	 * @param[in] iBeforeOrigin World origin before the change, in the frame before.
	 * @param[in] iAfter Active frame after the change.
	 * @param[in] iAfterOrigin World origin after the change, in the frame after.
	 */
	SetActiveFrameCommand(core::UUID iBefore, const math::vec3d& iBeforeOrigin, core::UUID iAfter,
						  const math::vec3d& iAfterOrigin);

	~SetActiveFrameCommand() override;

	/**
	 * @brief
	 *  Go back to the frame and the origin before.
	 * @param[in,out] ioScene The target scene.
	 */
	void undo(scene::Scene& ioScene) override;

	/**
	 * @brief
	 *  Switch to the new frame again.
	 * @param[in,out] ioScene The target scene.
	 */
	void redo(scene::Scene& ioScene) override;

	/**
	 * @brief
	 *  Description.
	 * @return Human-readable description for menus and tooltips.
	 */
	[[nodiscard]] auto description() const -> std::string override;

	/**
	 * @brief
	 *  Stable identifier of the command type for merge compatibility checks.
	 * @return The command type id.
	 */
	[[nodiscard]] auto typeId() const -> size_t override;

private:
	/// Active frame before.
	core::UUID m_before;
	/// World origin before.
	math::vec3d m_beforeOrigin;
	/// Active frame after.
	core::UUID m_after;
	/// World origin after.
	math::vec3d m_afterOrigin;
};

/**
 * @brief
 *  Undoable edit of a scene's mix (`sound::MixSettings`): volume, mute and solo of the buses, Doppler factor.
 *
 * Applying it also hands the mix to the live mixer, so the editor previews and plays with it. Successive edits within
 * the `UndoManager` merge window collapse into one history entry when they touch the same buses (and the Doppler
 * factor alike): dragging a fader is one entry, two faders are two.
 */
class SetMixCommand final : public SceneUndoCommand {
public:
	SetMixCommand(const SetMixCommand&) = delete;

	SetMixCommand(SetMixCommand&&) = default;

	auto operator=(const SetMixCommand&) -> SetMixCommand& = delete;

	auto operator=(SetMixCommand&&) -> SetMixCommand& = default;

	/**
	 * @brief
	 *  Create the command.
	 * @param[in] iBefore The mix before the edit.
	 * @param[in] iAfter The mix after the edit.
	 */
	SetMixCommand(const sound::MixSettings& iBefore, const sound::MixSettings& iAfter);

	~SetMixCommand() override;

	/**
	 * @brief
	 *  Restore the mix before the edit.
	 * @param[in,out] ioScene The scene.
	 */
	void undo(scene::Scene& ioScene) override;

	/**
	 * @brief
	 *  Apply the mix after the edit.
	 * @param[in,out] ioScene The scene.
	 */
	void redo(scene::Scene& ioScene) override;

	/**
	 * @brief
	 *  Description of the history entry.
	 * @return The description.
	 */
	[[nodiscard]] auto description() const -> std::string override;

	/**
	 * @brief
	 *  Merge a following edit of the mix.
	 * @param[in] iOther The following command.
	 * @return True when merged.
	 */
	[[nodiscard]] auto mergeWith(const SceneUndoCommand& iOther) -> bool override;

	/**
	 * @brief
	 *  Type identifier, for merging.
	 * @return The identifier.
	 */
	[[nodiscard]] auto typeId() const -> size_t override;

private:
	/// Mix before the edit.
	sound::MixSettings m_before;
	/// Mix after the edit.
	sound::MixSettings m_after;
	/// What the edit touches: one bit per bus that differs, the bit after them for the Doppler factor.
	uint32_t m_touched{0};
};

/**
 * @brief
 *  Undoable edit of a scene's `WorldPartitionSettings`: the streaming radii and the cells (added, removed, moved,
 *  their scene changed), the whole settings before and after.
 */
class SetWorldPartitionCommand final : public SceneUndoCommand {
public:
	SetWorldPartitionCommand(const SetWorldPartitionCommand&) = delete;

	SetWorldPartitionCommand(SetWorldPartitionCommand&&) = default;

	auto operator=(const SetWorldPartitionCommand&) -> SetWorldPartitionCommand& = delete;

	auto operator=(SetWorldPartitionCommand&&) -> SetWorldPartitionCommand& = default;

	/**
	 * @brief
	 *  Construct from the settings before and after the edit.
	 * @param[in] iBefore Settings prior to the edit.
	 * @param[in] iAfter Settings after the edit.
	 * @param[in] iDescription What the edit does, for the history.
	 */
	SetWorldPartitionCommand(scene::WorldPartitionSettings iBefore, scene::WorldPartitionSettings iAfter,
							 std::string iDescription);

	~SetWorldPartitionCommand() override;

	/**
	 * @brief
	 *  Restore the settings prior to the edit.
	 * @param[in,out] ioScene The target scene.
	 */
	void undo(scene::Scene& ioScene) override;

	/**
	 * @brief
	 *  Apply the edited settings again.
	 * @param[in,out] ioScene The target scene.
	 */
	void redo(scene::Scene& ioScene) override;

	/**
	 * @brief
	 *  Description.
	 * @return Human-readable description for menus and tooltips.
	 */
	[[nodiscard]] auto description() const -> std::string override;

	/**
	 * @brief
	 *  Coalesce two consecutive edits of the radii into one undo step (cell edits never merge).
	 * @param[in] iOther The newer command.
	 * @return True when the merge succeeded.
	 */
	[[nodiscard]] auto mergeWith(const SceneUndoCommand& iOther) -> bool override;

	/**
	 * @brief
	 *  Stable identifier of the command type for merge compatibility checks.
	 * @return The command type id.
	 */
	[[nodiscard]] auto typeId() const -> size_t override;

private:
	/// Settings before the edit.
	scene::WorldPartitionSettings m_before;
	/// Settings after the edit.
	scene::WorldPartitionSettings m_after;
	/// What the edit does.
	std::string m_description;
};

/**
 * @brief
 *  Undoable edit of a scene's `FloatingOriginSettings` (enabled, shift radius).
 *
 * Successive edits within the `UndoManager` merge window collapse into one history entry.
 */
class SetFloatingOriginCommand final : public SceneUndoCommand {
public:
	SetFloatingOriginCommand(const SetFloatingOriginCommand&) = delete;

	SetFloatingOriginCommand(SetFloatingOriginCommand&&) = default;

	auto operator=(const SetFloatingOriginCommand&) -> SetFloatingOriginCommand& = delete;

	auto operator=(SetFloatingOriginCommand&&) -> SetFloatingOriginCommand& = default;

	/**
	 * @brief
	 *  Construct from the settings before and after the edit.
	 * @param[in] iBefore Settings prior to the edit.
	 * @param[in] iAfter Settings after the edit.
	 */
	SetFloatingOriginCommand(const scene::FloatingOriginSettings& iBefore, const scene::FloatingOriginSettings& iAfter);

	~SetFloatingOriginCommand() override;

	/**
	 * @brief
	 *  Restore the settings prior to the edit.
	 * @param[in,out] ioScene The target scene.
	 */
	void undo(scene::Scene& ioScene) override;

	/**
	 * @brief
	 *  Apply the edited settings again.
	 * @param[in,out] ioScene The target scene.
	 */
	void redo(scene::Scene& ioScene) override;

	/**
	 * @brief
	 *  Description.
	 * @return Human-readable description for menus and tooltips.
	 */
	[[nodiscard]] auto description() const -> std::string override;

	/**
	 * @brief
	 *  Coalesce two consecutive floating origin edits into one undo step.
	 * @param[in] iOther The newer command.
	 * @return True when the merge succeeded.
	 */
	[[nodiscard]] auto mergeWith(const SceneUndoCommand& iOther) -> bool override;

	/**
	 * @brief
	 *  Stable identifier of the command type for merge compatibility checks.
	 * @return The command type id.
	 */
	[[nodiscard]] auto typeId() const -> size_t override;

private:
	/// Settings before the edit.
	scene::FloatingOriginSettings m_before;
	/// Settings after the edit.
	scene::FloatingOriginSettings m_after;
};

/**
 * @brief
 *  Undoable move of the scene's world origin (`Scene::shiftWorldOrigin()`).
 *
 * Every root entity keeps its place in the world: the float transforms are written again around the new origin. Undo
 * moves the origin back and restores the translations of the roots without a `WorldPosition`, which a far move rounds,
 * so the commands recorded before it find the transforms exactly as they were made.
 */
class SetWorldOriginCommand final : public SceneUndoCommand {
public:
	SetWorldOriginCommand(const SetWorldOriginCommand&) = delete;

	SetWorldOriginCommand(SetWorldOriginCommand&&) = default;

	auto operator=(const SetWorldOriginCommand&) -> SetWorldOriginCommand& = delete;

	auto operator=(SetWorldOriginCommand&&) -> SetWorldOriginCommand& = default;

	/**
	 * @brief
	 *  Construct from the origin before and after the move.
	 * @param[in] iBefore Origin prior to the move.
	 * @param[in] iAfter Origin after the move.
	 */
	SetWorldOriginCommand(const math::vec3d& iBefore, const math::vec3d& iAfter);

	~SetWorldOriginCommand() override;

	/**
	 * @brief
	 *  Move the origin back.
	 * @param[in,out] ioScene The target scene.
	 */
	void undo(scene::Scene& ioScene) override;

	/**
	 * @brief
	 *  Move the origin again.
	 * @param[in,out] ioScene The target scene.
	 */
	void redo(scene::Scene& ioScene) override;

	/**
	 * @brief
	 *  Description.
	 * @return Human-readable description for menus and tooltips.
	 */
	[[nodiscard]] auto description() const -> std::string override;

private:
	/// Origin before the move.
	math::vec3d m_before;
	/// Origin after the move.
	math::vec3d m_after;
	/// Translations of the roots without a `WorldPosition` before the move, by entity UUID.
	std::vector<std::pair<core::UUID, math::vec3>> m_roots;
};

/**
 * @brief
 *  Undoable edit of the seed of a scene's random streams (`Simulation: seed:`).
 */
class SetRandomSeedCommand final : public SceneUndoCommand {
public:
	SetRandomSeedCommand(const SetRandomSeedCommand&) = delete;

	SetRandomSeedCommand(SetRandomSeedCommand&&) = default;

	auto operator=(const SetRandomSeedCommand&) -> SetRandomSeedCommand& = delete;

	auto operator=(SetRandomSeedCommand&&) -> SetRandomSeedCommand& = default;

	/**
	 * @brief
	 *  Construct from the seed before and after the edit.
	 * @param[in] iBefore Seed prior to the edit.
	 * @param[in] iAfter Seed after the edit.
	 */
	SetRandomSeedCommand(uint64_t iBefore, uint64_t iAfter);

	~SetRandomSeedCommand() override;

	/**
	 * @brief
	 *  Restore the previous seed.
	 * @param[in,out] ioScene The target scene.
	 */
	void undo(scene::Scene& ioScene) override;

	/**
	 * @brief
	 *  Apply the new seed.
	 * @param[in,out] ioScene The target scene.
	 */
	void redo(scene::Scene& ioScene) override;

	/**
	 * @brief
	 *  Description.
	 * @return Human-readable description for menus and tooltips.
	 */
	[[nodiscard]] auto description() const -> std::string override;

private:
	/// Seed before the edit.
	uint64_t m_before;
	/// Seed after the edit.
	uint64_t m_after;
};

/**
 * @brief
 *  Undoable edit of the rate of a subspace of a scene (`Subspaces:`): set, or removed.
 */
class SetSubspaceRateCommand final : public SceneUndoCommand {
public:
	SetSubspaceRateCommand(const SetSubspaceRateCommand&) = delete;

	SetSubspaceRateCommand(SetSubspaceRateCommand&&) = default;

	auto operator=(const SetSubspaceRateCommand&) -> SetSubspaceRateCommand& = delete;

	auto operator=(SetSubspaceRateCommand&&) -> SetSubspaceRateCommand& = default;

	/**
	 * @brief
	 *  Construct from the rate before and after the edit.
	 * @param[in] iSubspace The subspace.
	 * @param[in] iBefore Rate prior to the edit, none when the subspace had no authored rate.
	 * @param[in] iAfter Rate after the edit, none to remove it.
	 */
	SetSubspaceRateCommand(uint32_t iSubspace, std::optional<double> iBefore, std::optional<double> iAfter);

	~SetSubspaceRateCommand() override;

	/**
	 * @brief
	 *  Restore the previous rate.
	 * @param[in,out] ioScene The target scene.
	 */
	void undo(scene::Scene& ioScene) override;

	/**
	 * @brief
	 *  Apply the new rate.
	 * @param[in,out] ioScene The target scene.
	 */
	void redo(scene::Scene& ioScene) override;

	/**
	 * @brief
	 *  Description.
	 * @return Human-readable description for menus and tooltips.
	 */
	[[nodiscard]] auto description() const -> std::string override;

private:
	/// Subspace edited.
	uint32_t m_subspace;
	/// Rate before the edit.
	std::optional<double> m_before;
	/// Rate after the edit.
	std::optional<double> m_after;
};

/**
 * @brief
 *  Undoable choice of the HUD asset a scene draws (its `Hud:` key).
 */
class SetSceneHudCommand final : public SceneUndoCommand {
public:
	SetSceneHudCommand(const SetSceneHudCommand&) = delete;

	SetSceneHudCommand(SetSceneHudCommand&&) = default;

	auto operator=(const SetSceneHudCommand&) -> SetSceneHudCommand& = delete;

	auto operator=(SetSceneHudCommand&&) -> SetSceneHudCommand& = default;

	/**
	 * @brief
	 *  Construct from the HUD path before and after the change.
	 * @param[in] iBefore Path before (nothing: the project's default HUD, empty: none).
	 * @param[in] iAfter Path after.
	 */
	SetSceneHudCommand(std::optional<std::string> iBefore, std::optional<std::string> iAfter);

	~SetSceneHudCommand() override;

	/**
	 * @brief
	 *  Restore the previous HUD.
	 * @param[in,out] ioScene The target scene.
	 */
	void undo(scene::Scene& ioScene) override;

	/**
	 * @brief
	 *  Choose the new HUD again.
	 * @param[in,out] ioScene The target scene.
	 */
	void redo(scene::Scene& ioScene) override;

	/**
	 * @brief
	 *  Description.
	 * @return Human-readable description for menus and tooltips.
	 */
	[[nodiscard]] auto description() const -> std::string override;

	/**
	 * @brief
	 *  Stable identifier of the command type for merge compatibility checks.
	 * @return The command type id.
	 */
	[[nodiscard]] auto typeId() const -> size_t override;

private:
	/// HUD path before the change.
	std::optional<std::string> m_before;
	/// HUD path after the change.
	std::optional<std::string> m_after;
};

/**
 * @brief
 *  Undoable choice of the loading screen of the transitions a scene starts (its `LoadingScreen:` key).
 */
class SetSceneLoadingScreenCommand final : public SceneUndoCommand {
public:
	SetSceneLoadingScreenCommand(const SetSceneLoadingScreenCommand&) = delete;

	SetSceneLoadingScreenCommand(SetSceneLoadingScreenCommand&&) = default;

	auto operator=(const SetSceneLoadingScreenCommand&) -> SetSceneLoadingScreenCommand& = delete;

	auto operator=(SetSceneLoadingScreenCommand&&) -> SetSceneLoadingScreenCommand& = default;

	/**
	 * @brief
	 *  Construct from the loading screen before and after the change.
	 * @param[in] iBefore Path before (empty: the plain cover).
	 * @param[in] iAfter Path after.
	 */
	SetSceneLoadingScreenCommand(std::string iBefore, std::string iAfter);

	~SetSceneLoadingScreenCommand() override;

	/**
	 * @brief
	 *  Restore the previous loading screen.
	 * @param[in,out] ioScene The target scene.
	 */
	void undo(scene::Scene& ioScene) override;

	/**
	 * @brief
	 *  Choose the new loading screen again.
	 * @param[in,out] ioScene The target scene.
	 */
	void redo(scene::Scene& ioScene) override;

	/**
	 * @brief
	 *  Description.
	 * @return Human-readable description for menus and tooltips.
	 */
	[[nodiscard]] auto description() const -> std::string override;

	/**
	 * @brief
	 *  Stable identifier of the command type for merge compatibility checks.
	 * @return The command type id.
	 */
	[[nodiscard]] auto typeId() const -> size_t override;

private:
	/// Loading screen before the change.
	std::string m_before;
	/// Loading screen after the change.
	std::string m_after;
};

/**
 * @brief
 *  Undoable choice of the HUD theme (`.owlhudtheme`) of a scene or a HUD (its `HudTheme:` key).
 */
class SetSceneHudThemeCommand final : public SceneUndoCommand {
public:
	SetSceneHudThemeCommand(const SetSceneHudThemeCommand&) = delete;

	SetSceneHudThemeCommand(SetSceneHudThemeCommand&&) = default;

	auto operator=(const SetSceneHudThemeCommand&) -> SetSceneHudThemeCommand& = delete;

	auto operator=(SetSceneHudThemeCommand&&) -> SetSceneHudThemeCommand& = default;

	/**
	 * @brief
	 *  Construct from the theme path before and after the change.
	 * @param[in] iBefore Path before (nothing: the project's default theme, empty: none).
	 * @param[in] iAfter Path after.
	 */
	SetSceneHudThemeCommand(std::optional<std::string> iBefore, std::optional<std::string> iAfter);

	~SetSceneHudThemeCommand() override;

	/**
	 * @brief
	 *  Restore the previous theme.
	 * @param[in,out] ioScene The target scene.
	 */
	void undo(scene::Scene& ioScene) override;

	/**
	 * @brief
	 *  Choose the new theme again.
	 * @param[in,out] ioScene The target scene.
	 */
	void redo(scene::Scene& ioScene) override;

	/**
	 * @brief
	 *  Description.
	 * @return Human-readable description for menus and tooltips.
	 */
	[[nodiscard]] auto description() const -> std::string override;

	/**
	 * @brief
	 *  Stable identifier of the command type for merge compatibility checks.
	 * @return The command type id.
	 */
	[[nodiscard]] auto typeId() const -> size_t override;

private:
	/// Theme path before the change.
	std::optional<std::string> m_before;
	/// Theme path after the change.
	std::optional<std::string> m_after;
};

/**
 * @brief
 *  Undoable choice of the script a scene owns (its `SceneScript:` key): the path and the property values.
 *
 * Consecutive edits within the merge window of the undo manager collapse into one step.
 */
class SetSceneScriptCommand final : public SceneUndoCommand {
public:
	SetSceneScriptCommand(const SetSceneScriptCommand&) = delete;

	SetSceneScriptCommand(SetSceneScriptCommand&&) = default;

	auto operator=(const SetSceneScriptCommand&) -> SetSceneScriptCommand& = delete;

	auto operator=(SetSceneScriptCommand&&) -> SetSceneScriptCommand& = default;

	/**
	 * @brief
	 *  Construct from the script before and after the change.
	 * @param[in] iBefore Script before (`component::LuaScript::toYaml` text).
	 * @param[in] iAfter Script after.
	 */
	SetSceneScriptCommand(std::string iBefore, std::string iAfter);

	~SetSceneScriptCommand() override;

	/**
	 * @brief
	 *  Restore the previous script.
	 * @param[in,out] ioScene The target scene.
	 */
	void undo(scene::Scene& ioScene) override;

	/**
	 * @brief
	 *  Apply the new script again.
	 * @param[in,out] ioScene The target scene.
	 */
	void redo(scene::Scene& ioScene) override;

	/**
	 * @brief
	 *  Description.
	 * @return Human-readable description for menus and tooltips.
	 */
	[[nodiscard]] auto description() const -> std::string override;

	/**
	 * @brief
	 *  Coalesce two consecutive edits of the scene script into one undo step.
	 * @param[in] iOther The newer command.
	 * @return True when the merge succeeded.
	 */
	[[nodiscard]] auto mergeWith(const SceneUndoCommand& iOther) -> bool override;

	/**
	 * @brief
	 *  Stable identifier of the command type for merge compatibility checks.
	 * @return The command type id.
	 */
	[[nodiscard]] auto typeId() const -> size_t override;

private:
	/**
	 * @brief
	 *  Put a script on the scene.
	 * @param[in,out] ioScene The target scene.
	 * @param[in] iYaml The script as `component::LuaScript::toYaml` writes it; empty for none.
	 */
	static void apply(scene::Scene& ioScene, const std::string& iYaml);

	/// Script before the change.
	std::string m_before;
	/// Script after the change.
	std::string m_after;
};

}// namespace owl::nest::commands
