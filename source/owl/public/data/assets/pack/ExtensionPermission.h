/**
 * @file ExtensionPermission.h
 * @author Silmaen
 * @date 22/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace owl::data::assets::pack {

/**
 * @brief
 *  What a script of an extension pack may reach beyond the game it runs in, granted by the `permissions:` key of the
 *  manifest. Without a grant, the bindings of the class raise a Lua error in the scripts of the pack.
 */
enum struct ExtensionPermission : uint8_t {
	Network,///< The `net` table: hosting, joining and messaging a multiplayer session.
	UserFiles,///< The user folder of the game (`user://`): saves, settings, user prefabs, the mod choices.
	Store,///< The game store: achievements, statistics, cloud files, presence and overlay.
	HostFunctions,///< The functions the game gives to its scripts (`ScriptEngine::registerHostFunction`).
	NativePlugins///< The native plugins the pack carries (`plugins:`), refused unless the game allows them.
};

/// Every permission, in declaration order.
constexpr std::array g_extensionPermissions{ExtensionPermission::Network, ExtensionPermission::UserFiles,
											ExtensionPermission::Store, ExtensionPermission::HostFunctions,
											ExtensionPermission::NativePlugins};

/**
 * @brief
 *  Name of a permission, as a manifest writes it (`network`, `userFiles`, `store`, `hostFunctions`, `nativePlugins`).
 * @param[in] iPermission The permission.
 * @return The name.
 */
[[nodiscard]] OWL_API auto getPermissionName(ExtensionPermission iPermission) -> std::string_view;

/**
 * @brief
 *  Parse the name of a permission (case sensitive).
 * @param[in] iName The name.
 * @return The permission, or nothing for an unknown name.
 */
[[nodiscard]] OWL_API auto parsePermission(std::string_view iName) -> std::optional<ExtensionPermission>;

/**
 * @brief
 *  A set of permissions, one bit each.
 */
struct OWL_API PermissionSet {
	/// One bit per permission, at the index of its value.
	uint8_t bits{0};

	/**
	 * @brief
	 *  Every permission.
	 * @return The full set.
	 */
	[[nodiscard]] static constexpr auto all() -> PermissionSet {
		PermissionSet set;
		for (const auto permission: g_extensionPermissions) set.add(permission);
		return set;
	}

	/**
	 * @brief
	 *  Check whether the set holds a permission.
	 * @param[in] iPermission The permission.
	 * @return True when it does.
	 */
	[[nodiscard]] constexpr auto has(const ExtensionPermission iPermission) const -> bool {
		return (bits & bitOf(iPermission)) != 0;
	}

	/**
	 * @brief
	 *  Add a permission.
	 * @param[in] iPermission The permission.
	 */
	constexpr void add(const ExtensionPermission iPermission) {
		bits = static_cast<uint8_t>(bits | bitOf(iPermission));
	}

	/**
	 * @brief
	 *  Remove a permission.
	 * @param[in] iPermission The permission.
	 */
	constexpr void remove(const ExtensionPermission iPermission) {
		bits = static_cast<uint8_t>(bits & ~bitOf(iPermission));
	}

	/**
	 * @brief
	 *  The permissions of this set that another one does not hold.
	 * @param[in] iOther The permissions taken away.
	 * @return The difference.
	 */
	[[nodiscard]] constexpr auto without(const PermissionSet iOther) const -> PermissionSet {
		return PermissionSet{.bits = static_cast<uint8_t>(bits & ~iOther.bits)};
	}

	/**
	 * @brief
	 *  Check whether the set is empty.
	 * @return True when it holds no permission.
	 */
	[[nodiscard]] constexpr auto isEmpty() const -> bool { return bits == 0; }

	/**
	 * @brief
	 *  The names of the permissions of the set, comma separated, in declaration order (`network, userFiles`).
	 * @return The text; empty for an empty set.
	 */
	[[nodiscard]] auto toString() const -> std::string;

	/**
	 * @brief
	 *  The names of the permissions of the set, in declaration order, as a YAML list writes them.
	 * @return The names.
	 */
	[[nodiscard]] auto getNames() const -> std::vector<std::string>;

	/**
	 * @brief
	 *  Read a set from the names of its permissions; an unknown name is skipped with a warning.
	 * @param[in] iNames The names.
	 * @param[in] iSourceName Where the names come from, for the log.
	 * @return The set.
	 */
	[[nodiscard]] static auto fromNames(const std::vector<std::string>& iNames, std::string_view iSourceName)
			-> PermissionSet;

	/**
	 * @brief
	 *  Equality of two sets.
	 * @param[in] iOther The other set.
	 * @return True when they hold the same permissions.
	 */
	constexpr auto operator==(const PermissionSet& iOther) const -> bool = default;

private:
	/**
	 * @brief
	 *  The bit of a permission in `bits`.
	 * @param[in] iPermission The permission.
	 * @return The bit.
	 */
	[[nodiscard]] static constexpr auto bitOf(const ExtensionPermission iPermission) -> uint8_t {
		return static_cast<uint8_t>(1U << static_cast<uint8_t>(iPermission));
	}
};

}// namespace owl::data::assets::pack
