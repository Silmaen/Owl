/**
 * @file ComponentMenu.cpp
 * @author Silmaen
 * @date 18/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "ComponentMenu.h"

#include <gui/IconFont.h>
#include <gui/widgets/Menu.h>
#include <gui/widgets/SearchField.h>
#include <gui/widgets/TreeRow.h>
#include <imgui.h>

#include <algorithm>
#include <array>
#include <format>
#include <tuple>

namespace owl::nest::panel {

namespace {

constexpr std::string_view g_game = "Game";

namespace icon = gui::icon;

const std::array g_categories{
		ComponentMenuCategory{"Rendering", icon::image},
		ComponentMenuCategory{"Lights and Sky", icon::lightbulb},
		ComponentMenuCategory{"Camera", icon::camera},
		ComponentMenuCategory{"Animation", icon::clapperboard},
		ComponentMenuCategory{"Movement", icon::move3d},
		ComponentMenuCategory{"Physics", icon::atom},
		ComponentMenuCategory{"Gameplay", icon::gamepad2},
		ComponentMenuCategory{"Scripting", icon::code},
		ComponentMenuCategory{"AI and Navigation", icon::navigation},
		ComponentMenuCategory{"Audio", icon::volume2},
		ComponentMenuCategory{"World", icon::globe},
		ComponentMenuCategory{"User Interface", icon::layoutDashboard},
		ComponentMenuCategory{"Network", icon::radio},
		ComponentMenuCategory{g_game, icon::puzzle},
};

const std::array g_entries{
		// Rendering.
		ComponentMenuEntry{"Sprite Renderer", "Rendering", icon::image},
		ComponentMenuEntry{"Animated Sprite", "Rendering", icon::film},
		ComponentMenuEntry{"Circle Renderer", "Rendering", icon::circle},
		ComponentMenuEntry{"Mesh Renderer", "Rendering", icon::cuboid},
		ComponentMenuEntry{"Text Renderer", "Rendering", icon::type},
		ComponentMenuEntry{"Background Texture", "Rendering", icon::panelsTopLeft},
		ComponentMenuEntry{"Tilemap", "Rendering", icon::grid3x3},
		ComponentMenuEntry{"Isometric Object", "Rendering", icon::boxes},
		ComponentMenuEntry{"Particle Emitter", "Rendering", icon::sparkles},
		ComponentMenuEntry{"Trail", "Rendering", icon::spline},
		ComponentMenuEntry{"Decal", "Rendering", icon::image},
		ComponentMenuEntry{"Assembly Drawing", "Rendering", icon::boxes},
		ComponentMenuEntry{"Part Look", "Rendering", icon::palette},
		ComponentMenuEntry{"Plasma Glow", "Rendering", icon::rocket},
		ComponentMenuEntry{"Volume", "Rendering", icon::box},
		ComponentMenuEntry{"Polyline", "Rendering", icon::waypoints},
		ComponentMenuEntry{"Renderer Tag", "Rendering", icon::tag},
		ComponentMenuEntry{"Render Target", "Rendering", icon::video},
		ComponentMenuEntry{"Visibility", "Rendering", icon::eye},
		// Lights and sky.
		ComponentMenuEntry{"Light", "Lights and Sky", icon::lightbulb},
		ComponentMenuEntry{"Light 2D", "Lights and Sky", icon::flashlight},
		ComponentMenuEntry{"Light Flicker", "Lights and Sky", icon::zap},
		ComponentMenuEntry{"Star", "Lights and Sky", icon::sun},
		ComponentMenuEntry{"Environment", "Lights and Sky", icon::globe},
		ComponentMenuEntry{"Procedural Sky", "Lights and Sky", icon::sun},
		ComponentMenuEntry{"Day Night Cycle", "Lights and Sky", icon::timer},
		ComponentMenuEntry{"Reflection Probe", "Lights and Sky", icon::circleDot},
		ComponentMenuEntry{"Atmosphere", "Lights and Sky", icon::orbit},
		// Camera.
		ComponentMenuEntry{"Camera", "Camera", icon::camera},
		ComponentMenuEntry{"Fly Camera", "Camera", icon::video},
		ComponentMenuEntry{"Follow Target", "Camera", icon::locate},
		// Animation.
		ComponentMenuEntry{"Animator", "Animation", icon::clapperboard},
		ComponentMenuEntry{"Mesh Sockets", "Animation", icon::plug},
		ComponentMenuEntry{"Socket Attachment", "Animation", icon::link2},
		ComponentMenuEntry{"Sequence Player", "Animation", icon::film},
		// Movement.
		ComponentMenuEntry{"Oscillator", "Movement", icon::repeat},
		ComponentMenuEntry{"Patrol", "Movement", icon::route},
		ComponentMenuEntry{"Spline", "Movement", icon::spline},
		ComponentMenuEntry{"Spline Follower", "Movement", icon::signpost},
		ComponentMenuEntry{"Drift", "Movement", icon::move},
		ComponentMenuEntry{"Spin", "Movement", icon::rotate3d},
		ComponentMenuEntry{"Orbit", "Movement", icon::orbit},
		// Physics.
		ComponentMenuEntry{"Physical body", "Physics", icon::atom},
		ComponentMenuEntry{"Physics Joint", "Physics", icon::link},
		ComponentMenuEntry{"Gravity Source", "Physics", icon::magnet},
		ComponentMenuEntry{"Wheeled Vehicle", "Physics", icon::gauge},
		ComponentMenuEntry{"Character Controller", "Physics", icon::userRound},
		ComponentMenuEntry{"Fluid", "Physics", icon::layers},
		ComponentMenuEntry{"Aero Surface", "Physics", icon::navigation},
		ComponentMenuEntry{"Thermal Part", "Physics", icon::sun},
		ComponentMenuEntry{"Physics Region", "Physics", icon::atom},
		ComponentMenuEntry{"Subspace", "Physics", icon::gauge},
		ComponentMenuEntry{"Simulation LOD", "Physics", icon::layers},
		// Gameplay.
		ComponentMenuEntry{"Player", "Gameplay", icon::user},
		ComponentMenuEntry{"First Person Controller", "Gameplay", icon::footprints},
		ComponentMenuEntry{"Ship Controller", "Gameplay", icon::rocket},
		ComponentMenuEntry{"Voxel Player", "Gameplay", icon::userRound},
		ComponentMenuEntry{"Persistent", "Gameplay", icon::save},
		// Scripting.
		ComponentMenuEntry{"Lua Script", "Scripting", icon::code},
		ComponentMenuEntry{"Native Script", "Scripting", icon::fileCode2},
		ComponentMenuEntry{"Trigger", "Scripting", icon::zap},
		ComponentMenuEntry{"Entity Link", "Scripting", icon::link},
		// AI and navigation.
		ComponentMenuEntry{"Behaviour Tree Agent", "AI and Navigation", icon::workflow},
		ComponentMenuEntry{"Steering Agent", "AI and Navigation", icon::compass},
		ComponentMenuEntry{"Nav Mesh Volume", "AI and Navigation", icon::squareDashed},
		ComponentMenuEntry{"Nav Agent", "AI and Navigation", icon::navigation},
		ComponentMenuEntry{"Nav Obstacle", "AI and Navigation", icon::ban},
		ComponentMenuEntry{"Nav Link", "AI and Navigation", icon::link2},
		ComponentMenuEntry{"Walk Area", "AI and Navigation", icon::squareDashed},
		ComponentMenuEntry{"Walk Agent", "AI and Navigation", icon::footprints},
		ComponentMenuEntry{"Walk Behind", "AI and Navigation", icon::layers},
		// Audio.
		ComponentMenuEntry{"Sound Source", "Audio", icon::volume2},
		ComponentMenuEntry{"Sound Listener", "Audio", icon::audioLines},
		ComponentMenuEntry{"Reverb Zone", "Audio", icon::audioLines},
		ComponentMenuEntry{"Adaptive Music", "Audio", icon::music},
		// World.
		ComponentMenuEntry{"Voxel World", "World", icon::box},
		ComponentMenuEntry{"Raycast Door", "World", icon::doorOpen},
		ComponentMenuEntry{"Raycast PushWall", "World", icon::brickWall},
		ComponentMenuEntry{"Planet", "World", icon::globe},
		ComponentMenuEntry{"Planet River", "World", icon::globe},
		ComponentMenuEntry{"Debris Field", "World", icon::globe},
		ComponentMenuEntry{"Streaming Source", "World", icon::download},
		ComponentMenuEntry{"World Position", "World", icon::locate},
		ComponentMenuEntry{"Frame", "World", icon::orbit},
		ComponentMenuEntry{"Prefab Link", "World", icon::package},
		// User interface.
		ComponentMenuEntry{"Canvas", "User Interface", icon::layoutDashboard},
		ComponentMenuEntry{"UI Rect", "User Interface", icon::square},
		ComponentMenuEntry{"UI Text", "User Interface", icon::type},
		ComponentMenuEntry{"UI Image", "User Interface", icon::image},
		ComponentMenuEntry{"UI Panel", "User Interface", icon::panelsTopLeft},
		ComponentMenuEntry{"UI Button", "User Interface", icon::mousePointerClick},
		ComponentMenuEntry{"UI Checkbox", "User Interface", icon::check},
		ComponentMenuEntry{"UI Dropdown", "User Interface", icon::chevronDown},
		ComponentMenuEntry{"UI Slider", "User Interface", icon::slidersHorizontal},
		ComponentMenuEntry{"UI Progress Bar", "User Interface", icon::percent},
		ComponentMenuEntry{"UI Layout", "User Interface", icon::layoutGrid},
		ComponentMenuEntry{"UI Tool Cursor", "User Interface", icon::mousePointer2},
		ComponentMenuEntry{"UI Tooltip", "User Interface", icon::info},
		ComponentMenuEntry{"UI Window", "User Interface", icon::appWindow},
		ComponentMenuEntry{"UI Focus", "User Interface", icon::focus},
		ComponentMenuEntry{"UI Scroll View", "User Interface", icon::moveVertical},
		ComponentMenuEntry{"UI List", "User Interface", icon::list},
		ComponentMenuEntry{"UI Table", "User Interface", icon::table},
		ComponentMenuEntry{"UI Tree", "User Interface", icon::listTree},
		ComponentMenuEntry{"UI Drag Drop", "User Interface", icon::move},
		ComponentMenuEntry{"UI Plot", "User Interface", icon::trendingUp},
		ComponentMenuEntry{"UI Line", "User Interface", icon::spline},
		ComponentMenuEntry{"HUD Marker", "User Interface", icon::flag},
		// Network.
		ComponentMenuEntry{"Replicated", "Network", icon::radio},
};

}// namespace

auto componentMenuCategories() -> std::span<const ComponentMenuCategory> { return g_categories; }

auto componentMenuEntry(const std::string_view iName) -> ComponentMenuEntry {
	if (const auto* it = std::ranges::find(g_entries, iName, &ComponentMenuEntry::name); it != g_entries.end())
		return *it;
	return {.name = iName, .category = g_game, .glyph = icon::puzzle};
}

auto invalidComponentMenuEntries() -> std::vector<std::string> {
	std::vector<std::string> invalid;
	for (const auto& entry: g_entries) {
		const bool known = std::ranges::contains(g_categories, entry.category, &ComponentMenuCategory::name);
		if (!known || entry.category == g_game || entry.glyph == nullptr)
			invalid.emplace_back(entry.name);
	}
	return invalid;
}

auto filterComponentMenu(const std::span<const std::string> iNames, const std::string_view iFilter)
		-> std::vector<std::string> {
	std::vector<std::string> kept;
	for (const auto& name: iNames)
		if (gui::widgets::matchesFilter(std::format("{} {}", name, componentMenuEntry(name).category), iFilter))
			kept.push_back(name);
	return kept;
}

auto drawComponentMenu(const std::span<const std::string> iNames, std::string& ioFilter) -> std::string {
	if (ImGui::IsWindowAppearing()) {
		ioFilter.clear();
		ImGui::SetKeyboardFocusHere();
	}
	std::ignore = gui::widgets::searchField("##componentSearch", ioFilter, "Search components");
	std::string clicked;
	const auto item = [&](const std::string& iName) -> void {
		if (gui::widgets::menuItem({.glyph = componentMenuEntry(iName).glyph, .label = iName.c_str()}))
			clicked = iName;
	};
	if (!ioFilter.empty()) {
		const auto kept = filterComponentMenu(iNames, ioFilter);
		if (kept.empty())
			ImGui::TextDisabled("No component matches.");
		for (const auto& name: kept) item(name);
		// Enter adds the first match, so a component is added from the keyboard alone.
		if (!kept.empty() && ImGui::IsKeyPressed(ImGuiKey_Enter))
			clicked = kept.front();
		return clicked;
	}
	for (const auto& category: g_categories) {
		const auto count = std::ranges::count_if(iNames, [&](const std::string& iName) -> bool {
			return componentMenuEntry(iName).category == category.name;
		});
		if (count == 0)
			continue;
		const std::string label{category.name};
		const auto trailing = std::format("{}", count);
		ImGui::PushID(label.c_str());
		const auto row = gui::widgets::treeRow(
				"##category",
				{.label = label.c_str(), .glyph = category.glyph, .trailing = trailing.c_str(), .hasChildren = true});
		if (row.open) {
			for (const auto& name: iNames)
				if (componentMenuEntry(name).category == category.name)
					item(name);
			gui::widgets::endTreeRow();
		}
		// A click on the name opens the category too, not only its chevron.
		if (row.clicked)
			ImGui::GetStateStorage()->SetBool(ImGui::GetID("##category"), !row.open);
		ImGui::PopID();
	}
	return clicked;
}

}// namespace owl::nest::panel
