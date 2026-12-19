/**
 * @file ComponentMenu_test.cpp
 * @author Silmaen
 * @date 18/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "panel/ComponentMenu.h"

#include <scene/component/components.h>

#include <gtest/gtest.h>

#include <string>
#include <tuple>
#include <vector>

using owl::nest::panel::componentMenuCategories;
using owl::nest::panel::componentMenuEntry;
using owl::nest::panel::filterComponentMenu;
using owl::nest::panel::invalidComponentMenuEntries;

namespace {

template<typename... Component>
auto optionalComponentNames(const std::tuple<Component...>&) -> std::vector<std::string> {
	std::vector<std::string> names;
	const auto addOne = [&]<typename Comp>() -> void {
		if constexpr (requires { Comp::name(); }) {
			if constexpr (owl::scene::component::traitsOf<Comp>().optional)
				names.emplace_back(Comp::name());
		}
	};
	(..., addOne.template operator()<Component>());
	return names;
}

}// namespace

TEST(ComponentMenu, EveryOptionalEngineComponentHasACategoryAndAnIcon) {
	const auto names = optionalComponentNames(owl::scene::component::EngineComponents{});
	ASSERT_FALSE(names.empty());
	const auto game = componentMenuCategories().back().name;
	for (const auto& name: names) {
		const auto entry = componentMenuEntry(name);
		EXPECT_NE(entry.category, game) << name << " has no category in the Add Component menu";
		EXPECT_NE(entry.glyph, nullptr) << name;
	}
	EXPECT_TRUE(invalidComponentMenuEntries().empty());
}

TEST(ComponentMenu, AGameComponentGoesToTheGameCategory) {
	const auto entry = componentMenuEntry("Health");
	EXPECT_EQ(entry.category, componentMenuCategories().back().name);
	EXPECT_NE(entry.glyph, nullptr);
}

TEST(ComponentMenu, TheSearchMatchesTheNameAndTheCategory) {
	const std::vector<std::string> names{"Sprite Renderer", "Light", "Sound Source", "Raycast Door"};
	EXPECT_EQ(filterComponentMenu(names, "sprite"), std::vector<std::string>{"Sprite Renderer"});
	EXPECT_EQ(filterComponentMenu(names, "audio"), std::vector<std::string>{"Sound Source"});
	EXPECT_EQ(filterComponentMenu(names, "door world"), std::vector<std::string>{"Raycast Door"});
	EXPECT_TRUE(filterComponentMenu(names, "nothing").empty());
	EXPECT_EQ(filterComponentMenu(names, "").size(), names.size());
}
