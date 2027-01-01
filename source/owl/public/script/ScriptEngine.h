/**
 * @file ScriptEngine.h
 * @author Silmaen
 * @date 09/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "script/ScriptConsole.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

/**
 * @brief
 *  Namespace for scripting.
 */
namespace owl::script {

/**
 * @brief
 *  Reads the source of a Lua module for `require`: given the path of the module file relative to the project
 *  (`scripts/game/towers.lua` for `require("scripts.game.towers")`), its bytes, or nothing when there is no such file.
 */
using ModuleReader = std::function<std::optional<std::vector<uint8_t>>(const std::string& iPath)>;
/**
 * @brief
 *  Types of exposed script properties.
 */
enum struct ScriptPropertyType : uint8_t {
	Float,///< Floating point property.
	Int,///< Integer property.
	String,///< String property.
	Bool,///< Boolean property.
	Color,///< sRGB colour with alpha, four components in 0..1 (`color` in the script).
	Vec2,///< Two-component vector (`vec2`).
	Vec3,///< Three-component vector (`vec3`).
	Entity,///< UUID of an entity of the scene, 0 for none (`entity`).
	Numbers,///< List of numbers (`numbers`).
	Strings,///< List of strings (`strings`).
};

/**
 * @brief
 *  Value of a script property: the alternative matching its `ScriptPropertyType`.
 *
 * `Color` holds four floats (r, g, b, a), `Vec2` two, `Vec3` three, `Entity` a UUID, `Numbers` and `Strings` lists.
 */
using ScriptValue = std::variant<float, int64_t, std::string, bool, std::array<float, 2>, std::array<float, 3>,
								 std::array<float, 4>, uint64_t, std::vector<double>, std::vector<std::string>>;

/**
 * @brief
 *  A single exposed script property.
 */
struct OWL_API ScriptProperty {
	/// Property name.
	std::string name;
	/// Property type.
	ScriptPropertyType type = ScriptPropertyType::Float;
	/// Property value.
	ScriptValue value = 0.0f;
	/// Value declared by the script (`default`), what the inspector resets the field to.
	ScriptValue defaultValue = 0.0f;
	/// Smallest value of a number or vector component (`min`), when the script gives one.
	std::optional<float> min = std::nullopt;
	/// Largest value of a number or vector component (`max`), when the script gives one.
	std::optional<float> max = std::nullopt;
	/// Drag step of a number or vector component (`step`), when the script gives one.
	std::optional<float> step = std::nullopt;
};

/**
 * @brief
 *  A function a script defines at its top level.
 */
struct OWL_API ScriptFunction {
	/// Global name of the function.
	std::string name;
	/// One-based line of the `function` keyword in the script.
	uint32_t line = 0;
};

/**
 * @brief
 *  Component type a script declares in its global `components` table (`components = { ["mod.Key"] = { fields } }`).
 */
struct OWL_API ScriptComponentDeclaration {
	/// Key of the component (`demo.rules.Health`), what scenes and scripts name it by.
	std::string key;
	/// Fields of the component, declared like script properties; their value is the default.
	std::vector<ScriptProperty> fields;
};

/**
 * @brief
 *  Resource limits of one Lua state (one per script instance).
 *
 * A limit set to zero is disabled. The defaults are generous: a gameplay script stays orders of magnitude
 * below them, a runaway one is stopped before it freezes the frame for long or exhausts the host memory.
 */
struct OWL_API ScriptQuotas {
	/// Heap ceiling of the state, in bytes (64 MiB by default).
	size_t memoryBytes = size_t{64} * 1024 * 1024;
	/// Wall-clock time allowed per host call (`on_update`, chunk execution...), in milliseconds (250 by default).
	uint32_t timePerCallMs = 250;
};

/**
 * @brief
 *  Tuning of the incremental garbage collector of every Lua state, set by the project (`scripting:` of
 *  `owl_project.yml`), never by a script.
 */
struct OWL_API ScriptGcSettings {
	/// Heap size, in percent of the live data after a cycle, at which the next cycle starts (Luau: 200).
	uint32_t goal = defaultGoal;
	/// Kilobytes of allocation between two incremental steps (Luau: 1).
	uint32_t stepSizeKb = defaultStepSizeKb;
	/// Default goal.
	static constexpr uint32_t defaultGoal = 200;
	/// Default step size.
	static constexpr uint32_t defaultStepSizeKb = 1;
	/// Lowest goal: below, the collector runs without pause.
	static constexpr uint32_t minGoal = 100;
	/// Highest goal.
	static constexpr uint32_t maxGoal = 1000;
	/// Highest step size.
	static constexpr uint32_t maxStepSizeKb = 1024;

