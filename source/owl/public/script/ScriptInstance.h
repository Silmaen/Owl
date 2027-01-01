/**
 * @file ScriptInstance.h
 * @author Silmaen
 * @date 09/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "CallValue.h"
#include "ScriptDebugger.h"
#include "ScriptEngine.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace owl::scene {
class Scene;
}// namespace owl::scene

namespace owl::data::assets::pack {
struct PermissionSet;
}// namespace owl::data::assets::pack

namespace owl::script {
/**
 * @brief
 *  Per-entity script instance.
 *
 * Wraps a Lua environment table providing isolated state for one entity of one scene.
 * Supports lifecycle callbacks and typed property access.
 *
 * Every instance runs under its own ScriptQuotas (taken from ScriptEngine::getDefaultQuotas() at
 * construction). A callback raising an ordinary error is logged and called again next time; a callback
 * exceeding its memory or time quota disables the instance: no callback runs any more.
 */
class OWL_API ScriptInstance final {
public:
	/**
	 * @brief
	 *  Default constructor.
	 */
	ScriptInstance();

	~ScriptInstance();

	ScriptInstance(const ScriptInstance&) = delete;

	/**
	 * @brief
	 *  Move constructor.
	 * @param[in,out] iOther Source instance, left in a valid-but-unspecified state.
	 */
	ScriptInstance(ScriptInstance&& iOther) noexcept;

	auto operator=(const ScriptInstance&) -> ScriptInstance& = delete;

	/**
	 * @brief
	 *  Move assignment.
	 * @param[in,out] iOther Source instance, left in a valid-but-unspecified state.
	 * @return A reference to this instance.
	 */
	auto operator=(ScriptInstance&& iOther) noexcept -> ScriptInstance&;

	/**
	 * @brief
	 *  Name the owning entity in the error messages (call before `create`).
	 * @param[in] iEntityName The entity's tag; empty keeps the UUID only.
	 */
	void setEntityName(const std::string& iEntityName) const;

	/**
	 * @brief
	 *  Give the script its `require`: the reader of the module files (the scene loader reads them from the open
	 *  pack, then the asset folders). Call before `create`; without one, `require` raises an error.
	 * @param[in] iReader The reader of the module files.
	 */
	void setModuleReader(const ModuleReader& iReader) const;

	/**
	 * @brief
	 *  Run the script as a script of an extension pack (call before `create`): the bindings of the permissions it does
	 *  not hold (network, user folder, store, host functions) raise a Lua error instead of running.
	 * @param[in] iPackId Id of the pack, named in the errors.
	 * @param[in] iGranted Permissions granted to the pack.
	 */
	void setModAccess(const std::string& iPackId, const data::assets::pack::PermissionSet& iGranted) const;

	/**
	 * @brief
	 *  Id of the pack the script runs for.
	 * @return The id given to `setModAccess`; nothing for a script of the game.
	 */
	[[nodiscard]] auto getModPack() const -> std::optional<std::string>;

	/**
	 * @brief
	 *  Bind the instance to the scene its bindings act on (`transform`, `scene`, `physics`...).
	 *
	 * Each instance carries its own scene, so scripts of several scenes run side by side. Without a scene the
	 * bindings that need one do nothing and return their neutral value.
	 * @param[in] iScene The scene, or nullptr.
	 */
	void setScene(scene::Scene* iScene) const;

	/**
	 * @brief
	 *  Scene the instance is bound to.
	 * @return The scene given to `setScene`, or nullptr.
	 */
	[[nodiscard]] auto getScene() const -> scene::Scene*;

	/**
	 * @brief
	 *  Initialize this instance with a script and entity ID.
	 * @param[in] iScriptPath Path to the .lua script (relative to assets).
	 * @param[in] iEntityId The owning entity's UUID (as uint64_t); 0 for the script of a scene, which has no
	 *  `entity_id` global.
	 * @return True on success.
	 */
	[[nodiscard]] auto create(const std::string& iScriptPath, uint64_t iEntityId) const -> bool;

	/**
	 * @brief
	 *  Initialize this instance from a buffer (pack loading).
	 * @param[in] iData The script source buffer.
	 * @param[in] iName The script name.
	 * @param[in] iEntityId The owning entity's UUID.
	 * @return True on success.
	 */
	[[nodiscard]] auto createFromBuffer(const std::vector<uint8_t>& iData, const std::string& iName,
										uint64_t iEntityId) const -> bool;

	/**
	 * @brief
	 *  Check whether the instance is valid and ready.
	 * @return True when the underlying Lua environment is initialised.
	 */
	[[nodiscard]] auto isValid() const -> bool;

