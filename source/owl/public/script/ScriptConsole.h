/**
 * @file ScriptConsole.h
 * @author Silmaen
 * @date 28/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace owl::script {

/**
 * @brief
 *  A Luau `buffer` given to a host function: a view over its memory, not a copy. The memory is valid only during the
 *  call that receives it; the host reads and writes it in place, and a result that returns it is copied.
 */
struct HostBuffer {
	/// Address of the first byte of the buffer.
	void* data{nullptr};
	/// Size in bytes.
	size_t size{0};
};

/**
 * @brief
 *  A value passed between a ScriptConsole and its host functions: nil, a boolean, an integer, a number, a string, a
 *  list of numbers (a vector, a colour), a list of strings (names, ids) or a buffer (`HostBuffer`).
 */
using HostValue = std::variant<std::monostate, bool, int64_t, double, std::string, std::vector<double>,
							   std::vector<std::string>, HostBuffer>;

/**
 * @brief
 *  View a buffer argument as elements of `T`, in place.
 * @tparam T Element type: `std::byte`, `uint8_t`, `float` or `double`.
 * @param[in] iValue The value the script passed.
 * @return The elements, or nothing when the value is not a buffer, its size is not a whole number of `T`, or its
 *  address is not aligned for `T`.
 */
template<typename T>
[[nodiscard]] auto asBufferSpan(const HostValue& iValue) -> std::optional<std::span<T>> {
	const auto* buffer = std::get_if<HostBuffer>(&iValue);
	if (buffer == nullptr || buffer->size % sizeof(T) != 0)
		return std::nullopt;
	if (buffer->size > 0 && reinterpret_cast<std::uintptr_t>(buffer->data) % alignof(T) != 0)
		return std::nullopt;
	return std::span<T>{static_cast<T*>(buffer->data), buffer->size / sizeof(T)};
}

/**
 * @brief
 *  Type of a parameter or of a returned value of a declared host function, written as in the Lua reference.
 */
enum struct HostType : uint8_t {
	Boolean,///< `true` / `false`.
	Integer,///< Whole number.
	Number,///< Number; a whole number is accepted.
	String,///< String.
	Table,///< List of numbers or of strings.
	Entity,///< Entity handle, a whole number.
	Any,///< Any value but nil.
	Buffer,///< Buffer of bytes, of any size.
	FloatBuffer,///< Buffer of `float` values: its size is a multiple of 4 bytes.
	DoubleBuffer///< Buffer of `double` values: its size is a multiple of 8 bytes.
};

/**
 * @brief
 *  A parameter or a returned field of a declared host function.
 */
struct HostParam {
	/// Name: the field the script passes, or the field the function returns.
	std::string name;
	/// Expected type.
	HostType type{HostType::Any};
	/// Whether the script may leave a parameter out; ignored for a returned field.
	bool optional{false};
	/// One sentence for the reference; empty for none.
	std::string description;
};

/**
 * @brief
 *  The declared signature of a host function: what the script passes and what the function returns. A declared
 *  function has its arguments checked before it runs.
 */
struct HostSignature {
	/// One sentence for the reference.
	std::string description;
	/// Parameters, in the order of the reference.
	std::vector<HostParam> params;
	/// Returned fields, in the order of the reference.
	std::vector<HostParam> returns;
};

/**
 * @brief
 *  What a host function returns: its fields, or why it failed.
 */
struct HostResult {
	/// Whether the call succeeded.
	bool ok{true};
	/// Why it failed, raised as a Lua error.
	std::string error;
	/// Fields of the table returned to Lua.
	std::map<std::string, HostValue> fields;
};

/**
 * @brief
 *  A function the host gives to the scripts of a console; it takes the fields of the table passed as only argument.
 */
using HostFunction = std::function<HostResult(const std::map<std::string, HostValue>&)>;

/**
 * @brief
 *  A Lua state of its own for tools (the Owl Nest console and editor scripts): an interactive evaluator that keeps its
 *  globals between lines, whole scripts, and host functions grouped in tables.
 *
 * The sandbox and the quotas are the ones of the game scripts; no scene is bound, so the engine bindings that need
 * one fail. `print` writes to the output of the evaluation.
 */
