/**
 * @file LuaEngine.h
 * @author Silmaen
 * @date 09/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "data/assets/pack/ExtensionPermission.h"
#include "script/CallValue.h"
#include "script/ScriptDebugger.h"
#include "script/ScriptEngine.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

struct lua_State;

namespace owl::scene {
class EditHistory;
}// namespace owl::scene
struct luaL_Reg;

namespace owl::script {

class BoundFields;
class EventBus;
class LuaJobs;
struct EventValue;

/// Global table of the functions a script declared remote (`net.remote`): name to true.
inline constexpr const char* g_RemoteFunctionsTable = "__owl_remote";
/**
 * @brief
 *  Outcome of the last host call into Lua.
 */
enum struct LuaStatus : uint8_t {
	Ok,///< The call completed.
	Missing,///< The requested global function does not exist.
	LoadError,///< The chunk could not be read or compiled (syntax error, binary chunk, missing file).
	RuntimeError,///< The script raised an error (`error()`, bad argument, C++ exception in a binding).
	MemoryQuota,///< An allocation was refused because the state reached its memory ceiling.
	TimeQuota,///< The call ran longer than its time budget.
	Invalid,///< The Lua state could not be created.
};

/**
 * @brief
 *  What a script of an extension pack may reach: the bindings of the permissions it does not hold raise an error.
 */
struct ModAccess {
	/// Id of the pack the script comes from.
	std::string packId;
	/// Permissions granted to the pack (its manifest, less those the game refuses).
	data::assets::pack::PermissionSet granted;
	/// Bindings already refused once, logged at their first call only.
	std::set<std::string, std::less<>> logged;
};

/**
 * @brief
 *  What the user can do about a failed load or call.
 * @param[in] iStatus The status of the failed load or call.
 * @return A short imperative sentence fragment, logged after `Fix:`.
 */
[[nodiscard]] auto fixHint(LuaStatus iStatus) -> std::string_view;

/**
 * @brief
 *  Low-level wrapper around a Lua state.
 *
 * Owns a single lua_State*, provides sandboxed script loading and execution:
 * source chunks only (no bytecode), a memory ceiling enforced by a custom allocator, a time
 * budget per host call enforced by a watchdog thread, and every call into Lua made in protected mode.
 *
 * The watchdog costs nothing while scripts behave: each protected call only bumps a per-thread sequence
 * number. When the same call has used more processor time than its budget (the time of its thread, not the
 * wall clock: a loaded machine does not cut it; the wall clock on the Web, which has no thread CPU clock), or has
 * been blocked in the host for four budgets of wall clock time, the watchdog installs the Luau `interrupt` callback,
 * which raises an error at the next safepoint of whichever coroutine runs.
 * This class is engine-private and never exposed in public headers.
 */
class OWL_API LuaEngine final {
public:
	/**
	 * @brief
	 *  Default constructor — creates a new Lua state with sandboxed standard libraries and the default quotas.
	 */
	LuaEngine();

	/**
	 * @brief
	 *  Constructor — creates a new Lua state with sandboxed standard libraries and explicit quotas.
	 * @param[in] iQuotas Memory and time limits of the state.
	 */
	explicit LuaEngine(const ScriptQuotas& iQuotas);

	/**
	 * @brief
	 *  Destructor — closes the Lua state.
	 */
	~LuaEngine();

	LuaEngine(const LuaEngine&) = delete;

	LuaEngine(LuaEngine&&) = delete;

	auto operator=(const LuaEngine&) -> LuaEngine& = delete;

	auto operator=(LuaEngine&&) -> LuaEngine& = delete;

	/**
	 * @brief
	 *  Check whether the Lua state is valid.
	 * @return True if the state was created successfully.
	 */
	[[nodiscard]] auto isValid() const -> bool;

	/**
	 * @brief
	 *  Change the limits of this state; they apply from the next host call.
	 * @param[in] iQuotas Memory and time limits.
	 */
	void setQuotas(const ScriptQuotas& iQuotas) const;