	/**
	 * @brief
	 *  Check whether the instance was disabled after exceeding a quota.
	 * @return True when callbacks are no longer run.
	 */
	[[nodiscard]] auto isDisabled() const -> bool;

	/**
	 * @brief
	 *  Change the memory and time limits of this instance.
	 * @param[in] iQuotas The new limits, applied from the next call into the script.
	 */
	void setQuotas(const ScriptQuotas& iQuotas) const;

	/**
	 * @brief
	 *  Get the memory and time limits of this instance.
	 * @return The current limits.
	 */
	[[nodiscard]] auto getQuotas() const -> ScriptQuotas;

	/**
	 * @brief
	 *  Add the time of every call into the script to a sink (the scripts of one extension pack share one).
	 * @param[in] iSink The sink; null to stop timing.
	 */
	void setTimeSink(const shared<ScriptTime>& iSink) const;

	/**
	 * @brief
	 *  Add the time of every host call into the script, by callback name, to a sink of its file.
	 * @param[in] iSink The sink, shared by the instances of one file; null to stop timing.
	 */
	void setCallbackSink(const shared<ScriptCallbackSink>& iSink) const;

	/**
	 * @brief
	 *  Call the script's `on_create` callback.
	 */
	void onCreate() const;

	/**
	 * @brief
	 *  Call the script's `on_update` callback.
	 * @param[in] iDeltaTime Frame delta time in seconds.
	 */
	void onUpdate(float iDeltaTime) const;

	/**
	 * @brief
	 *  Call the script's `on_tick` callback, once per fixed simulation tick (no-op when the script has none).
	 * @param[in] iTickTime Duration of the tick in seconds (also what `time.delta()` returns during the call).
	 */
	void onTick(float iTickTime) const;

	/**
	 * @brief
	 *  Call the script's `on_late_update` callback, once per frame after the physics wrote the drawn poses (no-op when
	 *  the script has none): a camera or a rig placed there follows the pose the frame draws.
	 * @param[in] iDeltaTime Frame delta time in seconds.
	 */
	void onLateUpdate(float iDeltaTime) const;

	/**
	 * @brief
	 *  Call the script's `on_slow_update` callback when one of its calls is due on this frame (no-op when the script has
	 *  none, or when the frame is not one of its calls).
	 * @param[in] iDeltaTime Frame delta time in seconds; the callback gets the frames since its previous call.
	 */
	void onSlowUpdate(float iDeltaTime) const;

	/**
	 * @brief
	 *  Check whether the script defines `on_slow_update`, read once when the script loads.
	 * @return True when the script has the callback.
	 */
	[[nodiscard]] auto hasSlowUpdate() const -> bool;

	/**
	 * @brief
	 *  Call the script's `on_coarse_tick` callback, the slow tick of an entity demoted by its `SimulationLod`.
	 * @param[in] iSeconds Duration since the previous coarse tick, in seconds (also what `time.delta()` returns).
	 */
	void onCoarseTick(float iSeconds) const;

	/**
	 * @brief
	 *  Call the script's `on_destroy` callback.
	 */
	void onDestroy() const;

	/**
	 * @brief
	 *  Call the script's `on_collision` callback.
	 * @param[in] iOtherEntityId UUID of the other entity.
	 */
	void onCollision(uint64_t iOtherEntityId) const;

	/**
	 * @brief
	 *  Call a contact callback of the script (`on_collision_exit`, `on_trigger_enter`, `on_trigger_exit`).
	 * @param[in] iCallback Name of the Lua function.
	 * @param[in] iOtherEntityId UUID of the other entity.
	 */
	void onContact(std::string_view iCallback, uint64_t iOtherEntityId) const;

	/**
	 * @brief
	 *  Call an arbitrary named function in the script.
	 * @param[in] iName The function name.
	 * @return True if the function existed and was called successfully.
	 */
	[[nodiscard]] auto callFunction(const std::string& iName) const -> bool;

	/**
	 * @brief
	 *  Call an arbitrary named function in the script with an entity UUID argument.
	 * @param[in] iName The function name.
	 * @param[in] iEntityId The UUID passed as the function's single argument.
	 * @return True if the function existed and was called successfully.
	 */
	[[nodiscard]] auto callFunction(const std::string& iName, uint64_t iEntityId) const -> bool;

	/**
	 * @brief
	 *  Call an arbitrary named function in the script with plain values (a network call, a player number).
	 * @param[in] iName The function name.
	 * @param[in] iArgs The arguments, in order.
	 * @return True if the function existed and was called successfully.
	 */
	[[nodiscard]] auto callFunction(const std::string& iName, std::span<const CallValue> iArgs) const -> bool;

