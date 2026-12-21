/**
 * @file GameState.h
 * @author Silmaen
 * @date 13/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "core/Macros.h"
#include "core/Serializer.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

namespace owl::scene {
/**
 * @brief
 *  A value of a game state table: a scalar, or a table with an array part and named fields, nested without limit
 *  but `g_maxDepth`.
 */
// NOLINTNEXTLINE(misc-no-recursion) the members of a table are tables, at most g_maxDepth deep
struct OWL_API TableValue {
	/// Kind of value.
	enum struct Kind : uint8_t {
		Nil,///< Nothing.
		Boolean,///< `boolean`.
		Integer,///< `integer`.
		Number,///< `number`.
		String,///< `text`.
		Table///< `items` (the array part, in order) and `fields` (the named entries).
	};

	/// Deepest nesting a table may have.
	static constexpr size_t g_maxDepth = 32;
	/// Kind of the value.
	Kind kind{Kind::Nil};
	/// Value of a boolean.
	bool boolean{false};
	/// Value of an integer.
	int64_t integer{0};
	/// Value of a number.
	double number{0.0};
	/// Value of a string.
	std::string text;
	/// Array part of a table, from index 1 in Lua.
	std::vector<TableValue> items;
	/// Named entries of a table.
	std::map<std::string, TableValue> fields;

	/**
	 * @brief
	 *  Nesting depth of the value (0 for a scalar, 1 for a table of scalars).
	 * @return The depth.
	 */
	[[nodiscard]] auto getDepth() const -> size_t;

	/**
	 * @brief
	 *  Whether two values are the same, deeply.
	 * @param[in] iOther The other value.
	 * @return True when kinds and contents match.
	 */
	OWL_DIAG_PUSH
	OWL_DIAG_DISABLE_CLANG("-Wfloat-equal")
	// NOLINTNEXTLINE(misc-no-recursion) compares the nested tables, at most g_maxDepth deep
	[[nodiscard]] auto operator==(const TableValue& iOther) const -> bool = default;
	OWL_DIAG_POP
};

/**
 * @brief
 *  Global key-value store for game progression data.
 *
 * Stores int, float, string, and bool values by key. Accessible from Lua via
 * the `gamestate` table. Serialized with save files.
 */
class OWL_API GameState final {
public:
	/// Value type for game state entries.
	using Value = std::variant<int64_t, float, std::string, bool>;

	GameState() = default;

	~GameState() = default;

	GameState(const GameState&) = default;

	GameState(GameState&&) noexcept = default;

	auto operator=(const GameState&) -> GameState& = default;

	auto operator=(GameState&&) noexcept -> GameState& = default;

	/**
	 * @brief
	 *  Set a value for a key.
	 * @param[in] iKey The key.
	 * @param[in] iValue The value.
	 */
	void set(const std::string& iKey, Value iValue);

	/**
	 * @brief
	 *  Get a value by key.
	 * @param[in] iKey The key.
	 * @return The value, or std::nullopt if not found.
	 */
	[[nodiscard]] auto get(const std::string& iKey) const -> std::optional<Value>;

	/**
	 * @brief
	 *  Get a value by key with a default fallback.
	 * @param[in] iKey The key.
	 * @param[in] iDefault Default value if key is missing.
	 * @return The value, or the default.
	 */
	[[nodiscard]] auto get(const std::string& iKey, const Value& iDefault) const -> Value;

	/**
	 * @brief
	 *  Remove a key, scalar and table.
	 * @param[in] iKey The key to remove.
	 */
	void remove(const std::string& iKey);

	/**
	 * @brief
	 *  Store a table (nested tables, arrays) under a key; the table is saved with the game and kept across levels.
	 * @param[in] iKey The key.
	 * @param[in] iTable The table (a scalar value is stored as it is).
	 */
	void setTable(const std::string& iKey, TableValue iTable);

	/**
	 * @brief
	 *  Remove the table of a key.
	 * @param[in] iKey The key.
	 */
	void removeTable(const std::string& iKey) { m_tables.erase(iKey); }

	/**
	 * @brief
	 *  Find a stored table.
	 * @param[in] iKey The key.
	 * @return The table, or null when the key holds none; valid until the next change of the state.
	 */
	[[nodiscard]] auto findTable(const std::string& iKey) const -> const TableValue*;

	/**
	 * @brief
	 *  Keys of the stored tables.
	 * @return The keys, sorted.
	 */
	[[nodiscard]] auto tableKeys() const -> std::vector<std::string>;

	/**
	 * @brief
	 *  Version of the game data the state holds (0 for a game that registers no migration).
	 * @return The version.
	 */
	[[nodiscard]] auto getDataVersion() const -> int64_t { return m_dataVersion; }

	/**
	 * @brief
	 *  Set the version of the game data the state holds; saved with the game.
	 * @param[in] iVersion The version.
	 */
	void setDataVersion(int64_t iVersion) { m_dataVersion = iVersion; }

	/**
	 * @brief
	 *  Version of the game data the scripts of the game declare (the highest version they registered a migration
	 *  for); not saved.
	 * @return The version, 0 when no migration is registered.
	 */
	[[nodiscard]] auto getMigrationTarget() const -> int64_t { return m_migrationTarget; }

	/**
	 * @brief
	 *  Declare a version of the game data: the target becomes the highest of the versions declared.
	 * @param[in] iVersion The version a migration produces.
	 */
	void declareDataVersion(const int64_t iVersion) {
		m_migrationTarget = iVersion > m_migrationTarget ? iVersion : m_migrationTarget;
	}

	/**
	 * @brief
	 *  Whether the state was read from a save whose data may be older than the game's (not saved).
	 * @return True until `markMigrated`.
	 */
	[[nodiscard]] auto isMigrationPending() const -> bool { return m_migrationPending; }

	/**
	 * @brief
	 *  Tell that the state comes from a save, so the migrations of the game run on it once.
	 */
	void markLoadedFromSave() { m_migrationPending = true; }

	/**
	 * @brief
	 *  Tell that the migrations of the game were applied.
	 */
	void markMigrated() { m_migrationPending = false; }

	/**
	 * @brief
	 *  Remove all entries.
	 */
	void clear();

	/**
	 * @brief
	 *  Get all keys present in the store.
	 * @return The list of keys (unspecified order).
	 */
	[[nodiscard]] auto keys() const -> std::vector<std::string>;

	/**
	 * @brief
	 *  Check whether the store is empty.
	 * @return True when no entries are present.
	 */
	[[nodiscard]] auto empty() const noexcept -> bool;

	/**
	 * @brief
	 *  Get the number of entries currently stored.
	 * @return The entry count.
	 */
	[[nodiscard]] auto size() const noexcept -> size_t;

	/**
	 * @brief
	 *  Serialize the game state to YAML.
	 * @param[in] iOut The serializer context.
	 */
	void serialize(const core::Serializer& iOut) const;

	/**
	 * @brief
	 *  Deserialize the game state from YAML.
	 * @param[in] iNode The serializer context.
	 */
	void deserialize(const core::Serializer& iNode);

private:
	/// Internal storage.
	std::unordered_map<std::string, Value> m_data;
	/// Tables by key.
	std::map<std::string, TableValue> m_tables;
	/// Version of the game data.
	int64_t m_dataVersion{0};
	/// Highest version the scripts declared.
	int64_t m_migrationTarget{0};
	/// Whether the migrations of the game still have to run on the data.
	bool m_migrationPending{false};
};

}// namespace owl::scene