	/**
	 * @brief
	 *  The values within their ranges.
	 * @return The clamped settings.
	 */
	[[nodiscard]] auto clamped() const -> ScriptGcSettings;

	/**
	 * @brief
	 *  Compare two settings.
	 * @param[in] iOther The other settings.
	 * @return True when equal.
	 */
	auto operator==(const ScriptGcSettings& iOther) const -> bool = default;
};

/**
 * @brief
 *  Time spent in the calls of the scripts sharing it (the scripts of one extension pack): each call the host makes
 *  into their states, without the calls into other states nested in it (a message handler reached by `events.emit`).
 */
struct OWL_API ScriptTime {
	/// Nanoseconds summed since the sink was last reset.
	int64_t nanoseconds{0};
};

/**
 * @brief
 *  The time of the host calls into one script file, by callback name: the calls of a file add to its entry of the
 *  callback they make, while `enabled` is set.
 */
struct OWL_API ScriptCallbackSink {
	/// Whether the calls add their time; off, a call reads no clock.
	bool enabled{false};
	/// Time of each callback called by name. Entries keep their address while the sink lives.
	std::map<std::string, ScriptTime, std::less<>> calls;
};

/**
 * @brief
 *  Script services shared by every scene: default quotas and property parser.
 *
 * It holds no scene and no Lua state: every ScriptInstance owns its state and acts on the scene it is bound
 * to (`ScriptInstance::setScene`), so several scenes run their scripts side by side.
 */
class OWL_API ScriptEngine final {
public:
	ScriptEngine() = delete;

	~ScriptEngine() = delete;

	ScriptEngine(const ScriptEngine&) = delete;

	ScriptEngine(ScriptEngine&&) = delete;

	auto operator=(const ScriptEngine&) -> ScriptEngine& = delete;

	auto operator=(ScriptEngine&&) -> ScriptEngine& = delete;

	/**
	 * @brief
	 *  Name of a property type in a script (`float`, `int`, `string`, `bool`, `color`, `vec2`, `vec3`, `entity`,
	 *  `numbers`, `strings`) and in the scene file.
	 * @param[in] iType The type.
	 * @return The name.
	 */
	[[nodiscard]] static auto propertyTypeName(ScriptPropertyType iType) -> std::string_view;

	/**
	 * @brief
	 *  Find a property type by its name.
	 * @param[in] iName The name given by `propertyTypeName`.
	 * @return The type, or nothing for an unknown name.
	 */
	[[nodiscard]] static auto parsePropertyType(std::string_view iName) -> std::optional<ScriptPropertyType>;

	/**
	 * @brief
	 *  Value a property of a type holds before anything sets it (0, empty, white for a colour).
	 * @param[in] iType The type.
	 * @return The value, of the alternative matching `iType`.
	 */
	[[nodiscard]] static auto defaultValueFor(ScriptPropertyType iType) -> ScriptValue;

	/**
	 * @brief
	 *  Parse a script file to extract declared properties.
	 * @param[in] iPath Path to the .lua file.
	 * @return List of extracted properties.
	 */
	[[nodiscard]] static auto extractProperties(const std::filesystem::path& iPath) -> std::vector<ScriptProperty>;

	/**
	 * @brief
	 *  Parse a script buffer to extract declared properties.
	 * @param[in] iData Buffer containing the Lua source code.
	 * @param[in] iName Chunk name for error messages.
	 * @return List of extracted properties.
	 */
	[[nodiscard]] static auto extractPropertiesFromBuffer(const std::vector<uint8_t>& iData, const std::string& iName)
			-> std::vector<ScriptProperty>;

	/**
	 * @brief
	 *  List the functions a script file defines at its top level (the engine hooks and the handlers it names).
	 * @param[in] iPath Path to the .lua file.
	 * @return The functions ordered by line; empty when the script does not load.
	 */
	[[nodiscard]] static auto extractFunctions(const std::filesystem::path& iPath) -> std::vector<ScriptFunction>;

