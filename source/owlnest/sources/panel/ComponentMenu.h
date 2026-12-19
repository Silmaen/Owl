/**
 * @file ComponentMenu.h
 * @author Silmaen
 * @date 18/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace owl::nest::panel {

/**
 * @brief
 *  Where a component sits in the Add Component menu of the inspector.
 */
struct ComponentMenuEntry {
	/// Name of the component, as `Component::name()`.
	std::string_view name;
	/// Category, one of `componentMenuCategories()`.
	std::string_view category;
	/// `gui::icon` glyph drawn before the name.
	const char* glyph = nullptr;
};

/**
 * @brief
 *  A category of the Add Component menu.
 */
struct ComponentMenuCategory {
	/// Name of the category.
	std::string_view name;
	/// `gui::icon` glyph drawn before the name.
	const char* glyph = nullptr;
};

/**
 * @brief
 *  The categories of the Add Component menu, in menu order; the last one holds the components of the game.
 * @return The categories.
 */
[[nodiscard]] auto componentMenuCategories() -> std::span<const ComponentMenuCategory>;

/**
 * @brief
 *  The place of a component in the menu.
 * @param[in] iName Name of the component.
 * @return Its entry; a component of the game, unknown to the engine, is in the last category with a puzzle glyph.
 */
[[nodiscard]] auto componentMenuEntry(std::string_view iName) -> ComponentMenuEntry;

/**
 * @brief
 *  Whether every engine entry of the menu has a category of the menu and a glyph.
 * @return The names of the entries that do not.
 */
[[nodiscard]] auto invalidComponentMenuEntries() -> std::vector<std::string>;

/**
 * @brief
 *  The components of a list the search text of the menu keeps.
 * @param[in] iNames Names of the components that can be added.
 * @param[in] iFilter Search text; every word must be found, in the name or the category, ignoring the case.
 * @return The names kept, in the order of the list.
 */
[[nodiscard]] auto filterComponentMenu(std::span<const std::string> iNames, std::string_view iFilter)
		-> std::vector<std::string>;

/**
 * @brief
 *  Draw the body of the Add Component popup: a search field, then the components by category, or the matching ones
 *  when the field holds text.
 * @param[in] iNames Names of the components that can be added.
 * @param[in,out] ioFilter Search text of the popup.
 * @return The name of the component clicked, or empty.
 */
[[nodiscard]] auto drawComponentMenu(std::span<const std::string> iNames, std::string& ioFilter) -> std::string;

}// namespace owl::nest::panel