	/**
	 * @brief
	 *  Get the limits of this state.
	 * @return The memory and time limits.
	 */
	[[nodiscard]] auto getQuotas() const -> ScriptQuotas;

	/**
	 * @brief
	 *  Get the number of bytes currently allocated by the state.
	 * @return The heap size of the state, in bytes.
	 */
	[[nodiscard]] auto getMemoryUsage() const -> size_t;

	/**
	 * @brief
	 *  Get the outcome of the last load or call.
	 * @return The status of the last host call into Lua.
	 */
	[[nodiscard]] auto getLastStatus() const -> LuaStatus;

	/**
	 * @brief
	 *  Get how many repeats of an error already logged were left out of the log.
	 * @return The number of failed calls whose error was the same as the previous one.
	 */
	[[nodiscard]] auto getSuppressedErrorCount() const -> size_t;

	/**
	 * @brief
	 *  Name the owner of this state in every error message (e.g. the script and its entity).
	 * @param[in] iContext Called on error only, returns the text inserted after the failing callback name;
	 * empty to drop it.
	 */
	void setErrorContext(const std::function<std::string()>& iContext) const;

	/**
	 * @brief
	 *  Give the scripts of this state their `require`: `require("a.b")` reads the module file `a/b.lua` through the
	 *  reader once, runs it as a text chunk and returns (and keeps) its result; a module requiring itself while it
	 *  loads is an error.
	 * @param[in] iReader The reader of the module files; empty to leave `require` raising an error.
	 */
	void setModuleReader(const ModuleReader& iReader) const;

	/**
	 * @brief
	 *  The reader of the module files of this state.
	 * @return The reader, empty when the scripts can read none.
	 */
	[[nodiscard]] auto getModuleReader() const -> const ModuleReader&;

	/**
	 * @brief
	 *  Let another thread stop the calls into this state: once the flag is set, the watchdog makes the running call
	 *  raise an error at its next safepoint, and at every one after it.
	 * @param[in] iFlag The flag, which outlives every call into the state; null for none.
	 */
	void setCancelFlag(const std::atomic<bool>* iFlag) const;

	/**
	 * @brief
	 *  The engine owning a Lua state.
	 * @param[in] iState The state.
	 * @return The engine.
	 */
	[[nodiscard]] static auto fromState(lua_State* iState) -> const LuaEngine*;

	/**
	 * @brief
	 *  Whether the chunks marked `--!native` are compiled to native code (Luau code generation on this processor, the
	 *  script debugger off).
	 * @return True when they are.
	 */
	[[nodiscard]] static auto isNativeCodeSupported() -> bool;

	/**
	 * @brief
	 *  Number of functions of the loaded chunks compiled to native code.
	 * @return The count, 0 without code generation or `--!native` chunk.
	 */
	[[nodiscard]] auto getNativeFunctionCount() const -> uint32_t;

	/**
	 * @brief
	 *  The message bus the handlers of this state are registered on (`events.on`); the state leaves it when it is
	 *  destroyed.
	 * @param[in] iBus The bus; null to leave the current one.
	 */
	void setEventBus(const shared<EventBus>& iBus) const;

	/**
	 * @brief
	 *  The message bus of this state.
	 * @return The bus, null before the first `events.on`.
	 */
	[[nodiscard]] auto getEventBus() const -> EventBus*;

	/**
	 * @brief
	 *  Remove every message handler of this state from its bus.
	 */
	void leaveEvents() const;

	/**
	 * @brief
	 *  Call the message handler stored under a token (`events.on`) with a copy of the payload and the name.
	 * @param[in] iToken Token of the handler.
	 * @param[in] iName Name of the message.
	 * @param[in] iPayload The payload, copied into this state.
	 * @return The status of the call; on a quota status, the quota listener is called.
	 */
	[[nodiscard]] auto deliverEvent(uint64_t iToken, const std::string& iName, const EventValue& iPayload) const
			-> LuaStatus;