class OWL_API ScriptConsole final {
public:
	/**
	 * @brief
	 *  Outcome of an evaluation.
	 */
	enum struct Status : uint8_t {
		Ok,///< Ran; the output holds what it printed and the value of an expression.
		Incomplete,///< The input opens a block not closed yet: the next line continues it.
		Error///< Did not compile or failed; the output holds the message.
	};

	/**
	 * @brief
	 *  What an evaluation gives back.
	 */
	struct Result {
		/// Outcome.
		Status status{Status::Ok};
		/// Printed lines, then the values of an expression, or the error message.
		std::vector<std::string> output;
	};

	/**
	 * @brief
	 *  Create the console and its Lua state.
	 */
	ScriptConsole();

	~ScriptConsole();

	ScriptConsole(const ScriptConsole&) = delete;

	ScriptConsole(ScriptConsole&&) = delete;

	auto operator=(const ScriptConsole&) -> ScriptConsole& = delete;

	auto operator=(ScriptConsole&&) -> ScriptConsole& = delete;

	/**
	 * @brief
	 *  Give the scripts a function, `table.name{...}`; the tables of a dotted path are created as needed.
	 * @param[in] iPath Dotted path of the function (`editor.entity.create`).
	 * @param[in] iDescription One sentence shown by `help`.
	 * @param[in] iFunction The function.
	 */
	void addFunction(std::string_view iPath, std::string_view iDescription, HostFunction iFunction);

	/**
	 * @brief
	 *  Evaluate one line typed in a console, like the standalone `lua`: an expression prints its value, a statement
	 *  runs, an open block waits for the next lines.
	 * @param[in] iLine The line.
	 * @return The outcome and the output.
	 */
	auto evaluate(std::string_view iLine) -> Result;

	/**
	 * @brief
	 *  Forget the lines of an open block.
	 */
	void cancelPending() { m_pending.clear(); }

	/**
	 * @brief
	 *  Whether lines of an open block wait for the end of the block.
	 * @return True while a block is open.
	 */
	[[nodiscard]] auto hasPending() const -> bool { return !m_pending.empty(); }

	/**
	 * @brief
	 *  Run a whole script in the state of the console.
	 * @param[in] iSource The Lua source.
	 * @param[in] iName Chunk name for the error messages (the script path).
	 * @return The outcome and what it printed.
	 */
	auto run(std::string_view iSource, std::string_view iName) -> Result;

	/**
	 * @brief
	 *  What a call of a script function gives back.
	 */
	struct CallResult {
		/// Whether the function exists and ran without error.
		bool ok{false};
		/// Why it failed: the function is missing, or the message of Lua.
		std::string error;
		/// Fields of the table the function returned (none when it returned no table).
		std::map<std::string, HostValue> fields;
		/// Lines the function printed.
		std::vector<std::string> output;
	};

	/**
	 * @brief
	 *  Call a global function of the scripts with one table, under the quotas.
	 * @param[in] iFunction Name of the global function.
	 * @param[in] iArgs Fields of the table passed as only argument.
	 * @return The fields of the table it returned, or why the call failed.
	 */
	auto call(std::string_view iFunction, const std::map<std::string, HostValue>& iArgs) -> CallResult;

	/**
	 * @brief
	 *  Whether the scripts define a global function.
	 * @param[in] iFunction Name of the global.
	 * @return True when the global is a function.
	 */
	[[nodiscard]] auto hasFunction(std::string_view iFunction) const -> bool;

	/**
	 * @brief
	 *  Line of the definition of a global function written in Lua.
	 * @param[in] iFunction Name of the global.
	 * @return The line in its chunk, 0 when the global is no Lua function.
	 */
	[[nodiscard]] auto getFunctionLine(std::string_view iFunction) const -> uint32_t;

	/**
	 * @brief
	 *  Help on a function or a table of the console, as `help(x)` prints it.
	 * @param[in] iPath Dotted path, empty for the root tables.
	 * @return The lines.
	 */
	[[nodiscard]] auto help(std::string_view iPath) const -> std::vector<std::string>;

	/// Forward-declared implementation, shared with the C functions of the Lua state.
	struct Impl;

private:
	/// The implementation.
	uniq<Impl> mp_impl;
	/// Lines of the block being typed.
	std::string m_pending;
};

}// namespace owl::script
