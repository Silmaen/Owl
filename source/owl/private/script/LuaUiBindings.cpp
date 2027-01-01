/**
 * @file LuaUiBindings.cpp
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "LuaBindingGroups.h"

#include "EntityHandle.h"
#include "LuaBindingHelpers.h"
#include "LuaNetBindings.h"
#include "app/Application.h"
#include "app/EngineContext.h"
#include "core/Core.h"
#include "core/Macros.h"
#include "core/external/lua.h"
#include "core/utils/LookupTable.h"
#include "data/assets/AssetReference.h"
#include "data/assets/AssetSearchPaths.h"
#include "data/assets/pack/ExtensionRegistry.h"
#include "data/assets/pack/ModManager.h"
#include "data/dialogue/DialogueLibrary.h"
#include "data/table/DataTableLibrary.h"
#include "input/ActionFrame.h"
#include "input/Gamepad.h"
#include "input/Input.h"
#include "input/InputFrame.h"
#include "math/RandomStream.h"
#include "math/elementaryFunctions.h"
#include "physics/PhysicCommand.h"
#include "renderer/MeshCache.h"
#include "renderer/Renderer.h"
#include "renderer/RendererIsometricLayer.h"
#include "renderer/RendererParticles.h"
#include "scene/ComponentRegistry.h"
#include "scene/Entity.h"
#include "scene/PrefabSerializer.h"
#include "scene/RegistryAccess.h"
#include "scene/SaveManager.h"
#include "scene/Scene.h"
#include "scene/ScenePicking.h"
#include "scene/ScenePreview.h"
#include "scene/ScreenTransition.h"
#include "scene/ScriptedComponents.h"
#include "scene/SequencePlayback.h"
#include "scene/SettingsManager.h"
#include "scene/TilemapTerrain.h"
#include "scene/UiInputSystem.h"
#include "scene/WorldStreamer.h"
#include "scene/ai/BehaviourTreeInstance.h"
#include "scene/component/UiPlot.h"
#include "scene/component/UiTable.h"
#include "scene/component/UiTree.h"
#include "scene/component/components.h"
#include "scene/nav/NavBake.h"
#include "scene/nav/NavWorld.h"
#include "scene/nav/Pathfinder.h"
#include "scene/nav/WalkQueries.h"
#include "scene/pcg/PcgTilemap.h"
#include "scene/ui/HudLayout.h"
#include "scene/ui/HudLine.h"
#include "scene/ui/HudPopup.h"
#include "script/LuaEngine.h"
#include "script/LuaValues.h"
#include "script/ScriptEngine.h"
#include "sound/Bus.h"
#include "sound/SoundHelper.h"
#include "sound/SoundSystem.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <format>
#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace owl::script {

using namespace detail;

namespace {
auto luaUiFind(lua_State* iState) -> int {
	auto* activeScene = getBoundScene(iState);
	if (activeScene == nullptr) {
		pushInteger(iState, 0);
		return 1;
	}
	const char* name = luaL_checkstring(iState, 1);
	uint64_t found = 0;
	if (const auto hud = activeScene->getHud(); hud)
		found = findByTag(*activeScene, *hud, name);
	if (found == 0)
		found = findByTag(*activeScene, *activeScene, name);
	pushHandle(iState, found);
	return 1;
}

auto luaUiSetText(lua_State* iState) -> int {
	const char* text = luaL_checkstring(iState, 2);
	if (const auto entity = findEntity(iState); entity) {
		if (entity->hasComponent<scene::component::UiText>())
			entity->getComponent<scene::component::UiText>().text = text;
		else if (entity->hasComponent<scene::component::UiCheckbox>())
			entity->getComponent<scene::component::UiCheckbox>().label = text;
		else if (entity->hasComponent<scene::component::Text>())
			entity->getComponent<scene::component::Text>().text = text;
	}
	return 0;
}

auto luaUiGetText(lua_State* iState) -> int {
	if (const auto entity = findEntity(iState); entity && entity->hasComponent<scene::component::UiText>()) {
		lua_pushstring(iState, entity->getComponent<scene::component::UiText>().text.c_str());
		return 1;
	}
	if (const auto entity = findEntity(iState); entity && entity->hasComponent<scene::component::Text>()) {
		lua_pushstring(iState, entity->getComponent<scene::component::Text>().text.c_str());
		return 1;
	}
	lua_pushstring(iState, "");
	return 1;
}

auto luaUiSetVisible(lua_State* iState) -> int {
	if (const auto entity = findEntity(iState); entity && entity->getScene() != nullptr)
		entity->getScene()->setVisible(*entity, lua_toboolean(iState, 2) != 0, false);
	return 0;
}

auto luaUiSetSize(lua_State* iState) -> int {
	const auto width = static_cast<float>(luaL_checknumber(iState, 2));
	const auto height = static_cast<float>(luaL_checknumber(iState, 3));
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::UiRect>()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	entity->getComponent<scene::component::UiRect>().size = {std::max(0.f, width), std::max(0.f, height)};
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaUiSetOffset(lua_State* iState) -> int {
	const auto offsetX = static_cast<float>(luaL_checknumber(iState, 2));
	const auto offsetY = static_cast<float>(luaL_checknumber(iState, 3));
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::UiRect>()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	entity->getComponent<scene::component::UiRect>().anchorOffset = {offsetX, offsetY};
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaUiSetRotation(lua_State* iState) -> int {
	const auto radians = static_cast<float>(luaL_checknumber(iState, 2));
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::UiRect>() || !std::isfinite(radians)) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	entity->getComponent<scene::component::UiRect>().rotation = radians;
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaUiGetRotation(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	lua_pushnumber(iState, entity && entity->hasComponent<scene::component::UiRect>()
								   ? static_cast<double>(entity->getComponent<scene::component::UiRect>().rotation)
								   : 0.0);
	return 1;
}

// A number field of the table at a stack index, or a fallback.
auto numberField(lua_State* iState, const int iTable, const char* iKey, const float iDefault) -> float {
	lua_getfield(iState, iTable, iKey);
	const float value = lua_isnumber(iState, -1) != 0 ? static_cast<float>(lua_tonumber(iState, -1)) : iDefault;
	lua_pop(iState, 1);
	return value;
}

// A boolean field of the table at a stack index, or a fallback.
auto booleanField(lua_State* iState, const int iTable, const char* iKey, const bool iDefault) -> bool {
	lua_getfield(iState, iTable, iKey);
	const bool value = lua_isboolean(iState, -1) ? lua_toboolean(iState, -1) != 0 : iDefault;
	lua_pop(iState, 1);
	return value;
}

// The options of a follow from the table at a stack index (left as they are when there is none).
void readFollowOptions(lua_State* iState, const int iTable, scene::component::UiRect::Follow& ioFollow) {
	if (!lua_istable(iState, iTable))
		return;
	ioFollow.screenOffset = {numberField(iState, iTable, "screen_x", ioFollow.screenOffset.x()),
							 numberField(iState, iTable, "screen_y", ioFollow.screenOffset.y())};
	ioFollow.hideBehind = booleanField(iState, iTable, "hide_behind", ioFollow.hideBehind);
	ioFollow.hideOffscreen = booleanField(iState, iTable, "hide_offscreen", ioFollow.hideOffscreen);
	ioFollow.clampToEdge = booleanField(iState, iTable, "clamp", ioFollow.clampToEdge);
	ioFollow.edgeMargin = numberField(iState, iTable, "margin", ioFollow.edgeMargin);
}

auto luaUiFollow(lua_State* iState) -> int {
	const auto widget = findEntity(iState);
	const auto target = entityAt(iState, 2);
	if (!widget || !target || !widget->hasComponent<scene::component::UiRect>()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	auto& follow = widget->getComponent<scene::component::UiRect>().follow;
	follow.target = scene::component::UiRect::Follow::Target::Entity;
	follow.entity = target->getUUID();
	follow.offset = {static_cast<float>(luaL_optnumber(iState, 3, 0.0)),
					 static_cast<float>(luaL_optnumber(iState, 4, 0.0)),
					 static_cast<float>(luaL_optnumber(iState, 5, 0.0))};
	readFollowOptions(iState, 6, follow);
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaUiFollowPoint(lua_State* iState) -> int {
	const math::vec3 point{static_cast<float>(luaL_checknumber(iState, 2)),
						   static_cast<float>(luaL_checknumber(iState, 3)),
						   static_cast<float>(luaL_checknumber(iState, 4))};
	const auto widget = findEntity(iState);
	if (!widget || !widget->hasComponent<scene::component::UiRect>()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	auto& follow = widget->getComponent<scene::component::UiRect>().follow;
	follow.target = scene::component::UiRect::Follow::Target::Point;
	follow.entity = core::UUID{0};
	follow.offset = point;
	readFollowOptions(iState, 5, follow);
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaUiUnfollow(lua_State* iState) -> int {
	if (const auto widget = findEntity(iState); widget && widget->hasComponent<scene::component::UiRect>())
		widget->getComponent<scene::component::UiRect>().follow.target = scene::component::UiRect::Follow::Target::None;
	return 0;
}

auto lineOf(lua_State* iState) -> scene::component::UiLine* {
	const auto entity = findEntity(iState);
	return entity && entity->hasComponent<scene::component::UiLine>()
				   ? &entity->getComponent<scene::component::UiLine>()
				   : nullptr;
}

// A flat list of points `{x1, y1, x2, y2, ...}` at the top of the stack.
void pushPoints(lua_State* iState, const std::vector<math::vec2>& iPoints) {
	lua_createtable(iState, static_cast<int>(iPoints.size() * 2), 0);
	int index = 0;
	for (const auto& point: iPoints) {
		lua_pushnumber(iState, static_cast<lua_Number>(point.x()));
		lua_rawseti(iState, -2, ++index);
		lua_pushnumber(iState, static_cast<lua_Number>(point.y()));
		lua_rawseti(iState, -2, ++index);
	}
}

auto luaUiSetPoints(lua_State* iState) -> int {
	luaL_checktype(iState, 2, LUA_TTABLE);
	auto* line = lineOf(iState);
	if (line == nullptr) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	line->points.clear();
	const auto count = static_cast<int>(lua_objlen(iState, 2));
	for (int i = 1; i + 1 <= count; i += 2) {
		lua_rawgeti(iState, 2, i);
		lua_rawgeti(iState, 2, i + 1);
		line->points.emplace_back(static_cast<float>(lua_tonumber(iState, -2)),
								  static_cast<float>(lua_tonumber(iState, -1)));
		lua_pop(iState, 2);
	}
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaUiGetPoints(lua_State* iState) -> int {
	const auto* line = lineOf(iState);
	pushPoints(iState, line != nullptr ? line->points : std::vector<math::vec2>{});
	return 1;
}

auto luaUiLineAttach(lua_State* iState) -> int {
	const std::string_view which = luaL_checkstring(iState, 2);
	const auto line = findEntity(iState);
	const auto target = entityAt(iState, 3);
	if (!line || !target || !line->hasComponent<scene::component::UiLine>() || (which != "start" && which != "end")) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	auto& component = line->getComponent<scene::component::UiLine>();
	auto& end = which == "start" ? component.start : component.end;
	using Attach = scene::component::UiLineEnd::Attach;
	// A widget of the same surface is attached by its rectangle, anything else as an entity of the world.
	const bool widget = target->getScene() == line->getScene() && target->hasComponent<scene::component::UiRect>();
	end.target = target->getUUID();
	if (widget) {
		end.attach = Attach::Widget;
		end.anchor = {static_cast<float>(luaL_optnumber(iState, 4, 0.5)),
					  static_cast<float>(luaL_optnumber(iState, 5, 0.5))};
	} else {
		end.attach = Attach::Entity;
		end.offset = {static_cast<float>(luaL_optnumber(iState, 4, 0.0)),
					  static_cast<float>(luaL_optnumber(iState, 5, 0.0)),
					  static_cast<float>(luaL_optnumber(iState, 6, 0.0))};
	}
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaUiLineDetach(lua_State* iState) -> int {
	const std::string_view which = luaL_checkstring(iState, 2);
	if (auto* line = lineOf(iState); line != nullptr) {
		if (which == "start" || which == "both")
			line->start = {};
		if (which == "end" || which == "both")
			line->end = {};
	}
	return 0;
}

auto luaUiGetLinePath(lua_State* iState) -> int {
	auto* activeScene = getBoundScene(iState);
	const auto entity = findEntity(iState);
	if (activeScene == nullptr || !entity || !entity->hasComponent<scene::component::UiLine>()) {
		lua_pushnil(iState);
		return 1;
	}
	auto* surface = entity->getScene();
	auto& layout = surface->getHudLayout();
	if (const auto viewport = activeScene->getViewportSize(); !layout.isComputedFor(viewport))
		layout.compute(*surface, viewport, false, activeScene);
	const auto* node = layout.findNode(static_cast<entt::entity>(*entity));
	const auto path = node != nullptr ? scene::ui::getLinePath(entity->getComponent<scene::component::UiLine>(), *node,
															   *surface, *activeScene, layout)
									  : std::nullopt;
	if (!path) {
		lua_pushnil(iState);
		return 1;
	}
	pushPoints(iState, *path);
	return 1;
}

auto luaUiGetRect(lua_State* iState) -> int {
	auto* activeScene = getBoundScene(iState);
	const auto entity = findEntity(iState);
	if (activeScene == nullptr || !entity || !entity->hasComponent<scene::component::UiRect>()) {
		lua_pushnil(iState);
		return 1;
	}
	auto* surface = entity->getScene();
	auto& layout = surface->getHudLayout();
	if (const auto viewport = activeScene->getViewportSize(); !layout.isComputedFor(viewport))
		layout.compute(*surface, viewport, false, activeScene);
	const auto* node = layout.findNode(static_cast<entt::entity>(*entity));
	if (node == nullptr) {
		lua_pushnil(iState);
		return 1;
	}
	lua_pushnumber(iState, static_cast<lua_Number>(node->bounds.position.x()));
	lua_pushnumber(iState, static_cast<lua_Number>(node->bounds.position.y()));
	lua_pushnumber(iState, static_cast<lua_Number>(node->bounds.size.x()));
	lua_pushnumber(iState, static_cast<lua_Number>(node->bounds.size.y()));
	return 4;
}

auto luaUiSetImage(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	const std::string_view texture = luaL_checkstring(iState, 2);
	if (!entity || !entity->hasComponent<scene::component::UiImage>()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	auto& image = entity->getComponent<scene::component::UiImage>();
	if (texture.empty()) {
		image.texture = nullptr;
		lua_pushboolean(iState, 1);
		return 1;
	}
	// A bare asset path names the texture as the serialized form `nam:` does; a runtime texture names itself.
	const bool runtime = texture.starts_with("runtime://");
	const bool complete = (texture.size() > 4 && texture[3] == ':') || runtime;
	const std::string serialized = complete ? std::string{texture} : std::format("nam:{}", texture);
	// The name of a runtime texture may be given to another one since.
	if (!image.texture || runtime || image.texture->getSerializeString() != serialized)
		if (auto* renderer = rendererOf(iState); renderer != nullptr)
			image.texture = renderer::gpu::Texture2D::createFromSerializedForDeserialize(*renderer, serialized);
	lua_pushboolean(iState, image.texture ? 1 : 0);
	return 1;
}

auto luaUiSetImageFrame(lua_State* iState) -> int {
	const auto frame = checkInteger(iState, 2);
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::UiImage>()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	auto& image = entity->getComponent<scene::component::UiImage>();
	const auto count =
			static_cast<int64_t>(std::max(image.columns, 1u)) * static_cast<int64_t>(std::max(image.rows, 1u));
	image.frame = static_cast<uint32_t>(std::clamp<int64_t>(frame, 0, count - 1));
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaUiGetImageFrame(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	const bool has = entity && entity->hasComponent<scene::component::UiImage>();
	pushInteger(iState, has ? static_cast<int64_t>(entity->getComponent<scene::component::UiImage>().frame) : 0);
	return 1;
}

auto luaUiIsWorldBlocked(lua_State* iState) -> int {
	auto* activeScene = getBoundScene(iState);
	lua_pushboolean(iState,
					activeScene != nullptr && scene::UiInputSystem::isWorldInteractionBlocked(*activeScene) ? 1 : 0);
	return 1;
}

auto luaUiSetProgress(lua_State* iState) -> int {
	if (const auto entity = findEntity(iState); entity && entity->hasComponent<scene::component::UiProgressBar>())
		entity->getComponent<scene::component::UiProgressBar>().value = static_cast<float>(luaL_checknumber(iState, 2));
	return 0;
}

auto luaUiRaiseWindow(lua_State* iState) -> int {
	if (const auto entity = findEntity(iState); entity && entity->hasComponent<scene::component::UiWindow>())
		scene::UiInputSystem::raiseWindow(*entity->getScene(), static_cast<entt::entity>(*entity));
	return 0;
}

auto luaUiSetWindowCollapsed(lua_State* iState) -> int {
	if (const auto entity = findEntity(iState); entity && entity->hasComponent<scene::component::UiWindow>())
		entity->getComponent<scene::component::UiWindow>().collapsed = lua_toboolean(iState, 2) != 0;
	return 0;
}

auto luaUiIsWindowCollapsed(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	lua_pushboolean(iState, entity && entity->hasComponent<scene::component::UiWindow>() &&
											entity->getComponent<scene::component::UiWindow>().collapsed
									? 1
									: 0);
	return 1;
}

auto luaUiSetWindowTitle(lua_State* iState) -> int {
	if (const auto entity = findEntity(iState); entity && entity->hasComponent<scene::component::UiWindow>())
		entity->getComponent<scene::component::UiWindow>().title = luaL_checkstring(iState, 2);
	return 0;
}

// Every widget component of the entity follows the style; true when it holds at least one.
auto luaUiSetStyle(lua_State* iState) -> int {
	const std::string name = luaL_checkstring(iState, 2);
	bool styled = false;
	if (const auto entity = findEntity(iState); entity) {
		const auto setStyle = [&styled]<typename Widget>(Widget* ioWidget, const std::string& iName) -> void {
			if (ioWidget == nullptr)
				return;
			ioWidget->style.name = iName;
			styled = true;
		};
		auto& registry = scene::RegistryAccess::get(*entity->getScene());
		const auto handle = static_cast<entt::entity>(*entity);
		setStyle(registry.try_get<scene::component::UiPanel>(handle), name);
		setStyle(registry.try_get<scene::component::UiButton>(handle), name);
		setStyle(registry.try_get<scene::component::UiText>(handle), name);
		setStyle(registry.try_get<scene::component::UiSlider>(handle), name);
		setStyle(registry.try_get<scene::component::UiCheckbox>(handle), name);
		setStyle(registry.try_get<scene::component::UiDropdown>(handle), name);
		setStyle(registry.try_get<scene::component::UiProgressBar>(handle), name);
		setStyle(registry.try_get<scene::component::UiList>(handle), name);
		setStyle(registry.try_get<scene::component::UiWindow>(handle), name);
	}
	lua_pushboolean(iState, styled ? 1 : 0);
	return 1;
}

// The main colour of every widget of the entity, kept over the style of a HUD theme; true when it has one.
auto luaUiSetColor(lua_State* iState) -> int {
	const math::vec4 color{
			static_cast<float>(luaL_checknumber(iState, 2)), static_cast<float>(luaL_checknumber(iState, 3)),
			static_cast<float>(luaL_checknumber(iState, 4)), static_cast<float>(luaL_optnumber(iState, 5, 1.0))};
	bool colored = false;
	if (const auto entity = findEntity(iState); entity) {
		using scene::component::UiStyleProperty;
		auto& registry = scene::RegistryAccess::get(*entity->getScene());
		const auto handle = static_cast<entt::entity>(*entity);
		const auto paint = [&colored, &color](math::vec4& ioField, scene::component::UiStyleRef* ioStyle,
											  const UiStyleProperty iProperty) -> void {
			ioField = color;
			if (ioStyle != nullptr)
				ioStyle->overrides |= scene::component::styleBit(iProperty);
			colored = true;
		};
		if (auto* text = registry.try_get<scene::component::UiText>(handle); text != nullptr)
			paint(text->color, &text->style, UiStyleProperty::TextColor);
		if (auto* panel = registry.try_get<scene::component::UiPanel>(handle); panel != nullptr)
			paint(panel->backgroundColor, &panel->style, UiStyleProperty::Background);
		if (auto* bar = registry.try_get<scene::component::UiProgressBar>(handle); bar != nullptr)
			paint(bar->fillColor, &bar->style, UiStyleProperty::Accent);
		if (auto* image = registry.try_get<scene::component::UiImage>(handle); image != nullptr)
			paint(image->tint, nullptr, UiStyleProperty::Background);
		if (auto* line = registry.try_get<scene::component::UiLine>(handle); line != nullptr)
			paint(line->color, &line->style, UiStyleProperty::Accent);
	}
	lua_pushboolean(iState, colored ? 1 : 0);
	return 1;
}

auto luaUiSetTooltip(lua_State* iState) -> int {
	if (const auto entity = findEntity(iState); entity && entity->hasComponent<scene::component::UiTooltip>())
		entity->getComponent<scene::component::UiTooltip>().text = luaL_checkstring(iState, 2);
	return 0;
}

auto luaUiSetToolCursor(lua_State* iState) -> int {
	if (const auto entity = findEntity(iState); entity && entity->hasComponent<scene::component::UiToolCursor>())
		entity->getComponent<scene::component::UiToolCursor>().active = lua_toboolean(iState, 2) != 0;
	return 0;
}

auto luaUiGetSliderValue(lua_State* iState) -> int {
	if (const auto entity = findEntity(iState); entity && entity->hasComponent<scene::component::UiSlider>()) {
		lua_pushnumber(iState, static_cast<lua_Number>(entity->getComponent<scene::component::UiSlider>().value));
		return 1;
	}
	lua_pushnumber(iState, 0);
	return 1;
}

auto luaUiSetSliderValue(lua_State* iState) -> int {
	if (const auto entity = findEntity(iState); entity && entity->hasComponent<scene::component::UiSlider>())
		entity->getComponent<scene::component::UiSlider>().value = static_cast<float>(luaL_checknumber(iState, 2));
	return 0;
}

auto luaUiSetChecked(lua_State* iState) -> int {
	const bool checked = lua_toboolean(iState, 2) != 0;
	const auto entity = findEntity(iState);
	const bool applied = entity && scene::UiInputSystem::setChecked(*entity, checked);
	lua_pushboolean(iState, applied ? 1 : 0);
	return 1;
}

auto luaUiIsChecked(lua_State* iState) -> int {
	if (const auto entity = findEntity(iState); entity && entity->hasComponent<scene::component::UiCheckbox>()) {
		lua_pushboolean(iState, entity->getComponent<scene::component::UiCheckbox>().checked ? 1 : 0);
		return 1;
	}
	return 0;
}

auto luaUiGetDropdownIndex(lua_State* iState) -> int {
	int64_t index = 0;
	if (const auto entity = findEntity(iState); entity && entity->hasComponent<scene::component::UiDropdown>())
		index = static_cast<int64_t>(entity->getComponent<scene::component::UiDropdown>().selectedIndex) + 1;
	pushInteger(iState, index);
	return 1;
}

auto luaUiSetDropdownIndex(lua_State* iState) -> int {
	const auto index = static_cast<int64_t>(luaL_checkinteger(iState, 2));
	if (const auto entity = findEntity(iState); entity && entity->hasComponent<scene::component::UiDropdown>()) {
		auto& dropdown = entity->getComponent<scene::component::UiDropdown>();
		const auto count = static_cast<int64_t>(dropdown.options.size());
		dropdown.selectedIndex = index >= 1 && index <= count ? static_cast<int32_t>(index - 1) : -1;
	}
	return 0;
}

auto luaUiSetDropdownOptions(lua_State* iState) -> int {
	luaL_checktype(iState, 2, LUA_TTABLE);
	if (const auto entity = findEntity(iState); entity && entity->hasComponent<scene::component::UiDropdown>()) {
		auto& dropdown = entity->getComponent<scene::component::UiDropdown>();
		dropdown.options.clear();
		const auto count = static_cast<int>(lua_objlen(iState, 2));
		for (int i = 1; i <= count; ++i) {
			lua_rawgeti(iState, 2, i);
			if (lua_isstring(iState, -1) != 0)
				dropdown.options.emplace_back(lua_tostring(iState, -1));
			lua_pop(iState, 1);
		}
		if (dropdown.selectedIndex >= static_cast<int32_t>(dropdown.options.size()))
			dropdown.selectedIndex = -1;
	}
	return 0;
}

// A number of the options table of a menu, or its default.
auto menuOption(lua_State* iState, const int iTable, const char* iName, const float iDefault) -> float {
	if (!lua_istable(iState, iTable))
		return iDefault;
	lua_getfield(iState, iTable, iName);
	const float value = lua_isnumber(iState, -1) != 0 ? static_cast<float>(lua_tonumber(iState, -1)) : iDefault;
	lua_pop(iState, 1);
	return value > 0.f ? value : iDefault;
}

auto readColorTable(lua_State* iState, int iIndex) -> math::vec4;

// A boolean field of a menu row or option table, or its default when the table leaves it out.
auto menuBool(lua_State* iState, const int iTable, const char* iName, const bool iDefault) -> bool {
	lua_getfield(iState, iTable, iName);
	const bool value = lua_isnil(iState, -1) != 0 ? iDefault : lua_toboolean(iState, -1) != 0;
	lua_pop(iState, 1);
	return value;
}

// A colour of the options table of a menu, or its default when the table or the field is missing.
auto menuColor(lua_State* iState, const int iTable, const char* iName, const math::vec4& iDefault) -> math::vec4 {
	if (!lua_istable(iState, iTable))
		return iDefault;
	lua_getfield(iState, iTable, iName);
	if (!lua_istable(iState, -1)) {
		lua_pop(iState, 1);
		return iDefault;
	}
	const auto color = readColorTable(iState, lua_gettop(iState));
	lua_pop(iState, 1);
	return color;
}

constexpr int g_maxMenuDepth = 8;

auto readMenuRows(lua_State* iState, int iIndex, int iDepth) -> std::vector<scene::ui::UiMenuRow>;

// NOLINTBEGIN(misc-no-recursion) the depth is bounded by g_maxMenuDepth

// One row of a menu at an absolute stack index: a string, or a table whose items make a submenu up to the depth limit.
auto readMenuRow(lua_State* iState, const int iIndex, const int iDepth) -> scene::ui::UiMenuRow {
	scene::ui::UiMenuRow row;
	if (!lua_istable(iState, iIndex)) {
		row.text = lua_isstring(iState, iIndex) != 0 ? lua_tostring(iState, iIndex) : "";
		return row;
	}
	lua_getfield(iState, iIndex, "text");
	row.text = lua_isstring(iState, -1) != 0 ? lua_tostring(iState, -1) : "";
	lua_pop(iState, 1);
	lua_getfield(iState, iIndex, "id");
	if (lua_isstring(iState, -1) != 0)
		row.id = lua_tostring(iState, -1);
	lua_pop(iState, 1);
	row.enabled = menuBool(iState, iIndex, "enabled", true);
	lua_getfield(iState, iIndex, "checked");
	if (!lua_isnil(iState, -1))
		row.checked = lua_toboolean(iState, -1) != 0;
	lua_pop(iState, 1);
	row.header = menuBool(iState, iIndex, "header", false);
	row.keepOpen = menuBool(iState, iIndex, "keep_open", false);
	row.width = menuOption(iState, iIndex, "width", 0.f);
	lua_getfield(iState, iIndex, "items");
	if (lua_istable(iState, -1) && iDepth < g_maxMenuDepth)
		row.items = mkShared<std::vector<scene::ui::UiMenuRow>>(readMenuRows(iState, lua_gettop(iState), iDepth + 1));
	lua_pop(iState, 1);
	return row;
}

// Every row of a list at an absolute stack index, in order.
auto readMenuRows(lua_State* iState, const int iIndex, const int iDepth) -> std::vector<scene::ui::UiMenuRow> {
	std::vector<scene::ui::UiMenuRow> rows;
	luaL_checkstack(iState, 4, "menu");
	const auto count = static_cast<int>(lua_objlen(iState, iIndex));
	rows.reserve(static_cast<size_t>(count));
	for (int i = 1; i <= count; ++i) {
		lua_rawgeti(iState, iIndex, i);
		rows.push_back(readMenuRow(iState, lua_gettop(iState), iDepth));
		lua_pop(iState, 1);
	}
	return rows;
}
// NOLINTEND(misc-no-recursion)

auto luaUiOpenMenu(lua_State* iState) -> int {
	luaL_checktype(iState, 1, LUA_TTABLE);
	auto* activeScene = getBoundScene(iState);
	if (activeScene == nullptr || lua_objlen(iState, 1) == 0) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	scene::ui::UiPopup popup;
	scene::ui::setPopupRows(popup, readMenuRows(iState, 1, 0));
	popup.open = true;
	popup.hover = -1;
	popup.fontSize = menuOption(iState, 5, "font_size", 14.f);
	popup.rowHeight = popup.fontSize * 1.7f;
	popup.maxVisible = std::max(1, static_cast<int32_t>(menuOption(iState, 5, "max_visible", 8.f)));
	const auto shown = std::min(static_cast<int32_t>(popup.items.size()), popup.maxVisible);
	const auto& viewport = activeScene->getViewportSize();
	const auto requestedWidth = menuOption(iState, 5, "width", 0.f);
	const float fittedWidth = std::max(popup.fontSize * 14.f, scene::ui::fittedPopupWidth(popup));
	const float rootWidth = viewport.x() == 0 ? fittedWidth : std::min(fittedWidth, static_cast<float>(viewport.x()));
	popup.size = {requestedWidth > 0.f ? requestedWidth : rootWidth, static_cast<float>(shown) * popup.rowHeight};
	const scene::ui::UiPopup defaults;
	popup.backgroundColor = menuColor(iState, 5, "background_color", defaults.backgroundColor);
	popup.hoverColor = menuColor(iState, 5, "hover_color", defaults.hoverColor);
	popup.textColor = menuColor(iState, 5, "text_color", defaults.textColor);
	popup.disabledTextColor = menuColor(iState, 5, "disabled_color", defaults.disabledTextColor);
	popup.headerColor = menuColor(iState, 5, "header_color", defaults.headerColor);
	popup.checkColor = menuColor(iState, 5, "check_color", defaults.checkColor);
	popup.borderColor = menuColor(iState, 5, "border_color", defaults.borderColor);
	const math::vec2 point{static_cast<float>(luaL_checknumber(iState, 2)),
						   static_cast<float>(luaL_checknumber(iState, 3))};
	popup.position =
			viewport.x() == 0 || viewport.y() == 0
					? point
					: scene::ui::placePopup(point, {0.f, 0.f}, popup.size,
											{static_cast<float>(viewport.x()), static_cast<float>(viewport.y())});
	popup.callback = lua_isstring(iState, 4) != 0 ? lua_tostring(iState, 4) : "";
	lua_getglobal(iState, "entity_id");
	popup.caller = getEntityHandleUuid(*activeScene, static_cast<uint64_t>(lua_tointeger(iState, -1)));
	lua_pop(iState, 1);
	activeScene->getUiInputState().popup = std::move(popup);
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaUiCloseMenu(lua_State* iState) -> int {
	if (auto* activeScene = getBoundScene(iState); activeScene != nullptr) {
		auto& popup = activeScene->getUiInputState().popup;
		if (popup.owner == entt::null)
			popup = scene::ui::UiPopup{};
	}
	return 0;
}

auto luaUiIsMenuOpen(lua_State* iState) -> int {
	const auto* activeScene = getBoundScene(iState);
	const bool open = activeScene != nullptr && activeScene->getUiInputState().popup.open &&
					  activeScene->getUiInputState().popup.owner == entt::null;
	lua_pushboolean(iState, open ? 1 : 0);
	return 1;
}

// Whether the list of a drop-down is open: that one when an entity is given, any drop-down otherwise.
auto luaUiIsDropdownOpen(lua_State* iState) -> int {
	const auto* activeScene = getBoundScene(iState);
	bool open = false;
	if (activeScene != nullptr && activeScene->getUiInputState().popup.open &&
		activeScene->getUiInputState().popup.owner != entt::null) {
		const auto& popup = activeScene->getUiInputState().popup;
		if (lua_isnoneornil(iState, 1) != 0) {
			open = true;
		} else if (const auto entity = findEntity(iState); entity) {
			const auto hudHandle = activeScene->getHud();
			const scene::Scene* const surface = popup.ownerInHud && hudHandle ? hudHandle.get() : activeScene;
			open = entity->getScene() == surface && static_cast<entt::entity>(*entity) == popup.owner;
		}
	}
	lua_pushboolean(iState, open ? 1 : 0);
	return 1;
}

auto luaUiSetFocus(lua_State* iState) -> int {
	auto* activeScene = getBoundScene(iState);
	const auto entity = findEntity(iState);
	const bool focused = activeScene != nullptr && entity && scene::UiInputSystem::setFocus(*activeScene, *entity);
	lua_pushboolean(iState, focused ? 1 : 0);
	return 1;
}

auto luaUiGetFocus(lua_State* iState) -> int {
	auto* activeScene = getBoundScene(iState);
	const auto focus = activeScene != nullptr ? scene::UiInputSystem::getFocus(*activeScene) : scene::Entity{};
	pushEntity(iState, focus);
	return 1;
}

auto luaUiSetButtonEnabled(lua_State* iState) -> int {
	if (const auto entity = findEntity(iState); entity && entity->hasComponent<scene::component::UiButton>()) {
		auto& button = entity->getComponent<scene::component::UiButton>();
		button.state = lua_toboolean(iState, 2) != 0 ? scene::component::UiButton::State::Normal
													 : scene::component::UiButton::State::Disabled;
	}
	return 0;
}

auto luaUiScrollGet(lua_State* iState) -> int {
	lua_Number x = 0;
	lua_Number y = 0;
	if (const auto entity = findEntity(iState)) {
		if (entity->hasComponent<scene::component::UiScrollView>()) {
			const auto& offset = entity->getComponent<scene::component::UiScrollView>().scrollOffset;
			x = static_cast<lua_Number>(offset.x());
			y = static_cast<lua_Number>(offset.y());
		} else if (entity->hasComponent<scene::component::UiList>()) {
			y = static_cast<lua_Number>(entity->getComponent<scene::component::UiList>().scrollOffset);
		}
	}
	lua_pushnumber(iState, x);
	lua_pushnumber(iState, y);
	return 2;
}

auto luaUiScrollSet(lua_State* iState) -> int {
	const auto x = static_cast<float>(luaL_checknumber(iState, 2));
	const auto y = static_cast<float>(luaL_checknumber(iState, 3));
	if (const auto entity = findEntity(iState)) {
		if (entity->hasComponent<scene::component::UiScrollView>())
			entity->getComponent<scene::component::UiScrollView>().scrollOffset = {x, y};
		else if (entity->hasComponent<scene::component::UiList>())
			entity->getComponent<scene::component::UiList>().scrollOffset = y;
	}
	return 0;
}

auto luaUiListSetCount(lua_State* iState) -> int {
	const auto count = checkInteger(iState, 2);
	if (const auto entity = findEntity(iState); entity && entity->hasComponent<scene::component::UiList>())
		entity->getComponent<scene::component::UiList>().setCount(static_cast<uint32_t>(std::max<int64_t>(count, 0)));
	return 0;
}

auto luaUiListGetCount(lua_State* iState) -> int {
	int64_t count = 0;
	if (const auto entity = findEntity(iState); entity && entity->hasComponent<scene::component::UiList>())
		count = static_cast<int64_t>(entity->getComponent<scene::component::UiList>().itemCount);
	pushInteger(iState, count);
	return 1;
}

auto luaUiListSetRow(lua_State* iState) -> int {
	const auto index = checkInteger(iState, 2);
	const std::string text = luaL_checkstring(iState, 3);
	const std::string detail = luaL_optstring(iState, 4, "");
	const std::string icon = luaL_optstring(iState, 5, "");
	const auto frame = optInteger(iState, 6, 0);
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::UiList>())
		return 0;
	auto& list = entity->getComponent<scene::component::UiList>();
	if (index < 1 || index > static_cast<int64_t>(list.itemCount))
		return 0;
	list.rows.resize(list.itemCount);
	auto& row = list.rows[static_cast<size_t>(index) - 1];
	row.text = text;
	row.detail = detail;
	scene::component::UiList::setIcon(row, icon, entity->getScene()->getRenderer());
	row.iconFrame = static_cast<uint32_t>(std::max<int64_t>(frame, 0));
	row.iconColor.reset();
	if (lua_istable(iState, 7))
		row.iconColor = readColorTable(iState, 7);
	row.bound = true;
	return 0;
}

auto luaUiListSetIconGrid(lua_State* iState) -> int {
	const auto columns = checkInteger(iState, 2);
	const auto rows = checkInteger(iState, 3);
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::UiList>())
		return 0;
	auto& list = entity->getComponent<scene::component::UiList>();
	list.iconColumns = static_cast<uint32_t>(std::clamp<int64_t>(columns, 1, 256));
	list.iconRows = static_cast<uint32_t>(std::clamp<int64_t>(rows, 1, 256));
	return 0;
}

auto luaUiListInvalidate(lua_State* iState) -> int {
	if (const auto entity = findEntity(iState); entity && entity->hasComponent<scene::component::UiList>())
		entity->getComponent<scene::component::UiList>().invalidateRows();
	return 0;
}

auto luaUiListGetSelected(lua_State* iState) -> int {
	int64_t selected = 0;
	if (const auto entity = findEntity(iState); entity && entity->hasComponent<scene::component::UiList>())
		selected = static_cast<int64_t>(entity->getComponent<scene::component::UiList>().selectedIndex) + 1;
	pushInteger(iState, selected);
	return 1;
}

// The table and the list of an entity holding a `UiTable`.
struct TableTarget {
	scene::component::UiTable* table{nullptr};
	scene::component::UiList* list{nullptr};
};

auto tableOf(lua_State* iState) -> TableTarget {
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::UiTable>() ||
		!entity->hasComponent<scene::component::UiList>())
		return {};
	return {&entity->getComponent<scene::component::UiTable>(), &entity->getComponent<scene::component::UiList>()};
}

// The text of the value at an index: a string as it is, a number as Lua writes it.
auto cellText(lua_State* iState, const int iIndex) -> std::string {
	size_t length = 0;
	const char* text = luaL_tolstring(iState, iIndex, &length);
	std::string result{text, length};
	lua_pop(iState, 1);
	return result;
}

auto luaUiTableSetColumns(lua_State* iState) -> int {
	luaL_checktype(iState, 2, LUA_TTABLE);
	const auto target = tableOf(iState);
	if (target.table == nullptr)
		return 0;
	std::vector<scene::component::UiTableColumn> columns;
	const auto count = static_cast<int>(lua_objlen(iState, 2));
	for (int i = 1; i <= count; ++i) {
		lua_rawgeti(iState, 2, i);
		scene::component::UiTableColumn column;
		if (lua_istable(iState, -1)) {
			lua_getfield(iState, -1, "title");
			column.title = cellText(iState, -1);
			lua_pop(iState, 1);
			lua_getfield(iState, -1, "weight");
			if (lua_isnumber(iState, -1) != 0)
				column.weight = static_cast<float>(lua_tonumber(iState, -1));
			lua_pop(iState, 1);
			lua_getfield(iState, -1, "align");
			if (lua_isstring(iState, -1) != 0) {
				const std::string align = lua_tostring(iState, -1);
				if (align == "right")
					column.alignment = data::fonts::HorizontalAlignment::Right;
				else if (align == "center")
					column.alignment = data::fonts::HorizontalAlignment::Center;
				else
					column.alignment = data::fonts::HorizontalAlignment::Left;
			}
			lua_pop(iState, 1);
			lua_getfield(iState, -1, "sortable");
			if (lua_isboolean(iState, -1) != 0)
				column.sortable = lua_toboolean(iState, -1) != 0;
			lua_pop(iState, 1);
		} else {
			column.title = cellText(iState, -1);
		}
		lua_pop(iState, 1);
		columns.push_back(std::move(column));
	}
	target.table->columns = std::move(columns);
	if (target.table->sortColumn >= static_cast<int32_t>(target.table->columns.size()))
		target.table->sortColumn = -1;
	target.table->rebuild(*target.list);
	return 0;
}

auto luaUiTableSetRows(lua_State* iState) -> int {
	luaL_checktype(iState, 2, LUA_TTABLE);
	const auto target = tableOf(iState);
	if (target.table == nullptr)
		return 0;
	std::vector<std::vector<std::string>> rows;
	const auto count = static_cast<int>(lua_objlen(iState, 2));
	rows.reserve(static_cast<size_t>(count));
	for (int i = 1; i <= count; ++i) {
		lua_rawgeti(iState, 2, i);
		std::vector<std::string> cells;
		if (lua_istable(iState, -1)) {
			const auto width = static_cast<int>(lua_objlen(iState, -1));
			for (int c = 1; c <= width; ++c) {
				lua_rawgeti(iState, -1, c);
				cells.push_back(cellText(iState, -1));
				lua_pop(iState, 1);
			}
		}
		lua_pop(iState, 1);
		rows.push_back(std::move(cells));
	}
	target.table->setRows(std::move(rows), *target.list);
	return 0;
}

auto luaUiTableSetCell(lua_State* iState) -> int {
	const auto row = checkInteger(iState, 2);
	const auto column = checkInteger(iState, 3);
	const std::string text = cellText(iState, 4);
	if (const auto target = tableOf(iState); target.table != nullptr && row >= 1 && column >= 1)
		target.table->setCell(static_cast<size_t>(row) - 1, static_cast<size_t>(column) - 1, text, *target.list);
	return 0;
}

auto luaUiTableGetRow(lua_State* iState) -> int {
	const auto row = checkInteger(iState, 2);
	const auto target = tableOf(iState);
	if (target.table == nullptr || row < 1 || row > static_cast<int64_t>(target.table->rows.size())) {
		lua_pushnil(iState);
		return 1;
	}
	const auto& cells = target.table->rows[static_cast<size_t>(row) - 1];
	lua_createtable(iState, static_cast<int>(cells.size()), 0);
	for (size_t i = 0; i < cells.size(); ++i) {
		lua_pushlstring(iState, cells[i].data(), cells[i].size());
		lua_rawseti(iState, -2, static_cast<int>(i) + 1);
	}
	return 1;
}

auto luaUiTableGetCount(lua_State* iState) -> int {
	const auto target = tableOf(iState);
	pushInteger(iState, target.table != nullptr ? static_cast<int64_t>(target.table->rows.size()) : 0);
	return 1;
}

auto luaUiTableSort(lua_State* iState) -> int {
	const auto column = checkInteger(iState, 2);
	const bool ascending = lua_isnoneornil(iState, 3) != 0 || lua_toboolean(iState, 3) != 0;
	if (const auto target = tableOf(iState); target.table != nullptr)
		target.table->sortBy(static_cast<int32_t>(column) - 1, ascending, *target.list);
	return 0;
}

auto luaUiTableGetSort(lua_State* iState) -> int {
	const auto target = tableOf(iState);
	pushInteger(iState, target.table != nullptr ? static_cast<int64_t>(target.table->sortColumn) + 1 : 0);
	lua_pushboolean(iState, target.table == nullptr || target.table->sortAscending ? 1 : 0);
	return 2;
}

auto luaUiTableSelect(lua_State* iState) -> int {
	const auto row = checkInteger(iState, 2);
	if (const auto target = tableOf(iState); target.table != nullptr)
		target.table->selectRow(row - 1, *target.list);
	return 0;
}

auto luaUiTableGetSelected(lua_State* iState) -> int {
	const auto target = tableOf(iState);
	const auto row = target.table != nullptr ? target.table->getSelectedRow(*target.list) : std::nullopt;
	pushInteger(iState, row ? static_cast<int64_t>(*row) + 1 : 0);
	return 1;
}

// The tree, its list and its scene of an entity holding a `UiTree`.
struct TreeTarget {
	scene::component::UiTree* tree{nullptr};
	scene::component::UiList* list{nullptr};
	scene::Scene* scene{nullptr};
};

auto treeOf(lua_State* iState) -> TreeTarget {
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::UiTree>() ||
		!entity->hasComponent<scene::component::UiList>())
		return {};
	return {&entity->getComponent<scene::component::UiTree>(), &entity->getComponent<scene::component::UiList>(),
			entity->getScene()};
}

// Rebuild the rows of a tree changed from Lua, and lay the HUD out again.
void refreshTree(const TreeTarget& iTarget) {
	iTarget.tree->rebuild(*iTarget.list);
	if (iTarget.scene != nullptr)
		iTarget.scene->getHudLayout().invalidate();
}

// The colour table {r, g, b[, a]} at an absolute stack index, white for the channels it leaves out.
auto readColorTable(lua_State* iState, const int iIndex) -> math::vec4 {
	const auto channel = [&](const int iPosition) -> float {
		lua_rawgeti(iState, iIndex, iPosition);
		const float value = lua_isnumber(iState, -1) != 0 ? static_cast<float>(lua_tonumber(iState, -1)) : 1.f;
		lua_pop(iState, 1);
		return value;
	};
	return {channel(1), channel(2), channel(3), channel(4)};
}

// The texts, icon and colour of a node from a table at an absolute stack index: only the fields the table holds.
void readNodeFields(lua_State* iState, const int iIndex, scene::component::UiTree::Node& ioNode) {
	lua_getfield(iState, iIndex, "text");
	if (lua_isstring(iState, -1) != 0)
		ioNode.text = cellText(iState, -1);
	lua_pop(iState, 1);
	lua_getfield(iState, iIndex, "detail");
	if (lua_isstring(iState, -1) != 0)
		ioNode.detail = cellText(iState, -1);
	lua_pop(iState, 1);
	lua_getfield(iState, iIndex, "icon");
	if (lua_isstring(iState, -1) != 0)
		ioNode.icon = cellText(iState, -1);
	lua_pop(iState, 1);
	lua_getfield(iState, iIndex, "icon_frame");
	if (lua_isnumber(iState, -1) != 0)
		ioNode.iconFrame = static_cast<uint32_t>(std::max<int64_t>(checkInteger(iState, -1), 0));
	lua_pop(iState, 1);
	lua_getfield(iState, iIndex, "icon_color");
	if (lua_istable(iState, -1))
		ioNode.iconColor = readColorTable(iState, lua_gettop(iState));
	else if (lua_isboolean(iState, -1) && lua_toboolean(iState, -1) == 0)
		ioNode.iconColor.reset();
	lua_pop(iState, 1);
	lua_getfield(iState, iIndex, "color");
	if (lua_istable(iState, -1))
		ioNode.color = readColorTable(iState, lua_gettop(iState));
	else if (lua_isboolean(iState, -1) && lua_toboolean(iState, -1) == 0)
		ioNode.color.reset();
	lua_pop(iState, 1);
}

auto luaUiSetTree(lua_State* iState) -> int {
	luaL_checktype(iState, 2, LUA_TTABLE);
	const auto target = treeOf(iState);
	if (target.tree == nullptr)
		return 0;
	std::vector<scene::component::UiTree::Node> nodes;
	const auto count = static_cast<int>(lua_objlen(iState, 2));
	nodes.reserve(static_cast<size_t>(count));
	for (int i = 1; i <= count; ++i) {
		lua_rawgeti(iState, 2, i);
		scene::component::UiTree::Node node;
		if (lua_istable(iState, -1)) {
			readNodeFields(iState, lua_gettop(iState), node);
			lua_getfield(iState, -1, "depth");
			if (lua_isnumber(iState, -1) != 0)
				node.depth = static_cast<int32_t>(
						std::clamp<int64_t>(static_cast<int64_t>(lua_tointeger(iState, -1)), 0, 1024));
			lua_pop(iState, 1);
			lua_getfield(iState, -1, "expanded");
			if (lua_isboolean(iState, -1) != 0)
				node.expanded = lua_toboolean(iState, -1) != 0;
			lua_pop(iState, 1);
		}
		lua_pop(iState, 1);
		nodes.push_back(std::move(node));
	}
	target.tree->nodes = std::move(nodes);
	refreshTree(target);
	return 0;
}

auto luaUiSetTreeNode(lua_State* iState) -> int {
	const auto node = checkInteger(iState, 2);
	luaL_checktype(iState, 3, LUA_TTABLE);
	const auto target = treeOf(iState);
	if (target.tree == nullptr || node < 1 || node > static_cast<int64_t>(target.tree->nodes.size()))
		return 0;
	const auto index = static_cast<size_t>(node) - 1;
	readNodeFields(iState, 3, target.tree->nodes[index]);
	target.tree->updateRow(index, *target.list);
	if (target.scene != nullptr)
		target.scene->getHudLayout().invalidate();
	return 0;
}

auto luaUiTreeSetExpanded(lua_State* iState) -> int {
	const auto node = checkInteger(iState, 2);
	const bool expanded = lua_toboolean(iState, 3) != 0;
	if (const auto target = treeOf(iState); target.tree != nullptr && node >= 1) {
		target.tree->setExpanded(static_cast<size_t>(node) - 1, expanded);
		refreshTree(target);
	}
	return 0;
}

auto luaUiTreeIsExpanded(lua_State* iState) -> int {
	const auto node = checkInteger(iState, 2);
	const auto target = treeOf(iState);
	const bool known = target.tree != nullptr && node >= 1 && static_cast<size_t>(node) <= target.tree->nodes.size();
	const bool expanded = known && target.tree->nodes[static_cast<size_t>(node) - 1].expanded;
	lua_pushboolean(iState, expanded ? 1 : 0);
	return 1;
}

auto luaUiTreeGetSelected(lua_State* iState) -> int {
	const auto target = treeOf(iState);
	int64_t selected = 0;
	if (target.tree != nullptr && target.list->selectedIndex >= 0) {
		if (const auto node = target.tree->nodeOfRow(static_cast<size_t>(target.list->selectedIndex)); node)
			selected = static_cast<int64_t>(*node) + 1;
	}
	pushInteger(iState, selected);
	return 1;
}

auto luaUiTreeSetSelected(lua_State* iState) -> int {
	const auto node = checkInteger(iState, 2);
	const auto target = treeOf(iState);
	if (target.tree == nullptr)
		return 0;
	if (node < 1 || static_cast<size_t>(node) > target.tree->nodes.size()) {
		target.list->select(-1);
		return 0;
	}
	const auto index = static_cast<size_t>(node) - 1;
	target.tree->reveal(index);
	refreshTree(target);
	if (const auto row = target.tree->rowOfNode(index); row)
		target.list->select(static_cast<int64_t>(*row));
	else
		target.list->select(-1);
	return 0;
}

auto plotOf(lua_State* iState) -> scene::component::UiPlot* {
	const auto entity = findEntity(iState);
	return entity && entity->hasComponent<scene::component::UiPlot>()
				   ? &entity->getComponent<scene::component::UiPlot>()
				   : nullptr;
}

auto luaUiPlotAddSeries(lua_State* iState) -> int {
	const std::string name = luaL_optstring(iState, 2, "");
	const math::vec4 color{
			static_cast<float>(luaL_optnumber(iState, 3, 0.4)), static_cast<float>(luaL_optnumber(iState, 4, 0.8)),
			static_cast<float>(luaL_optnumber(iState, 5, 1.0)), static_cast<float>(luaL_optnumber(iState, 6, 1.0))};
	auto* plot = plotOf(iState);
	pushInteger(iState, plot != nullptr ? static_cast<int64_t>(plot->addSeries(name, color)) + 1 : 0);
	return 1;
}

auto luaUiPlotSetPoints(lua_State* iState) -> int {
	const auto series = checkInteger(iState, 2);
	luaL_checktype(iState, 3, LUA_TTABLE);
	auto* plot = plotOf(iState);
	if (plot == nullptr || series < 1)
		return 0;
	std::vector<math::vec2> points;
	const auto count = static_cast<int>(lua_objlen(iState, 3));
	for (int i = 1; i + 1 <= count; i += 2) {
		lua_rawgeti(iState, 3, i);
		lua_rawgeti(iState, 3, i + 1);
		points.emplace_back(static_cast<float>(lua_tonumber(iState, -2)), static_cast<float>(lua_tonumber(iState, -1)));
		lua_pop(iState, 2);
	}
	plot->setPoints(static_cast<size_t>(series) - 1, std::move(points));
	return 0;
}

auto luaUiPlotAddPoint(lua_State* iState) -> int {
	const auto series = checkInteger(iState, 2);
	const auto pointX = static_cast<float>(luaL_checknumber(iState, 3));
	const auto pointY = static_cast<float>(luaL_checknumber(iState, 4));
	if (auto* plot = plotOf(iState); plot != nullptr && series >= 1)
		plot->addPoint(static_cast<size_t>(series) - 1, {pointX, pointY});
	return 0;
}

auto luaUiPlotClear(lua_State* iState) -> int {
	if (auto* plot = plotOf(iState); plot != nullptr)
		plot->series.clear();
	return 0;
}

auto luaUiPlotSetRange(lua_State* iState) -> int {
	const auto xMin = static_cast<float>(luaL_checknumber(iState, 2));
	const auto xMax = static_cast<float>(luaL_checknumber(iState, 3));
	const auto yMin = static_cast<float>(luaL_checknumber(iState, 4));
	const auto yMax = static_cast<float>(luaL_checknumber(iState, 5));
	if (auto* plot = plotOf(iState); plot != nullptr) {
		plot->autoRange = false;
		plot->xRange = {xMin, xMax};
		plot->yRange = {yMin, yMax};
	}
	return 0;
}

auto luaUiPlotSetAutoRange(lua_State* iState) -> int {
	if (auto* plot = plotOf(iState); plot != nullptr)
		plot->autoRange = lua_isnoneornil(iState, 2) != 0 || lua_toboolean(iState, 2) != 0;
	return 0;
}

auto luaUiPlotGetRange(lua_State* iState) -> int {
	const auto* plot = plotOf(iState);
	const auto range = plot != nullptr ? plot->getRange() : std::array<float, 4>{0.f, 1.f, 0.f, 1.f};
	for (const float value: range) lua_pushnumber(iState, static_cast<lua_Number>(value));
	return 4;
}

auto luaUiPlotGetCount(lua_State* iState) -> int {
	const auto series = checkInteger(iState, 2);
	const auto* plot = plotOf(iState);
	size_t count = 0;
	if (plot != nullptr && series >= 1 && static_cast<size_t>(series) <= plot->series.size())
		count = plot->series[static_cast<size_t>(series) - 1].points.size();
	pushInteger(iState, static_cast<int64_t>(count));
	return 1;
}

auto luaUiSetImagePreview(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	auto* activeScene = getBoundScene(iState);
	if (!entity || activeScene == nullptr || !entity->hasComponent<scene::component::UiImage>()) {
		lua_pushnil(iState);
		return 1;
	}
	auto& image = entity->getComponent<scene::component::UiImage>();
	image.previewSource = luaL_optstring(iState, 2, "");
	image.previewPitch = static_cast<float>(luaL_optnumber(iState, 3, static_cast<double>(image.previewPitch)));
	image.previewYaw = static_cast<float>(luaL_optnumber(iState, 4, static_cast<double>(image.previewYaw)));
	const auto name = scene::updateImagePreview(*activeScene, *entity);
	if (name.empty())
		lua_pushnil(iState);
	else
		lua_pushlstring(iState, name.data(), name.size());
	return 1;
}

auto luaUiIsDragging(lua_State* iState) -> int {
	const auto* activeScene = getBoundScene(iState);
	const bool active = activeScene != nullptr && activeScene->getUiInputState().dragDropActive;
	lua_pushboolean(iState, active ? 1 : 0);
	const std::string payload = active ? activeScene->getUiInputState().dragDropPayload : std::string{};
	lua_pushlstring(iState, payload.data(), payload.size());
	return 2;
}

auto luaUiDragCancel(lua_State* iState) -> int {
	if (auto* activeScene = getBoundScene(iState); activeScene != nullptr) {
		auto& state = activeScene->getUiInputState();
		state.dragDropActive = false;
		state.dragDropPending = false;
		state.dragDropSource = entt::null;
		state.dragDropRow = -1;
	}
	return 0;
}

auto luaUiListSetSelected(lua_State* iState) -> int {
	const auto index = checkInteger(iState, 2);
	if (const auto entity = findEntity(iState); entity && entity->hasComponent<scene::component::UiList>())
		entity->getComponent<scene::component::UiList>().select(index - 1);
	return 0;
}

auto luaUiListGetVisible(lua_State* iState) -> int {
	int64_t first = 0;
	int64_t last = 0;
	if (const auto entity = findEntity(iState); entity && entity->hasComponent<scene::component::UiList>()) {
		const auto& layout = entity->getScene()->getHudLayout();
		if (const auto* node = layout.findNode(static_cast<entt::entity>(*entity));
			node != nullptr && node->scroll != scene::ui::HudNode::noParent) {
			const auto& scroll = layout.getScrolls()[node->scroll];
			const auto [begin, end] = scene::ui::visibleRows(scroll.offset.y(), scroll.geometry.viewport.size.y(),
															 scroll.rowHeight, scroll.rowSpacing, scroll.rowCount);
			if (end > begin) {
				first = static_cast<int64_t>(begin) + 1;
				last = static_cast<int64_t>(end);
			}
		}
	}
	pushInteger(iState, first);
	pushInteger(iState, last);
	return 2;
}

auto luaUiTransitionFadeIn(lua_State* iState) -> int {
	const auto duration = static_cast<float>(luaL_checknumber(iState, 1));
	if (auto* transition = transitionOf(iState); transition != nullptr)
		transition->start(scene::ScreenTransition::Type::FadeIn, duration);
	return 0;
}

auto luaUiTransitionFadeOut(lua_State* iState) -> int {
	const auto duration = static_cast<float>(luaL_checknumber(iState, 1));
	if (auto* transition = transitionOf(iState); transition != nullptr)
		transition->start(scene::ScreenTransition::Type::FadeOut, duration);
	return 0;
}

auto luaUiIsTransitionActive(lua_State* iState) -> int {
	const auto* transition = transitionOf(iState);
	lua_pushboolean(iState, transition != nullptr && transition->isActive() ? 1 : 0);
	return 1;
}

auto luaUiShowSubtitle(lua_State* iState) -> int {
	const char* text = luaL_checkstring(iState, 1);
	const auto seconds = static_cast<float>(luaL_optnumber(iState, 2, 3.0));
	if (auto* boundScene = getBoundScene(iState); boundScene != nullptr)
		boundScene->getSubtitles().show(text, seconds);
	return 0;
}

auto luaUiClearSubtitles(lua_State* iState) -> int {
	if (auto* boundScene = getBoundScene(iState); boundScene != nullptr)
		boundScene->getSubtitles().clear();
	return 0;
}

auto luaUiIsMouseOverUi(lua_State* iState) -> int {
	const auto* boundScene = getBoundScene(iState);
	lua_pushboolean(iState, boundScene != nullptr && scene::UiInputSystem::isUIConsuming(*boundScene) ? 1 : 0);
	return 1;
}

auto luaUiTransitionPlay(lua_State* iState) -> int {
	const std::string_view typeName = luaL_checkstring(iState, 1);
	const auto duration = static_cast<float>(luaL_checknumber(iState, 2));
	math::vec4 color{0.f, 0.f, 0.f, 1.f};
	const int top = lua_gettop(iState);
	if (top >= 6) {
		color = math::vec4{
				static_cast<float>(luaL_checknumber(iState, 3)), static_cast<float>(luaL_checknumber(iState, 4)),
				static_cast<float>(luaL_checknumber(iState, 5)), static_cast<float>(luaL_checknumber(iState, 6))};
	} else if (top >= 5) {
		color = math::vec4{static_cast<float>(luaL_checknumber(iState, 3)),
						   static_cast<float>(luaL_checknumber(iState, 4)),
						   static_cast<float>(luaL_checknumber(iState, 5)), 1.f};
	}
	const auto type = parseTransitionType(typeName);
	if (type == scene::ScreenTransition::Type::None) {
		OWL_CORE_WARN("Lua: Unknown transition type '{}' in ui.transition_play.", typeName)
		return 0;
	}
	if (auto* transition = transitionOf(iState); transition != nullptr)
		transition->play(type, duration, color);
	return 0;
}

using enum LuaType;

}// namespace

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wmissing-designated-field-initializers")
OWL_DIAG_DISABLE_GCC("-Wmissing-field-initializers")
void appendUiBindings(std::vector<LuaBinding>& ioBindings) {
	const LuaValue entityId{.name = "entity_id", .type = Entity};
	const LuaValue optionalEntityId{.name = "entity_id", .type = Entity, .optional = true};
	// clang-format off
	std::vector<LuaBinding> bindings{
		{.table = "ui", .name = "find", .function = guarded<luaUiFind>,
		 .description = "First widget with this tag, searched in the scene's HUD asset then in the scene (0 when none); "
						"cache the result.",
		 .params = {{"name", String}}, .returns = {{"entity_id", Entity}}},
		{.table = "ui", .name = "set_text", .function = guarded<luaUiSetText>,
		 .description = "Set the text of a `UiText`, the label of a `UiCheckbox`, or of a `TextRenderer` of the world "
						"(a label, a price).",
		 .params = {entityId, {"text", String}}},
		{.table = "ui", .name = "get_text", .function = guarded<luaUiGetText>,
		 .description = "Text of a `UiText` or of a `TextRenderer`.", .params = {entityId},
		 .returns = {{"text", String}}},
		{.table = "ui", .name = "set_visible", .function = guarded<luaUiSetVisible>,
		 .description = "Show or hide the entity in the game.", .params = {entityId, {"visible", Boolean}}},
		{.table = "ui", .name = "set_size", .function = guarded<luaUiSetSize>,
		 .description = "Resize the `UiRect` of a widget, in the units of its size (screen heights, shares of its parent, "
						"pixels): a card fitted to its lines; false when the entity has no `UiRect`.",
		 .params = {entityId, {"width", Number}, {"height", Number}}, .returns = {{"done", Boolean}}},
		{.table = "ui", .name = "set_offset", .function = guarded<luaUiSetOffset>,
		 .description = "Move the `UiRect` of a widget: the offset of its pivot from its anchor, in the units of its "
						"offset (screen heights, shares of its parent, pixels; Y down), a sight following the mouse; "
						"false when the entity has no `UiRect`.",
		 .params = {entityId, {"x", Number}, {"y", Number}},
		 .returns = {{"done", Boolean}}},
		{.table = "ui", .name = "set_rotation", .function = guarded<luaUiSetRotation>,
		 .description = "Turn the `UiRect` of a widget about its pivot, in radians counter-clockwise, its children "
						"with it: a compass needle, a dial; clicks follow the turned shape. False when the entity has "
						"no `UiRect`.",
		 .params = {entityId, {"radians", Number}}, .returns = {{"done", Boolean}}},
		{.table = "ui", .name = "get_rotation", .function = guarded<luaUiGetRotation>,
		 .description = "Turn of the `UiRect` of a widget about its pivot, in radians (0 without a `UiRect`).",
		 .params = {entityId}, .returns = {{"radians", Number}}},
		{.table = "ui", .name = "get_rect", .function = guarded<luaUiGetRect>,
		 .description = "Rectangle of a widget as the HUD lays it out, in pixels of the viewport from its top left (an "
						"arrow aimed at a button at any interface size); nil when it is hidden or has no `UiRect`.",
		 .params = {entityId},
		 .returns = {{"x", Number}, {"y", Number}, {"width", Number}, {"height", Number}}},
		{.table = "ui", .name = "follow", .function = guarded<luaUiFollow>,
		 .description = "Pin a widget to an entity of the world: every frame its pivot goes where the frame draws the "
						"point `ox`, `oy`, `oz` of the entity's frame (interpolated poses, floating origin), without "
						"shaking. `options`: `screen_x`, `screen_y` (reference pixels from the point to the pivot, Y "
						"down), `hide_behind` (true), `hide_offscreen`, `clamp` (keep it on the screen edge towards the "
						"entity), `margin` (from the border when clamped). False when the widget has no `UiRect`.",
		 .params = {entityId, {"target", Entity}, {"ox", Number, true}, {"oy", Number, true}, {"oz", Number, true},
					{"options", Table, true}},
		 .returns = {{"done", Boolean}}},
		{.table = "ui", .name = "follow_point", .function = guarded<luaUiFollowPoint>,
		 .description = "Pin a widget to a point in scene coordinates (relative to `scene.get_world_origin`), as `ui.follow` with "
						"the same `options`.",
		 .params = {entityId, {"x", Number}, {"y", Number}, {"z", Number}, {"options", Table, true}},
		 .returns = {{"done", Boolean}}},
		{.table = "ui", .name = "unfollow", .function = guarded<luaUiUnfollow>,
		 .description = "Stop pinning a widget: its anchors place it again.", .params = {entityId}},
		{.table = "ui", .name = "set_points", .function = guarded<luaUiSetPoints>,
		 .description = "Replace the points of a `UiLine` with a flat list `{x1, y1, x2, y2, ...}`, in reference pixels "
						"from the top left of its `UiRect` (fractions of its size when the line is `normalized`); false "
						"when the entity has no `UiLine`.",
		 .params = {entityId, {"points", Table}}, .returns = {{"done", Boolean}}},
		{.table = "ui", .name = "get_points", .function = guarded<luaUiGetPoints>,
		 .description = "Points of a `UiLine`, a flat list `{x1, y1, ...}` (empty without a line).",
		 .params = {entityId}, .returns = {{"points", Table}}},
		{.table = "ui", .name = "line_attach", .function = guarded<luaUiLineAttach>,
		 .description = "Attach the `start` or `end` of a `UiLine` to a widget of its HUD (a point `a`, `b` of its "
						"rectangle, its centre by default) or to an entity of the world (a point `a`, `b`, `c` of its "
						"frame): the end follows it every frame, a leader line from a window to a part needs no script.",
		 .params = {entityId, {"side", String}, {"target", Entity}, {"a", Number, true}, {"b", Number, true},
					{"c", Number, true}},
		 .returns = {{"done", Boolean}}},
		{.table = "ui", .name = "line_detach", .function = guarded<luaUiLineDetach>,
		 .description = "Free the `start`, `end` or `both` ends of a `UiLine`: its own points draw them again.",
		 .params = {entityId, {"side", String}}},
		{.table = "ui", .name = "get_line_path", .function = guarded<luaUiGetLinePath>,
		 .description = "Points a `UiLine` draws, in viewport pixels (its ends where they are attached), a flat list; "
						"nil when the line is hidden or an attached end cannot be placed.",
		 .params = {entityId}, .returns = {{"path", Table}}},
		{.table = "ui", .name = "set_image", .function = blocking<luaUiSetImage>,
		 .description = "Show a texture asset in a `UiImage` (an empty path clears it); false when the entity has no "
						"`UiImage` or the texture cannot be loaded.",
		 .params = {entityId, {"texture_path", String}}, .returns = {{"done", Boolean}}},
		{.table = "ui", .name = "set_image_frame", .function = guarded<luaUiSetImageFrame>,
		 .description = "Show one frame of the sprite sheet of a `UiImage` (its columns x rows grid, row-major from the "
						"top left, 0-based, clamped).",
		 .params = {entityId, {"frame", Integer}}, .returns = {{"done", Boolean}}},
		{.table = "ui", .name = "get_image_frame", .function = guarded<luaUiGetImageFrame>,
		 .description = "Frame a `UiImage` shows (0 when it has none).", .params = {entityId},
		 .returns = {{"frame", Integer}}},
		{.table = "ui", .name = "is_world_blocked", .function = guarded<luaUiIsWorldBlocked>,
		 .description = "Whether a shown `UiWindow` (pause menu, inventory) holds the world interactions back this "
						"frame: a script ignores its world clicks while it is true.",
		 .returns = {{"blocked", Boolean}}},
		{.table = "ui", .name = "set_progress", .function = guarded<luaUiSetProgress>,
		 .description = "Set the value of a `UiProgressBar` (0 to 1).", .params = {entityId, {"value", Number}}},
		{.table = "ui", .name = "raise_window", .function = guarded<luaUiRaiseWindow>,
		 .description = "Draw a `UiWindow` over its siblings (a click on it does the same).", .params = {entityId}},
		{.table = "ui", .name = "set_window_collapsed", .function = guarded<luaUiSetWindowCollapsed>,
		 .description = "Fold a `UiWindow` to its title bar, or open it again.",
		 .params = {entityId, {"collapsed", Boolean}}},
		{.table = "ui", .name = "is_window_collapsed", .function = guarded<luaUiIsWindowCollapsed>,
		 .description = "Whether a `UiWindow` is folded to its title bar.", .params = {entityId},
		 .returns = {{"collapsed", Boolean}}},
		{.table = "ui", .name = "set_window_title", .function = guarded<luaUiSetWindowTitle>,
		 .description = "Set the title of a `UiWindow`.", .params = {entityId, {"title", String}}},
		{.table = "ui", .name = "set_style", .function = guarded<luaUiSetStyle>,
		 .description = "Make every widget of an entity follow a style of the HUD theme (empty: none); false when the "
						"entity has no widget. The style applies from the next frame, its overrides kept.",
		 .params = {entityId, {"style", String}}, .returns = {{"styled", Boolean}}},
		{.table = "ui", .name = "set_color", .function = guarded<luaUiSetColor>,
		 .description = "Set the main colour of every widget of an entity (`UiText` colour, `UiPanel` background, "
						"`UiProgressBar` fill, `UiImage` tint), components 0 to 1, alpha 1 when left out; the colour "
						"stays over the style of a HUD theme. False when the entity has none of these widgets.",
		 .params = {entityId, {"r", Number}, {"g", Number}, {"b", Number}, {"a", Number, true}},
		 .returns = {{"colored", Boolean}}},
		{.table = "ui", .name = "set_tooltip", .function = guarded<luaUiSetTooltip>,
		 .description = "Set the text of a `UiTooltip`.", .params = {entityId, {"text", String}}},
		{.table = "ui", .name = "set_tool_cursor", .function = guarded<luaUiSetToolCursor>,
		 .description = "Show or hide a `UiToolCursor`, the sprite following the mouse over the HUD.",
		 .params = {entityId, {"active", Boolean}}},
		{.table = "ui", .name = "get_slider_value", .function = guarded<luaUiGetSliderValue>,
		 .description = "Value of a `UiSlider`.", .params = {entityId}, .returns = {{"value", Number}}},
		{.table = "ui", .name = "set_slider_value", .function = guarded<luaUiSetSliderValue>,
		 .description = "Set the value of a `UiSlider`.", .params = {entityId, {"value", Number}}},
		{.table = "ui", .name = "set_checked", .function = guarded<luaUiSetChecked>,
		 .description = "Check or uncheck a `UiCheckbox`; checking a radio button unchecks the others of its group. "
						"The callback does not run.",
		 .params = {entityId, {"checked", Boolean}}, .returns = {{"applied", Boolean}}},
		{.table = "ui", .name = "is_checked", .function = guarded<luaUiIsChecked>,
		 .description = "Whether a `UiCheckbox` is checked (nothing when the entity has no `UiCheckbox`).",
		 .params = {entityId}, .returns = {{"checked", Boolean}}},
		{.table = "ui", .name = "get_dropdown_index", .function = guarded<luaUiGetDropdownIndex>,
		 .description = "Selected option of a `UiDropdown`, 1-based (0 for none).", .params = {entityId},
		 .returns = {{"index", Integer}}},
		{.table = "ui", .name = "set_dropdown_index", .function = guarded<luaUiSetDropdownIndex>,
		 .description = "Select an option of a `UiDropdown`, 1-based (0 or out of range for none). Its callback does "
						"not run.",
		 .params = {entityId, {"index", Integer}}},
		{.table = "ui", .name = "set_dropdown_options", .function = guarded<luaUiSetDropdownOptions>,
		 .description = "Replace the options of a `UiDropdown` with a list of strings; a selection past the end is "
						"dropped.",
		 .params = {entityId, {"options", Table}}},
		{.table = "ui", .name = "open_menu", .function = guarded<luaUiOpenMenu>,
		 .description = "Open a menu at a point of the viewport, in pixels from the top left. Its items are strings or "
						"`{text = ..., id = ..., enabled = ..., checked = ..., header = ..., keep_open = ..., width = ..., "
						"items = ...}` tables; `items` is a submenu, nested up to 8 levels, as wide as `width` (pixels) "
						"or, without it, as wide as its rows, and a `header` row is a title that is not chosen. "
						"Choosing an enabled row closes the menu, unless `keep_open`, and calls the Lua function "
						"named `callback`, which reads `_menu_index` (1 based), `_menu_text`, `_menu_id` (empty when none), "
						"`_menu_path` (1 based rows from the root, like \"2.3\") and `_menu_checked`. A `checked` row "
						"toggles when chosen. The menu stays inside the viewport; opening one replaces the open popup. "
						"`options` may hold `width` (pixels; without it the menu is as wide as its rows and at least 14 "
						"font sizes), `font_size` (pixels), `max_visible` (rows shown before it scrolls) "
						"and the colours `background_color`, `hover_color`, `text_color`, `disabled_color`, "
						"`header_color`, `check_color`, `border_color` (`{r, g, b[, a]}`).",
		 .params = {{"items", Table}, {"x", Number}, {"y", Number}, {"callback", String, true}, {"options", Table, true}},
		 .returns = {{"opened", Boolean}}},
		{.table = "ui", .name = "close_menu", .function = guarded<luaUiCloseMenu>,
		 .description = "Close the menu opened by `ui.open_menu`, without choosing anything. A drop-down list is left "
						"open."},
		{.table = "ui", .name = "is_menu_open", .function = guarded<luaUiIsMenuOpen>,
		 .description = "Whether a menu opened by `ui.open_menu` is open.", .returns = {{"open", Boolean}}},
		{.table = "ui", .name = "is_dropdown_open", .function = guarded<luaUiIsDropdownOpen>,
		 .description = "Whether the list of a `UiDropdown` is open, given its entity; without one, whether the list of "
						"any drop-down is open.",
		 .params = {optionalEntityId}, .returns = {{"open", Boolean}}},
		{.table = "ui", .name = "set_focus", .function = guarded<luaUiSetFocus>,
		 .description = "Give the keyboard and gamepad focus to a `UiButton`, a `UiSlider`, a `UiCheckbox` or a "
						"`UiDropdown` and show it (false when the widget cannot take it); its `UiFocus` callback runs.",
		 .params = {entityId}, .returns = {{"focused", Boolean}}},
		{.table = "ui", .name = "get_focus", .function = guarded<luaUiGetFocus>,
		 .description = "Widget holding the keyboard and gamepad focus (0 when none).",
		 .returns = {{"entity_id", Entity}}},
		{.table = "ui", .name = "set_button_enabled", .function = guarded<luaUiSetButtonEnabled>,
		 .description = "Enable or disable a `UiButton`.", .params = {entityId, {"enabled", Boolean}}},
		{.table = "ui", .name = "scroll_get", .function = guarded<luaUiScrollGet>,
		 .description = "Scroll offset of a `UiScrollView` (a `UiList` has `y` only), in reference pixels from the top "
						"left of the content.",
		 .params = {entityId}, .returns = {{"x", Number}, {"y", Number}}},
		{.table = "ui", .name = "scroll_set", .function = guarded<luaUiScrollSet>,
		 .description = "Scroll a `UiScrollView` or a `UiList` to an offset, in reference pixels; it is kept inside the "
						"content when the HUD is laid out.",
		 .params = {entityId, {"x", Number}, {"y", Number}}},
		{.table = "ui", .name = "list_set_count", .function = guarded<luaUiListSetCount>,
		 .description = "Set the number of rows of a `UiList`; the rows kept stay filled, a selection past the end is "
						"dropped.",
		 .params = {entityId, {"count", Integer}}},
		{.table = "ui", .name = "list_get_count", .function = guarded<luaUiListGetCount>,
		 .description = "Number of rows of a `UiList`.", .params = {entityId}, .returns = {{"count", Integer}}},
		{.table = "ui", .name = "list_set_row", .function = guarded<luaUiListSetRow>,
		 .description = "Fill a row of a `UiList` (1-based): its text, a right-aligned detail, an icon texture path, the "
						"frame of the icon in the sheet grid of the list (`icon_frame`, 0 based) and the colour that "
						"multiplies the icon (`icon_color`, `{r, g, b[, a]}`, white when absent or `false`). Only the "
						"rows in view need it, from the list's `onBindCallback` (reads `_row_index`).",
		 .params = {entityId, {"index", Integer}, {"text", String}, {"detail", String, true}, {"icon", String, true},
					{"icon_frame", Integer, true}, {"icon_color", Any, true}}},
		{.table = "ui", .name = "list_set_icon_grid", .function = guarded<luaUiListSetIconGrid>,
		 .description = "Set the sprite sheet grid the icons of a `UiList` are cut from: `columns` by `rows` cells, "
						"numbered row-major from the top left (1 by 1 shows the whole texture).",
		 .params = {entityId, {"columns", Integer}, {"rows", Integer}}},
		{.table = "ui", .name = "list_invalidate", .function = guarded<luaUiListInvalidate>,
		 .description = "Forget what the rows of a `UiList` show: the ones in view are bound again.",
		 .params = {entityId}},
		{.table = "ui", .name = "list_get_selected", .function = guarded<luaUiListGetSelected>,
		 .description = "Selected row of a `UiList`, 1-based (0 for none).", .params = {entityId},
		 .returns = {{"index", Integer}}},
		{.table = "ui", .name = "list_set_selected", .function = guarded<luaUiListSetSelected>,
		 .description = "Select a row of a `UiList`, 1-based (0 or out of range for none) and scroll it into view; "
						"`onSelectCallback` does not run.",
		 .params = {entityId, {"index", Integer}}},
		{.table = "ui", .name = "table_set_columns", .function = guarded<luaUiTableSetColumns>,
		 .description = "Set the columns of a `UiTable`: a list of titles, or of `{title, weight, align, sortable}` "
						"(`align` is left, center or right).",
		 .params = {entityId, {"columns", Table}}},
		{.table = "ui", .name = "table_set_rows", .function = guarded<luaUiTableSetRows>,
		 .description = "Replace the rows of a `UiTable`: a list of rows, each a list of cells (numbers are written as "
						"text); the selection is cleared and the sort applied.",
		 .params = {entityId, {"rows", Table}}},
		{.table = "ui", .name = "table_set_cell", .function = guarded<luaUiTableSetCell>,
		 .description = "Change a cell of a `UiTable`, by row of the data and column (both 1-based).",
		 .params = {entityId, {"row", Integer}, {"column", Integer}, {"text", Any}}},
		{.table = "ui", .name = "table_get_row", .function = guarded<luaUiTableGetRow>,
		 .description = "The cells of a row of the data of a `UiTable` (1-based), nil past the end.",
		 .params = {entityId, {"row", Integer}}, .returns = {{"cells", Table}}},
		{.table = "ui", .name = "table_get_count", .function = guarded<luaUiTableGetCount>,
		 .description = "Number of rows of a `UiTable`.", .params = {entityId}, .returns = {{"count", Integer}}},
		{.table = "ui", .name = "table_sort", .function = guarded<luaUiTableSort>,
		 .description = "Sort a `UiTable` by a column (1-based; 0 restores the order of the data), ascending by "
						"default; the selected row stays selected; `onSortCallback` does not run.",
		 .params = {entityId, {"column", Integer}, {"ascending", Boolean, true}}},
		{.table = "ui", .name = "table_get_sort", .function = guarded<luaUiTableGetSort>,
		 .description = "Column a `UiTable` is sorted by (1-based, 0 for none) and whether it is ascending.",
		 .params = {entityId}, .returns = {{"column", Integer}, {"ascending", Boolean}}},
		{.table = "ui", .name = "table_select", .function = guarded<luaUiTableSelect>,
		 .description = "Select a row of the data of a `UiTable` (1-based; 0 or out of range for none); "
						"`onSelectCallback` does not run.",
		 .params = {entityId, {"row", Integer}}},
		{.table = "ui", .name = "table_get_selected", .function = guarded<luaUiTableGetSelected>,
		 .description = "Selected row of the data of a `UiTable`, 1-based (0 for none), whatever the sort.",
		 .params = {entityId}, .returns = {{"row", Integer}}},
		{.table = "ui", .name = "set_tree", .function = guarded<luaUiSetTree>,
		 .description = "Replace the nodes of a `UiTree`: a list of `{text, depth, expanded, detail, icon, icon_frame, "
						"icon_color, color}` in display order (depth 0 for a root, expanded by default; `detail` is right "
						"aligned, `icon` a texture path, `icon_frame` the cell of the icon in the grid of the list, "
						"`icon_color` a colour `{r, g, b[, a]}` multiplying the icon, `color` a colour `{r, g, b[, a]}` of "
						"the text). The selected node keeps its number; `onToggleCallback` does not run.",
		 .params = {entityId, {"nodes", Table}}},
		{.table = "ui", .name = "set_tree_node", .function = guarded<luaUiSetTreeNode>,
		 .description = "Change the text, detail, icon, icon frame or colours of one node of a `UiTree` (1-based): only "
						"the fields of `{text, detail, icon, icon_frame, icon_color, color}` the table holds change "
						"(`color = false` gives the colour of the list back, `icon_color = false` the white icon); a bad "
						"index does nothing.",
		 .params = {entityId, {"node", Integer}, {"fields", Table}}},
		{.table = "ui", .name = "set_tree_expanded", .function = guarded<luaUiTreeSetExpanded>,
		 .description = "Fold or unfold a node of a `UiTree` (1-based); `onToggleCallback` does not run.",
		 .params = {entityId, {"node", Integer}, {"expanded", Boolean}}},
		{.table = "ui", .name = "is_tree_expanded", .function = guarded<luaUiTreeIsExpanded>,
		 .description = "Whether a node of a `UiTree` (1-based) is unfolded.", .params = {entityId, {"node", Integer}},
		 .returns = {{"expanded", Boolean}}},
		{.table = "ui", .name = "get_tree_selected", .function = guarded<luaUiTreeGetSelected>,
		 .description = "Selected node of a `UiTree`, 1-based (0 for none).", .params = {entityId},
		 .returns = {{"node", Integer}}},
		{.table = "ui", .name = "set_tree_selected", .function = guarded<luaUiTreeSetSelected>,
		 .description = "Select a node of a `UiTree` (1-based; 0 or out of range for none), unfolding its "
						"ancestors so it shows; `onSelectCallback` does not run.",
		 .params = {entityId, {"node", Integer}}},
		{.table = "ui", .name = "plot_add_series", .function = guarded<luaUiPlotAddSeries>,
		 .description = "Add a line to a `UiPlot`: its legend name and colour (white-blue by default); its index, 1-based.",
		 .params = {entityId, {"name", String, true}, {"r", Number, true}, {"g", Number, true}, {"b", Number, true},
					{"a", Number, true}},
		 .returns = {{"series", Integer}}},
		{.table = "ui", .name = "plot_set_points", .function = guarded<luaUiPlotSetPoints>,
		 .description = "Replace the points of a line of a `UiPlot` (1-based) with a flat list `{x1, y1, x2, y2, ...}`.",
		 .params = {entityId, {"series", Integer}, {"points", Table}}},
		{.table = "ui", .name = "plot_add_point", .function = guarded<luaUiPlotAddPoint>,
		 .description = "Append a point to a line of a `UiPlot` (1-based); the oldest beyond `maxPoints` are dropped.",
		 .params = {entityId, {"series", Integer}, {"x", Number}, {"y", Number}}},
		{.table = "ui", .name = "plot_clear", .function = guarded<luaUiPlotClear>,
		 .description = "Remove every line of a `UiPlot`.", .params = {entityId}},
		{.table = "ui", .name = "plot_set_range", .function = guarded<luaUiPlotSetRange>,
		 .description = "Fix the axes of a `UiPlot` to a range (the automatic range is off); the lines are clipped to it.",
		 .params = {entityId, {"x_min", Number}, {"x_max", Number}, {"y_min", Number}, {"y_max", Number}}},
		{.table = "ui", .name = "plot_set_auto_range", .function = guarded<luaUiPlotSetAutoRange>,
		 .description = "Let the axes of a `UiPlot` follow its points (on by default), or fix them.",
		 .params = {entityId, {"auto", Boolean, true}}},
		{.table = "ui", .name = "plot_get_range", .function = guarded<luaUiPlotGetRange>,
		 .description = "Range the axes of a `UiPlot` show.", .params = {entityId},
		 .returns = {{"x_min", Number}, {"x_max", Number}, {"y_min", Number}, {"y_max", Number}}},
		{.table = "ui", .name = "plot_get_count", .function = guarded<luaUiPlotGetCount>,
		 .description = "Number of points of a line of a `UiPlot` (1-based).",
		 .params = {entityId, {"series", Integer}}, .returns = {{"count", Integer}}},
		{.table = "ui", .name = "set_image_preview", .function = guarded<luaUiSetImagePreview>,
		 .description = "Show a mesh or a prefab in a `UiImage` as a thumbnail, turned by `pitch` and `yaw` radians (a "
						"`previewSource` of the widget, set at run time); an empty source stops it. The name of the render "
						"target of the image, nil when nothing is shown.",
		 .params = {entityId, {"source", String, true}, {"pitch", Number, true}, {"yaw", Number, true}},
		 .returns = {{"target", String}}},
		{.table = "ui", .name = "is_dragging", .function = guarded<luaUiIsDragging>,
		 .description = "Whether a drag of a `UiDragDrop` widget or of a row of a reorderable `UiList` is under way, and "
						"the text it carries.",
		 .returns = {{"dragging", Boolean}, {"payload", String}}},
		{.table = "ui", .name = "drag_cancel", .function = guarded<luaUiDragCancel>,
		 .description = "Cancel the drag under way: releasing the button then drops nothing."},
		{.table = "ui", .name = "list_get_visible", .function = guarded<luaUiListGetVisible>,
		 .description = "Rows of a `UiList` in view at the last frame drawn, 1-based and inclusive (0, 0 when none).",
		 .params = {entityId}, .returns = {{"first", Integer}, {"last", Integer}}},
		{.table = "ui", .name = "transition_fade_in", .function = guarded<luaUiTransitionFadeIn>,
		 .description = "Start a fade-in screen transition.", .params = {{"duration", Number}}},
		{.table = "ui", .name = "transition_fade_out", .function = guarded<luaUiTransitionFadeOut>,
		 .description = "Start a fade-out screen transition.", .params = {{"duration", Number}}},
		{.table = "ui", .name = "transition_play", .function = guarded<luaUiTransitionPlay>,
		 .description = "Start a screen transition of a kind (see Transition kinds), opaque black by default.",
		 .params = {{"kind", String}, {"duration", Number}, {"r", Number, true}, {"g", Number, true},
					{"b", Number, true}, {"a", Number, true}}},
		{.table = "ui", .name = "is_transition_active", .function = guarded<luaUiIsTransitionActive>,
		 .description = "Whether a screen transition is running.", .returns = {{"active", Boolean}}},
		{.table = "ui", .name = "show_subtitle", .function = guarded<luaUiShowSubtitle>,
		 .description = "Show a subtitle at the bottom of the screen for `seconds` (3 by default), when the player keeps the "
						"`subtitles` setting on; the same text on screen is renewed.",
		 .params = {{"text", String}, {"seconds", Number, true}}},
		{.table = "ui", .name = "clear_subtitles", .function = guarded<luaUiClearSubtitles>,
		 .description = "Remove every subtitle on screen."},
		{.table = "ui", .name = "is_mouse_over_ui", .function = guarded<luaUiIsMouseOverUi>,
		 .description = "Whether the mouse is over a HUD widget or window that takes it (a click there is not for the scene).",
		 .returns = {{"over", Boolean}}},
	};
	// clang-format on
	ioBindings.insert(ioBindings.end(), std::make_move_iterator(bindings.begin()),
					  std::make_move_iterator(bindings.end()));
}
OWL_DIAG_POP

}// namespace owl::script