	/**
	 * @brief
	 *  Function called when a call the host makes on its own behalf (a message handler) exceeds a quota, so that the
	 *  script owning the state disables itself.
	 * @param[in] iListener The function, given the name of the call and the status.
	 */
	void setQuotaListener(const std::function<void(std::string_view, LuaStatus)>& iListener) const;

	/**
	 * @brief
	 *  Add the time of every call into this state to a sink.
	 * @param[in] iSink The sink, shared by the scripts of one pack; null to stop timing.
	 */
	void setTimeSink(const shared<ScriptTime>& iSink) const;

	/**
	 * @brief
	 *  Add the time of every host call into this state, by callback name, to a sink.
	 * @param[in] iSink The sink, shared by the states of one file; null to stop timing.
	 */
	void setCallbackSink(const shared<ScriptCallbackSink>& iSink) const;

	/**
	 * @brief
	 *  Register C functions as a global table, each wrapped in the exception trampoline.
	 *
	 * The trampoline raises any other C++ exception thrown by the function as a Lua error (`C++ exception: ...`),
	 * lets a Lua error (`luaL_check*`, `luaL_error`, itself a C++ exception) go on unchanged, and lifts the memory
	 * ceiling while the function runs. Either way the destructors of the function's objects run.
	 * @param[in] iState The Lua state.
	 * @param[in] iTableName Name of the global table.
	 * @param[in] iFunctions Null-terminated list of functions.
	 */
	static void registerGuardedTable(lua_State* iState, const char* iTableName, const luaL_Reg* iFunctions);

	/**
	 * @brief
	 *  Run a C function under the exception trampoline of `registerGuardedTable`.
	 * @param[in] iState The Lua state.
	 * @param[in] iFunction The function to run.
	 * @return The number of results of the function.
	 */
	static auto callGuarded(lua_State* iState, int (*iFunction)(lua_State*)) -> int;

	/**
	 * @brief
	 *  Start the time quota of the running call again: a binding calls it after disk or decoder work, whose time is
	 *  not the script's. An interrupt already raised in this call stays.
	 * @param[in] iState The Lua state.
	 */
	static void restartCallClock(lua_State* iState);

	/**
	 * @brief
	 *  Register C functions as a global table, as light functions: each one calls `callGuarded` itself.
	 * @param[in] iState The Lua state.
	 * @param[in] iTableName Name of the global table.
	 * @param[in] iFunctions Null-terminated list of functions.
	 * @param[in] iCount Number of functions, to size the table once.
	 */
	static void registerTable(lua_State* iState, const char* iTableName, const luaL_Reg* iFunctions, int iCount);

	/**
	 * @brief
	 *  Attach a host pointer to a state created by a LuaEngine (the scene the bindings act on).
	 * @param[in] iState The Lua state, or any of its coroutines.
	 * @param[in] iPointer The pointer, or nullptr.
	 */
	static void setHostPointer(lua_State* iState, void* iPointer);

	/**
	 * @brief
	 *  Get the host pointer given to `setHostPointer`.
	 * @param[in] iState The Lua state, or any of its coroutines.
	 * @return The pointer, or nullptr.
	 */
	[[nodiscard]] static auto getHostPointer(lua_State* iState) -> void*;

	/**
	 * @brief
	 *  Restrict a state to what a pack may reach (its scripts run in it); kept until the state closes.
	 * @param[in] iState The Lua state, or any of its coroutines.
	 * @param[in] iAccess The pack and its permissions.
	 */
	static void setModAccess(lua_State* iState, ModAccess iAccess);

	/**
	 * @brief
	 *  What a state may reach, when it runs the scripts of a pack.
	 * @param[in] iState The Lua state, or any of its coroutines.
	 * @return The access given to `setModAccess`, or nullptr for a script of the game (no restriction).
	 */
	[[nodiscard]] static auto getModAccess(lua_State* iState) -> ModAccess*;