	/**
	 * @brief
	 *  List the functions a script buffer defines at its top level.
	 * @param[in] iData Buffer containing the Lua source code.
	 * @param[in] iName Chunk name for error messages.
	 * @return The functions ordered by line; empty when the script does not load.
	 */
	[[nodiscard]] static auto extractFunctionsFromBuffer(const std::vector<uint8_t>& iData, const std::string& iName)
			-> std::vector<ScriptFunction>;

	/**
	 * @brief
	 *  Names of the functions the engine calls on a script: lifecycle, collision, trigger, timer and interaction hooks.
	 * @return The hook names, in the order the inspector lists them.
	 */
	[[nodiscard]] static auto getHookNames() -> const std::vector<std::string>&;

	/**
	 * @brief
	 *  Read the component types a script declares (its global `components` table) without running any hook.
	 * @param[in] iData The script source.
	 * @param[in] iName Chunk name, for the error messages.
	 * @return The declarations ordered by key; empty when the script declares none or does not load.
	 */
	[[nodiscard]] static auto extractComponentsFromBuffer(const std::vector<uint8_t>& iData, const std::string& iName)
			-> std::vector<ScriptComponentDeclaration>;

	/**
	 * @brief
	 *  Set the quotas given to every Lua state created afterwards.
	 * @param[in] iQuotas Memory and time limits.
	 */
	static void setDefaultQuotas(const ScriptQuotas& iQuotas);

	/**
	 * @brief
	 *  Get the quotas given to new Lua states.
	 * @return The default memory and time limits.
	 */
	[[nodiscard]] static auto getDefaultQuotas() -> ScriptQuotas;

	/**
	 * @brief
	 *  Set the garbage collector tuning of every Lua state created afterwards.
	 * @param[in] iSettings The tuning, clamped.
	 */
	static void setGcSettings(const ScriptGcSettings& iSettings);

	/**
	 * @brief
	 *  Get the garbage collector tuning of new Lua states.
	 * @return The tuning.
	 */
	[[nodiscard]] static auto getGcSettings() -> ScriptGcSettings;

	/**
	 * @brief
	 *  Whether the scripts that start with `--!native` run as native code (Luau code generation, x64 and arm64);
	 *  false on the Web, without the script module, and while the script debugger is on (its breakpoints need the
	 *  interpreter).
	 * @return True when native code generation is available.
	 */
	[[nodiscard]] static auto isNativeCodeSupported() -> bool;

	/**
	 * @brief
	 *  Give the scripts of every Lua state created afterwards a function of the game, `table.name{...}`.
	 *
	 * The function takes the fields of the table passed as only argument and returns the fields of a table
	 * (`HostValue`: booleans, integers, numbers, strings, lists; an entity crosses as its integer handle). A Luau
	 * buffer crosses as a `HostBuffer`, a view over its memory valid only during the call. A failed
	 * `HostResult` raises a Lua error. The tables of a dotted path are created as needed; registering a path again
	 * replaces its function. States already created keep what they had, so register before the scene loads.
	 * @param[in] iPath Dotted path of the function (`game.economy.price`).
	 * @param[in] iFunction The function.
	 */
	static void registerHostFunction(std::string_view iPath, HostFunction iFunction);

	/**
	 * @brief
	 *  Give the scripts a function with a declared signature: the arguments are checked before the call, a missing
	 *  required parameter, a wrong type or an unknown name raising a Lua error that names the function and the
	 *  parameter, and the function appears in `generateHostReference`.
	 * @param[in] iPath Dotted path of the function (`game.economy.price`).
	 * @param[in] iFunction The function.
	 * @param[in] iSignature Parameters and returned fields, with their types and descriptions.
	 */
	static void registerHostFunction(std::string_view iPath, HostFunction iFunction, HostSignature iSignature);

	/**
	 * @brief
	 *  Markdown reference of the functions registered with a declared signature, one table row each: the signature,
	 *  the returned fields and the description. Empty when no function is declared.
	 * @return The Markdown table, without a title.
	 */
	[[nodiscard]] static auto generateHostReference() -> std::string;

	/**
	 * @brief
	 *  Forget one function given to `registerHostFunction`; a Lua state created before raises an error when it calls
	 *  it.
	 * @param[in] iPath Dotted path of the function.
	 * @return False when no function has that path.
	 */
	static auto unregisterHostFunction(std::string_view iPath) -> bool;

	/**
	 * @brief
	 *  Forget every function given to `registerHostFunction`.
	 */
	static void clearHostFunctions();
};

}// namespace owl::script