	/**
	 * @brief
	 *  Call a named function with an entity and a duration, and read what it returns (a behaviour tree leaf).
	 * @param[in] iName The function name.
	 * @param[in] iEntityId UUID of the entity, passed first as its handle.
	 * @param[in] iSeconds Duration passed second, in seconds.
	 * @return The first returned value as `tostring` writes it (`nil` when it returns nothing); none when the function
	 *  is missing or failed.
	 */
	[[nodiscard]] auto callFunctionForValue(const std::string& iName, uint64_t iEntityId, float iSeconds) const
			-> std::optional<std::string>;

	// ---- Property access ----
	/**
	 * @brief
	 *  Set a float property on the instance.
	 * @param[in] iName Property name.
	 * @param[in] iValue Value to assign.
	 */
	void setProperty(const std::string& iName, float iValue) const;

	/**
	 * @brief
	 *  Set an integer property on the instance.
	 * @param[in] iName Property name.
	 * @param[in] iValue Value to assign.
	 */
	void setProperty(const std::string& iName, int64_t iValue) const;

	/**
	 * @brief
	 *  Set a string property on the instance.
	 * @param[in] iName Property name.
	 * @param[in] iValue Value to assign.
	 */
	void setProperty(const std::string& iName, const std::string& iValue) const;

	/**
	 * @brief
	 *  Set a boolean property on the instance.
	 * @param[in] iName Property name.
	 * @param[in] iValue Value to assign.
	 */
	void setProperty(const std::string& iName, bool iValue) const;

	/**
	 * @brief
	 *  The properties the loaded script declares in its `properties` table, each holding its default as its value.
	 * @return The declared properties; empty when the script declares none or is not loaded.
	 */
	[[nodiscard]] auto getDeclaredProperties() const -> std::vector<ScriptProperty>;

	/**
	 * @brief
	 *  Set a property of any type on the instance from its value.
	 *
	 * A colour becomes a table `{r, g, b, a}`, a vector `{x, y}` or `{x, y, z}`, an entity its UUID as an integer, a
	 * list a sequence.
	 * @param[in] iProperty The property: its name, type and value.
	 */
	void setProperty(const ScriptProperty& iProperty) const;

	/**
	 * @brief
	 *  Get a float property from the instance.
	 * @param[in] iName Property name.
	 * @return The value, or `std::nullopt` when missing or of the wrong type.
	 */
	[[nodiscard]] auto getPropertyFloat(const std::string& iName) const -> std::optional<float>;

	/**
	 * @brief
	 *  Get an integer property from the instance.
	 * @param[in] iName Property name.
	 * @return The value, or `std::nullopt` when missing or of the wrong type.
	 */
	[[nodiscard]] auto getPropertyInt(const std::string& iName) const -> std::optional<int64_t>;

	/**
	 * @brief
	 *  Get a string property from the instance.
	 * @param[in] iName Property name.
	 * @return The value, or `std::nullopt` when missing or of the wrong type.
	 */
	[[nodiscard]] auto getPropertyString(const std::string& iName) const -> std::optional<std::string>;

	/**
	 * @brief
	 *  Get a boolean property from the instance.
	 * @param[in] iName Property name.
	 * @return The value, or `std::nullopt` when missing or of the wrong type.
	 */
	[[nodiscard]] auto getPropertyBool(const std::string& iName) const -> std::optional<bool>;

	/**
	 * @brief
	 *  The variables of the script: its globals that are neither functions nor engine or standard tables.
	 * @return The variables, sorted by name; empty when the instance is invalid.
	 */
	[[nodiscard]] auto getWatchValues() const -> std::vector<WatchValue>;

	/**
	 * @brief
	 *  Whether the script defines a global function.
	 * @param[in] iName Function name.
	 * @return True when the global is a function.
	 */
	[[nodiscard]] auto hasFunction(const std::string& iName) const -> bool;

	/**
	 * @brief
	 *  Whether another machine may call a global function of the script: the script declared it with `net.remote`.
	 * @param[in] iName Function name.
	 * @return True when the function exists and is declared remote.
	 */
	[[nodiscard]] auto isRemoteFunction(const std::string& iName) const -> bool;

	/**
	 * @brief
	 *  The last value of every wire of a visual script loaded while the ScriptDebugger was enabled.
	 *
	 * Each entry is named by `visual::getProbeKey`; the entry `at` holds the id of the last node run.
	 * @return The values, sorted by key; empty for a Lua script or a game build.
	 */
	[[nodiscard]] auto getProbeValues() const -> std::vector<WatchValue>;

private:
	/// Forward-declared implementation.
	struct Impl;
	/// The implementation.
	uniq<Impl> mp_impl;
};

}// namespace owl::script