	/**
	 * @brief
	 *  The undo and redo history of the edits a script of this state makes (`edit.apply`), created at its first use.
	 *  Its actions are Lua functions of the state, so it lives and dies with it.
	 * @param[in] iState The Lua state, or any of its coroutines.
	 * @return The history.
	 */
	[[nodiscard]] static auto getEditHistory(lua_State* iState) -> scene::EditHistory&;

	/**
	 * @brief
	 *  The fields bound by `entity.bind_field` in the scene of this state, emptied when the scene is bound again.
	 * @param[in] iState The Lua state, or any of its coroutines.
	 * @return The bound fields.
	 */
	[[nodiscard]] static auto getBoundFields(lua_State* iState) -> BoundFields&;

	/**
	 * @brief
	 *  The jobs the scripts of this state started (`jobs.start`), created at the first use; they stop with the state.
	 * @param[in] iState The Lua state, or any of its coroutines.
	 * @return The jobs.
	 */
	[[nodiscard]] static auto getJobs(lua_State* iState) -> LuaJobs&;

	/**
	 * @brief
	 *  Store the frame delta time read by the `time.delta()` binding.
	 * @param[in] iDeltaTime Delta time in seconds.
	 */
	void setDeltaTime(double iDeltaTime) const;

	/**
	 * @brief
	 *  Get the delta time given to `setDeltaTime`.
	 * @param[in] iState The Lua state, or any of its coroutines.
	 * @return Delta time in seconds, 0 before the first update.
	 */
	[[nodiscard]] static auto getDeltaTime(lua_State* iState) -> double;

	/**
	 * @brief
	 *  Load and execute a Lua script file.
	 * @param[in] iPath Path to the .lua file.
	 * @return True on success.
	 */
	[[nodiscard]] auto loadScript(const std::filesystem::path& iPath) const -> bool;

	/**
	 * @brief
	 *  Load and execute a Lua script from a memory buffer.
	 * @param[in] iData Buffer containing the Lua source code.
	 * @param[in] iName Chunk name for error messages.
	 * @return True on success.
	 */
	[[nodiscard]] auto loadBuffer(const std::vector<uint8_t>& iData, const std::string& iName) const -> bool;

	/**
	 * @brief
	 *  Check whether a global function exists in the Lua state.
	 * @param[in] iName Function name.
	 * @return True if the global is a function.
	 */
	[[nodiscard]] auto hasFunction(const std::string& iName) const -> bool;

	/**
	 * @brief
	 *  Check whether the script declared a global function remote (`net.remote`).
	 * @param[in] iName Function name.
	 * @return True when the function exists and is declared remote.
	 */
	[[nodiscard]] auto isRemoteFunction(const std::string& iName) const -> bool;

	/**
	 * @brief
	 *  Call a global Lua function with no arguments.
	 * @param[in] iName Function name.
	 * @return True on success.
	 */
	[[nodiscard]] auto callFunction(std::string_view iName) const -> bool;

	/**
	 * @brief
	 *  Call a global Lua function with a single float argument (typically deltaTime).
	 * @param[in] iName Function name.
	 * @param[in] iArg Float argument.
	 * @return True on success.
	 */
	[[nodiscard]] auto callFunction(std::string_view iName, float iArg) const -> bool;

	/**
	 * @brief
	 *  Call a global Lua function with a single uint64_t argument (typically entity ID).
	 * @param[in] iName Function name.
	 * @param[in] iArg Integer argument.
	 * @return True on success.
	 */
	[[nodiscard]] auto callFunction(std::string_view iName, uint64_t iArg) const -> bool;

	/**
	 * @brief
	 *  Call a global Lua function with plain values.
	 * @param[in] iName Function name.
	 * @param[in] iArgs Arguments, in order.
	 * @return True on success.
	 */
	[[nodiscard]] auto callFunction(std::string_view iName, std::span<const CallValue> iArgs) const -> bool;

	/**
	 * @brief
	 *  Call a global Lua function with an entity handle and a duration, and read its first returned value.
	 * @param[in] iName Function name.
	 * @param[in] iEntity Entity handle passed first.
	 * @param[in] iSeconds Duration passed second.
	 * @return The first value as `tostring` writes it (`nil` when it returns nothing); none when the function is
	 *  missing or failed.
	 */
	[[nodiscard]] auto callFunctionForValue(std::string_view iName, uint64_t iEntity, float iSeconds) const
			-> std::optional<std::string>;

