/**
 * @file LuaBindings.h
 * @author Silmaen
 * @date 09/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "data/assets/pack/ExtensionPermission.h"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

struct lua_State;

namespace owl::scene {
class Scene;
}// namespace owl::scene

namespace owl::script {

/**
 * @brief
 *  Type of a value a binding takes or returns, as documented.
 */
enum struct LuaType : uint8_t {
	Boolean,///< `true` / `false`.
	Integer,///< Lua integer.
	Number,///< Lua number (an integer is accepted).
	String,///< Lua string.
	Table,///< Lua table.
	Entity,///< Entity UUID (integer, 0 for none).
	Any///< Any of the above.
};

/**
 * @brief
 *  A named, typed parameter or return value of a binding.
 */
struct LuaValue {
	/// Name shown in the reference.
	std::string_view name;
	/// Type.
	LuaType type{LuaType::Any};
	/// Whether a parameter may be left out.
	bool optional{false};
};

/**
 * @brief
 *  A C function callable from Lua (`lua_CFunction`).
 */
using LuaFunction = int (*)(lua_State*);

/**
 * @brief
 *  Declaration of one Lua binding: the function scripts call and its documentation.
 *
 * The registry (getLuaBindings) is the single source of the registered functions and of the generated reference
 * pages `doc/pages/lua-api*.md`.
 */
struct LuaBinding {
	/// Lua table holding the function (`transform`).
	std::string_view table;
	/// Function name in the table (`get_position`).
	std::string_view name;
	/// The C function, under `LuaEngine::callGuarded`; a Lua error it raises unwinds its C++ objects.
	LuaFunction function{nullptr};
	/// One-sentence description.
	std::string_view description;
	/// Parameters, in order.
	std::vector<LuaValue> params;
	/// Returned values, in order.
	std::vector<LuaValue> returns;
	/// Outside the compatibility promise of 1.x: it may change in a minor version.
	bool experimental{false};
	/// Why the binding is deprecated and what replaces it; empty for a binding that is not.
	std::string_view deprecated{};// NOLINT(readability-redundant-member-init): designated inits omit it
	/// Also bound in the state of a script job: it reads no scene and may run on any thread.
	bool inJobs{false};
};

/**
 * @brief
 *  A Lua table of bindings.
 */
struct LuaTable {
	/// Table name.
	std::string_view name;
	/// One-sentence description.
	std::string_view description;
};

/**
 * @brief
 *  Every binding, in reference order.
 * @return The bindings.
 */
OWL_API auto getLuaBindings() -> const std::vector<LuaBinding>&;

/**
 * @brief
 *  Every bound table, in reference order.
 * @return The tables.
 */
OWL_API auto getLuaTables() -> const std::vector<LuaTable>&;

/**
 * @brief
 *  One theme page of the Lua API reference: a few related tables.
 */
struct LuaReferencePage {
	/// File name in `doc/pages/` (`lua-api-physics.md`).
	std::string_view file;
	/// Page title, after `Lua API: ` (`Physics`).
	std::string_view title;
	/// Tables of the page, in order; every table of getLuaTables is on exactly one page.
	std::vector<std::string_view> tables;
};

/**
 * @brief
 *  The theme pages of the Lua API reference, in reading order.
 * @return The pages.
 */
OWL_API auto getLuaReferencePages() -> const std::vector<LuaReferencePage>&;

/**
 * @brief
 *  One generated Markdown file of the Lua API reference.
 */
struct LuaReferenceFile {
	/// File name in `doc/pages/`.
	std::string name;
	/// Markdown content.
	std::string content;
};

/**
 * @brief
 *  Generate the Markdown reference of the bindings: the index `lua-api.md`, then one file per LuaReferencePage.
 * @return The files, index first.
 */
OWL_API auto generateLuaReference() -> std::vector<LuaReferenceFile>;

/**
 * @brief
 *  A parameter or a returned value as the reference writes it.
 */
struct ReferenceParam {
	/// Name shown in the reference.
	std::string_view name;
	/// Type as written (`integer`).
	std::string_view type;
	/// Whether it may be left out; written in brackets.
	bool optional{false};
};

/**
 * @brief
 *  The signature of a function in backticks: `qualified.name(a: integer, [b: string])`.
 * @param[in] iName Qualified name of the function.
 * @param[in] iParams Parameters, in order.
 * @return The Markdown text.
 */
auto referenceSignature(std::string_view iName, const std::vector<ReferenceParam>& iParams) -> std::string;

/**
 * @brief
 *  The returned values in backticks: `total: integer`, `label: string`.
 * @param[in] iValues Returned values, in order.
 * @return The Markdown text, empty when there is none.
 */
auto referenceReturns(const std::vector<ReferenceParam>& iValues) -> std::string;

/**
 * @brief
 *  Align a Markdown table of three columns, its first row being the header.
 * @param[in] iRows The rows.
 * @return The Markdown table.
 */
auto markdownTable(const std::vector<std::array<std::string, 3>>& iRows) -> std::string;

/**
 * @brief
 *  The deprecated bindings a Lua source calls (`table.name`, outside a longer name).
 * @param[in] iSource The Lua source.
 * @param[in] iBindings The bindings to look for, deprecated ones only counted.
 * @return The deprecated bindings found, in the order of `iBindings`.
 */
OWL_API auto findDeprecatedUses(std::string_view iSource, std::span<const LuaBinding> iBindings)
		-> std::vector<const LuaBinding*>;

/**
 * @brief
 *  One rule of the audit of the bindings a script of an extension pack reaches.
 */
struct LuaAccessRule {
	/// Lua table.
	std::string_view table;
	/// Function of the table, or `*` for every function of the table that no other rule names.
	std::string_view name;
	/// Permission the scripts of a pack need to call it; nothing when every script may.
	std::optional<data::assets::pack::ExtensionPermission> permission;
	/// Why the function is in that class.
	std::string_view reason;
};

/**
 * @brief
 *  The audit of every bound table: what a script of an extension pack may call without a permission. Every table of
 *  getLuaTables has a `*` rule.
 * @return The rules, a table's `*` rule first.
 */
OWL_API auto getLuaAccessRules() -> const std::vector<LuaAccessRule>&;

/**
 * @brief
 *  The permission a script of an extension pack needs to call a binding.
 * @param[in] iTable Lua table.
 * @param[in] iName Function name.
 * @return The permission, or nothing when every script may call it.
 */
OWL_API auto getBindingPermission(std::string_view iTable, std::string_view iName)
		-> std::optional<data::assets::pack::ExtensionPermission>;

/**
 * @brief
 *  Register every binding of getLuaBindings into a Lua state, one global table per LuaTable, each function
 *  under the exception trampoline of `LuaEngine::callGuarded`.
 * @param[in] iState The Lua state to register bindings into.
 */
OWL_API void registerBindings(lua_State* iState);

/**
 * @brief
 *  Register in the state of a script job the bindings declared `inJobs`; reading any other engine table or function
 *  there raises an error that says so.
 * @param[in] iState The Lua state.
 */
void registerJobBindings(lua_State* iState);

/**
 * @brief
 *  Bind a Lua state to the scene its bindings act on (host pointer of its LuaEngine).
 * @param[in] iState The Lua state.
 * @param[in] iScene The scene, or nullptr to unbind.
 */
OWL_API void setBoundScene(lua_State* iState, scene::Scene* iScene);

/**
 * @brief
 *  Scene a Lua state is bound to.
 * @param[in] iState The Lua state.
 * @return The scene given to `setBoundScene`, or nullptr.
 */
OWL_API auto getBoundScene(lua_State* iState) -> scene::Scene*;

}// namespace owl::script