	// ---- Global variable access ----
	/**
	 * @brief
	 *  Get a global float value.
	 * @param[in] iName Variable name.
	 * @return The value, or std::nullopt if not found or wrong type.
	 */
	[[nodiscard]] auto getGlobalFloat(const std::string& iName) const -> std::optional<float>;

	/**
	 * @brief
	 *  Get a global integer value.
	 * @param[in] iName Variable name.
	 * @return The value, or std::nullopt if not found or wrong type.
	 */
	[[nodiscard]] auto getGlobalInt(const std::string& iName) const -> std::optional<int64_t>;

	/**
	 * @brief
	 *  Get a global string value.
	 * @param[in] iName Variable name.
	 * @return The value, or std::nullopt if not found or wrong type.
	 */
	[[nodiscard]] auto getGlobalString(const std::string& iName) const -> std::optional<std::string>;

	/**
	 * @brief
	 *  Get a global boolean value.
	 * @param[in] iName Variable name.
	 * @return The value, or std::nullopt if not found or wrong type.
	 */
	[[nodiscard]] auto getGlobalBool(const std::string& iName) const -> std::optional<bool>;

	/**
	 * @brief
	 *  Set a global float value.
	 * @param[in] iName Variable name.
	 * @param[in] iValue Value to set.
	 */
	void setGlobal(const std::string& iName, float iValue) const;

	/**
	 * @brief
	 *  Set a global integer value.
	 * @param[in] iName Variable name.
	 * @param[in] iValue Value to set.
	 */
	void setGlobal(const std::string& iName, int64_t iValue) const;

	/**
	 * @brief
	 *  Set a global string value.
	 * @param[in] iName Variable name.
	 * @param[in] iValue Value to set.
	 */
	void setGlobal(const std::string& iName, const std::string& iValue) const;

	/**
	 * @brief
	 *  Set a global boolean value.
	 * @param[in] iName Variable name.
	 * @param[in] iValue Value to set.
	 */
	void setGlobal(const std::string& iName, bool iValue) const;

	/**
	 * @brief
	 *  Read the `properties` table the loaded script declares.
	 * @return The declared properties, each holding its default as its value.
	 */
	[[nodiscard]] auto readDeclaredProperties() const -> std::vector<ScriptProperty>;

	/**
	 * @brief
	 *  Set a global to a table of numbers: a sequence, or named fields when keys are given.
	 * @param[in] iName Variable name.
	 * @param[in] iValues The numbers.
	 * @param[in] iKeys Field names, one per number (empty for a sequence).
	 */
	void setGlobalNumbers(const std::string& iName, std::span<const double> iValues,
						  std::span<const char* const> iKeys = {}) const;

	/**
	 * @brief
	 *  Set a global to a sequence of strings.
	 * @param[in] iName Variable name.
	 * @param[in] iValues The strings.
	 */
	void setGlobalStrings(const std::string& iName, std::span<const std::string> iValues) const;

	/**
	 * @brief
	 *  Every global of the state that is not a function, read raw.
	 * @return The globals with a text key, sorted by name.
	 */
	[[nodiscard]] auto readGlobals() const -> std::vector<WatchValue>;

	/**
	 * @brief
	 *  The entries of a global table with text keys, read raw.
	 * @param[in] iName Name of the global table.
	 * @return The entries, sorted by key; empty when the global is not a table.
	 */
	[[nodiscard]] auto readGlobalTable(const std::string& iName) const -> std::vector<WatchValue>;

	/**
	 * @brief
	 *  Describe the value at a stack index without calling any metamethod.
	 * @param[in] iState The Lua state.
	 * @param[in] iIndex Stack index of the value.
	 * @return Its type and text; the name is left empty.
	 */
	[[nodiscard]] static auto describeValue(lua_State* iState, int iIndex) -> WatchValue;

	/**
	 * @brief
	 *  What `runChunk` gives back.
	 */
	struct ChunkResult {
		/// Whether the source compiled.
		bool compiled{false};
		/// Whether it compiled and ran without error.
		bool ok{false};
		/// The error message of Lua.
		std::string message;
		/// The values the chunk returned, as `tostring` writes them.
		std::vector<std::string> values;
	};

	/**
	 * @brief
	 *  Compile and run a source chunk under the quotas, keeping its returned values and its error instead of logging it.
	 * @param[in] iSource The Lua source.
	 * @param[in] iName Chunk name.
	 * @return The outcome.
	 */
	[[nodiscard]] auto runChunk(std::string_view iSource, const std::string& iName) const -> ChunkResult;

	/**
	 * @brief
	 *  Call a C function in protected mode under the quotas, keeping its error instead of logging it.
	 * @param[in] iFunction The function, which may raise Lua errors.
	 * @param[in] iData Given to the function as its only argument, a light userdata.
	 * @param[in] iWhat Description of the call.
	 * @return The outcome.
	 */
	[[nodiscard]] auto callNative(int (*iFunction)(lua_State*), void* iData, std::string_view iWhat) const
			-> ChunkResult;

	/**
	 * @brief
	 *  Get the raw Lua state pointer (for binding registration).
	 * @return The Lua state, or nullptr if invalid.
	 */
	[[nodiscard]] auto getState() const -> lua_State*;

	/// Opaque quota bookkeeping shared with the allocator and the overdue hook.
	struct Quota;

private:
	/**
	 * @brief
	 *  Log a failed call: in full the first time, then only a counter at most once a second while it repeats.
	 * @param[in] iWhat Description of the call.
	 * @param[in] iMessage Error message of Lua.
	 */
	void reportError(std::string_view iWhat, std::string_view iMessage) const;

	/**
	 * @brief
	 *  Call the function under its arguments on top of the stack, in protected mode and under the quotas.
	 *
	 * Everything from the message handler up is popped.
	 * @param[in] iHandler Stack index of the message handler, below the function.
	 * @param[in] iArgCount Number of arguments above the function.
	 * @param[in] iWhat Description of the call for error messages.
	 * @return True on success.
	 */
	[[nodiscard]] auto protectedCall(int iHandler, int iArgCount, std::string_view iWhat,
									 ChunkResult* oResult = nullptr) const -> bool;

	/**
	 * @brief
	 *  Run a compiled chunk left on the stack by a load function, or log its load error.
	 * @param[in] iLoadResult Result code of the load function.
	 * @param[in] iName Chunk name for error messages.
	 * @return True on success.
	 */
	[[nodiscard]] auto runLoadedChunk(int iLoadResult, const std::string& iName) const -> bool;

	/**
	 * @brief
	 *  Push the raw value of a global, bypassing any metatable set by the script on `_G`.
	 * @param[in] iName Global name.
	 */
	void pushRawGlobal(const std::string& iName) const;

	/**
	 * @brief
	 *  Pop the value on top of the stack into a raw global, bypassing any metatable on `_G`.
	 * @param[in] iName Global name.
	 */
	void popRawGlobal(const std::string& iName) const;

	/**
	 * @brief
	 *  Push a name as a Lua string, from a registry reference for the first names used.
	 * @param[in] iName The name.
	 */
	void pushName(std::string_view iName) const;

	/**
	 * @brief
	 *  Push the message handler, the global table and a global function, or record LuaStatus::Missing and push
	 *  nothing.
	 * @param[in] iName Function name.
	 * @return Stack index of the message handler, 0 if the function is missing.
	 */
	[[nodiscard]] auto pushGlobalFunction(std::string_view iName) const -> int;

	/// Quota bookkeeping (stable address, given to the allocator).
	uniq<Quota> mp_quota;
	/// The Lua state.
	lua_State* mp_state = nullptr;
};

}// namespace owl::script
