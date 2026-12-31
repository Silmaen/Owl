/**
 * @file UiInputSystem.cpp
 * @author Silmaen
 * @date 10/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "scene/RegistryAccess.h"
#include "scene/UiInputSystem.h"

#include "app/EngineContext.h"
#include "input/Input.h"
#include "scene/Entity.h"
#include "scene/component/Canvas.h"
#include "scene/component/Hierarchy.h"
#include "scene/component/ID.h"
#include "scene/component/LuaScript.h"
#include "scene/component/Tag.h"
#include "scene/component/UiButton.h"
#include "scene/component/UiCheckbox.h"
#include "scene/component/UiDragDrop.h"
#include "scene/component/UiDropdown.h"
#include "scene/component/UiFocus.h"
#include "scene/component/UiList.h"
#include "scene/component/UiScrollView.h"
#include "scene/component/UiSlider.h"
#include "scene/component/UiTable.h"
#include "scene/component/UiText.h"
#include "scene/component/UiTooltip.h"
#include "scene/component/UiTree.h"
#include "scene/component/UiWindow.h"
#include "scene/component/Visibility.h"
#include "scene/ui/HudLayout.h"
#include "scene/ui/HudPopup.h"
#include "scene/ui/ScrollMath.h"
#include "script/EntityHandle.h"
#include "script/ScriptInstance.h"
#include "sound/SoundSystem.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace owl::scene {

namespace {

auto findScriptOwner(const Scene* iScene, Entity iEntity) -> Entity {
	while (iEntity) {
		if (iEntity.hasComponent<component::LuaScript>())
			break;
		const auto pid = iEntity.getComponent<component::Hierarchy>().parentId;
		iEntity = pid != core::UUID{0} ? iScene->findEntityByUUID(pid) : Entity{};
	}
	return iEntity;
}

// A HUD widget falls back to the active scene scripts: the HUD scene runs none.
template<typename Prepare>
void invokeCallback(const Scene* iSurface, const Scene* iActive, const Entity& iEntity,
					const std::string& iCallbackName, const Prepare& iPrepare) {
	if (iCallbackName.empty())
		return;
	if (const Entity owner = findScriptOwner(iSurface, iEntity); owner) {
		if (const auto& luaScript = owner.getComponent<component::LuaScript>();
			luaScript.instance && luaScript.instance->isValid()) {
			iPrepare(*luaScript.instance);
			std::ignore = luaScript.instance->callFunction(iCallbackName);
			return;
		}
	}
	if (iActive == nullptr)
		return;
	for (const auto* script: {&iActive->getHudScript(), &iActive->getSceneScript()}) {
		if (!script->instance || !script->instance->isValid() || !script->instance->hasFunction(iCallbackName))
			continue;
		iPrepare(*script->instance);
		std::ignore = script->instance->callFunction(iCallbackName);
		return;
	}
	// A mod adds widgets and defines their callbacks in its entry script.
	for (const auto& script: iActive->getModScripts()) {
		if (!script.instance || !script.instance->isValid() || !script.instance->hasFunction(iCallbackName))
			continue;
		iPrepare(*script.instance);
		std::ignore = script.instance->callFunction(iCallbackName);
		return;
	}
	if (iActive == iSurface)
		return;
	for (const auto view = iActive->view<component::LuaScript>(); const auto entity: view) {
		const auto& luaScript = view.get<component::LuaScript>(entity);
		if (!luaScript.instance || !luaScript.instance->isValid())
			continue;
		iPrepare(*luaScript.instance);
		if (luaScript.instance->callFunction(iCallbackName))
			return;
	}
}

// The handle a script bound to its scene holds for an entity.
auto handleFor(const script::ScriptInstance& iInstance, const core::UUID iUuid) -> int64_t {
	const auto* scene = iInstance.getScene();
	return scene == nullptr ? 0 : static_cast<int64_t>(script::getEntityHandle(*scene, iUuid));
}

// Play the click sound of a widget on the sound of the scene that runs (or of the surface holding the widget).
void playClickSound(const Scene* iSurface, const Scene* iActive, const std::string& iAsset) {
	if (iAsset.empty())
		return;
	auto* audio = iActive != nullptr ? iActive->getSound() : nullptr;
	if (audio == nullptr && iSurface != nullptr)
		audio = iSurface->getSound();
	if (audio == nullptr || audio->getState() != sound::SoundSystem::State::Running)
		return;
	std::ignore = audio->playAsset(iAsset, sound::PlayParams{});
}

void invokeLuaCallback(const Scene* iSurface, const Scene* iActive, const Entity& iEntity,
					   const std::string& iCallbackName, const uint64_t iEntityId) {
	invokeCallback(iSurface, iActive, iEntity, iCallbackName,
				   [iEntityId](const script::ScriptInstance& iInstance) -> void {
					   iInstance.setProperty("_clicked_entity", handleFor(iInstance, core::UUID{iEntityId}));
				   });
}

void invokeSliderCallback(const Scene* iSurface, const Scene* iActive, const Entity& iEntity,
						  const std::string& iCallbackName, const float iValue) {
	invokeCallback(iSurface, iActive, iEntity, iCallbackName,
				   [iValue](const script::ScriptInstance& iInstance) -> void {
					   iInstance.setProperty("_slider_value", iValue);
				   });
}

void invokeCheckboxCallback(const Scene* iSurface, const Scene* iActive, const Entity& iEntity,
							const std::string& iCallbackName, const bool iChecked) {
	const auto uuid = iEntity.getUUID();
	invokeCallback(iSurface, iActive, iEntity, iCallbackName,
				   [uuid, iChecked](const script::ScriptInstance& iInstance) -> void {
					   iInstance.setProperty("_checkbox_entity", handleFor(iInstance, uuid));
					   iInstance.setProperty("_checkbox_checked", iChecked);
				   });
}

// Set the state of a check box; checking a radio button unchecks the others of its group in the same scene.
void storeChecked(const Entity& iCheckbox, const bool iChecked) {
	auto& checkbox = iCheckbox.getComponent<component::UiCheckbox>();
	checkbox.checked = iChecked;
	if (!iChecked || checkbox.group.empty())
		return;
	const auto self = static_cast<entt::entity>(iCheckbox);
	Scene* const owner = iCheckbox.getScene();
	for (const auto view = owner->view<component::UiCheckbox>(); const auto entity: view) {
		auto& other = view.get<component::UiCheckbox>(entity);
		if (entity != self && other.checked && other.group == checkbox.group)
			other.checked = false;
	}
}

// The surface holding the owner of the open popup: the HUD asset or the scene.
auto popupSurface(Scene& ioActive, const ui::UiPopup& iPopup) -> Scene* {
	const auto hudHandle = ioActive.getHud();
	return iPopup.ownerInHud && hudHandle ? hudHandle.get() : &ioActive;
}

void closePopup(Scene& ioActive) { ioActive.getUiInputState().popup = ui::UiPopup{}; }

// A drop-down owning the popup still exists, is enabled and shows; a script menu has no owner to check.
auto popupOwnerLive(Scene& ioActive) -> bool {
	const auto& popup = ioActive.getUiInputState().popup;
	if (popup.owner == entt::null)
		return true;
	Scene* const surface = popupSurface(ioActive, popup);
	if (!surface->isValid(popup.owner))
		return false;
	const Entity dropdown{popup.owner, surface};
	return dropdown.hasComponent<component::UiDropdown>() && dropdown.getComponent<component::UiDropdown>().enabled &&
		   surface->isEffectivelyVisible(dropdown, false);
}

// Open the list of a drop-down under its box, its selected option hovered and shown.
void openDropdown(Scene& ioActive, const Entity& iDropdown, const ui::HudNode& iNode, const bool iInHud,
				  const math::vec2ui& iViewport) {
	const auto& dropdown = iDropdown.getComponent<component::UiDropdown>();
	if (!dropdown.enabled || dropdown.options.empty())
		return;
	const int32_t visible = std::max(1, dropdown.maxVisible);
	const auto total = static_cast<int32_t>(dropdown.options.size());
	const float rowHeight = iNode.bounds.size.y();
	auto& popup = ioActive.getUiInputState().popup;
	popup = ui::UiPopup{};
	popup.open = true;
	popup.items = dropdown.options;
	popup.hover = dropdown.selectedIndex < total ? dropdown.selectedIndex : -1;
	popup.scroll = popup.hover >= visible ? popup.hover - visible + 1 : 0;
	popup.maxVisible = visible;
	popup.rowHeight = rowHeight;
	popup.fontSize = dropdown.fontSize * iNode.scale;
	popup.backgroundColor = dropdown.listColor;
	popup.hoverColor = dropdown.listHoverColor;
	popup.textColor = dropdown.textColor;
	popup.size = {iNode.bounds.size.x(), static_cast<float>(std::min(total, visible)) * rowHeight};
	popup.position = ui::placePopup(iNode.bounds.position, iNode.bounds.size, popup.size,
									{static_cast<float>(iViewport.x()), static_cast<float>(iViewport.y())});
	popup.owner = static_cast<entt::entity>(iDropdown);
	popup.ownerInHud = iInHud;
}

// A popup level: 0 is the root, n is its submenu n - 1; a level that does not exist gives the root.
auto levelAt(ui::UiPopup& ioRoot, const size_t iLevel) -> ui::UiPopup& {
	return iLevel == 0 || iLevel > ioRoot.submenus.size() ? ioRoot : ioRoot.submenus[iLevel - 1];
}

auto viewportOf(const math::vec2ui& iViewport) -> math::vec2 {
	return {static_cast<float>(iViewport.x()), static_cast<float>(iViewport.y())};
}

// The drop-down that owned the popup takes the row and runs its callback.
void chooseDropdownRow(Scene& ioActive, const ui::UiPopup& iPopup, const size_t iRow) {
	const auto row = static_cast<int32_t>(iRow);
	const std::string text = iPopup.items[iRow];
	Scene* const surface = popupSurface(ioActive, iPopup);
	if (!surface->isValid(iPopup.owner))
		return;
	const Entity dropdown{iPopup.owner, surface};
	if (!dropdown.hasComponent<component::UiDropdown>())
		return;
	auto& target = dropdown.getComponent<component::UiDropdown>();
	if (target.selectedIndex == row)
		return;
	target.selectedIndex = row;
	const std::string callback = target.onChangeCallback;
	const auto uuid = dropdown.getUUID();
	invokeCallback(surface, &ioActive, dropdown, callback,
				   [uuid, row, text](const script::ScriptInstance& iInstance) -> void {
					   iInstance.setProperty("_dropdown_entity", handleFor(iInstance, uuid));
					   iInstance.setProperty("_dropdown_index", static_cast<int64_t>(row) + 1);
					   iInstance.setProperty("_dropdown_text", text);
				   });
}

// The path of the rows chosen from the root, 1 based and dot separated: "2.3" is row 3 of the submenu of row 2.
auto menuPath(const ui::UiPopup& iRoot, const size_t iRow) -> std::string {
	std::string path;
	const ui::UiPopup* level = &iRoot;
	for (const auto& submenu: iRoot.submenus) {
		path += std::to_string(level->hover + 1) + ".";
		level = &submenu;
	}
	return path + std::to_string(iRow + 1);
}

// Write a check back to the rows the parent level opens, so that the submenu shows it when it opens again.
void keepSubmenuCheck(const ui::UiPopup& iParent, const size_t iRow, const bool iChecked) {
	const auto parentRow = static_cast<size_t>(std::max(0, iParent.hover));
	if (!ui::hasSubmenu(iParent, parentRow) || iRow >= iParent.rows[parentRow].items->size())
		return;
	(*iParent.rows[parentRow].items)[iRow].checked = iChecked;
}

// The choice of a row of a level: deeper levels close, a checked row toggles, a menu closes unless kept open, then runs.
void chooseRow(Scene& ioActive, const size_t iLevel, const size_t iRow) {
	auto& live = ioActive.getUiInputState().popup;
	if (live.owner != entt::null) {
		const ui::UiPopup dropdownPopup = std::move(live);
		closePopup(ioActive);
		chooseDropdownRow(ioActive, dropdownPopup, iRow);
		return;
	}
	ui::closeSubmenus(live, iLevel);
	auto& active = levelAt(live, iLevel);
	if (iRow >= active.items.size())
		return;
	const ui::UiMenuRow row = iRow < active.rows.size() ? active.rows[iRow] : ui::UiMenuRow{};
	const bool checkedAfter = row.checked.has_value() && !*row.checked;
	if (row.checked.has_value()) {
		active.rows[iRow].checked = checkedAfter;
		if (iLevel > 0)
			keepSubmenuCheck(levelAt(live, iLevel - 1), iRow, checkedAfter);
	}
	const std::string text = active.items[iRow];
	const std::string path = menuPath(live, iRow);
	const std::string callback = live.callback;
	const auto caller = live.caller;
	if (!row.keepOpen)
		closePopup(ioActive);
	invokeCallback(&ioActive, &ioActive, ioActive.findEntityByUUID(caller), callback,
				   [index = static_cast<int64_t>(iRow) + 1, text, id = row.id, path,
					checkedAfter](const script::ScriptInstance& iInstance) -> void {
					   iInstance.setProperty("_menu_index", index);
					   iInstance.setProperty("_menu_text", text);
					   iInstance.setProperty("_menu_id", id);
					   iInstance.setProperty("_menu_path", path);
					   iInstance.setProperty("_menu_checked", checkedAfter);
				   });
}

// Open the submenu of the hovered row of the deepest level, its first enabled row hovered.
void openHoveredSubmenu(Scene& ioActive, const math::vec2ui& iViewport) {
	auto& popup = ioActive.getUiInputState().popup;
	const size_t depth = popup.submenus.size();
	const int32_t hover = ui::activePopup(popup).hover;
	if (hover < 0 || !ui::openSubmenu(popup, depth, static_cast<size_t>(hover), viewportOf(iViewport)))
		return;
	ui::movePopupHover(ui::activePopup(popup), 1);
}

// The deepest level under a point, with the row shown there; the deepest level is tried first.
struct PopupHit {
	size_t level = 0;
	size_t row = 0;
};

auto popupHit(const ui::UiPopup& iRoot, const math::vec2& iPoint) -> std::optional<PopupHit> {
	for (size_t level = iRoot.submenus.size() + 1; level-- > 0;) {
		const auto& popup = level == 0 ? iRoot : iRoot.submenus[level - 1];
		if (const auto row = ui::popupRowAt(popup, iPoint))
			return PopupHit{.level = level, .row = *row};
	}
	return std::nullopt;
}

void invokeListCallback(const Scene* iSurface, const Scene* iActive, const Entity& iEntity,
						const std::string& iCallbackName, const std::string_view iIndexProperty, const int64_t iIndex) {
	const auto uuid = iEntity.getUUID();
	invokeCallback(iSurface, iActive, iEntity, iCallbackName,
				   [uuid, iIndexProperty, iIndex](const script::ScriptInstance& iInstance) -> void {
					   iInstance.setProperty("_list_entity", handleFor(iInstance, uuid));
					   iInstance.setProperty(std::string{iIndexProperty}, iIndex);
				   });
}

// A callback of a table: it reads `_table_entity` and the integers (or the flag) the caller names.
void invokeTableCallback(const Scene* iSurface, const Scene* iActive, const Entity& iEntity,
						 const std::string& iCallbackName, const std::string_view iIntegerProperty,
						 const int64_t iInteger, const std::optional<bool> iFlag = std::nullopt) {
	if (iCallbackName.empty())
		return;
	const auto uuid = iEntity.getUUID();
	invokeCallback(iSurface, iActive, iEntity, iCallbackName,
				   [uuid, iIntegerProperty, iInteger, iFlag](const script::ScriptInstance& iInstance) -> void {
					   iInstance.setProperty("_table_entity", handleFor(iInstance, uuid));
					   iInstance.setProperty(std::string{iIntegerProperty}, iInteger);
					   if (iFlag)
						   iInstance.setProperty("_sort_ascending", *iFlag);
				   });
}

// The selection of a list changed: a table on the same entity tells its script the row of the data.
void notifyTableSelection(Scene& ioSurface, const Scene* iActive, const entt::entity iEntity) {
	const auto* table = scene::RegistryAccess::get(ioSurface).try_get<component::UiTable>(iEntity);
	const auto* list = scene::RegistryAccess::get(ioSurface).try_get<component::UiList>(iEntity);
	if (table == nullptr || list == nullptr)
		return;
	if (const auto row = table->getSelectedRow(*list); row)
		invokeTableCallback(&ioSurface, iActive, Entity{iEntity, &ioSurface}, table->onSelectCallback, "_selected_row",
							static_cast<int64_t>(*row) + 1);
}

// A click on the header of a table sorts by the column under it; false when the click is elsewhere.
auto clickTableHeader(Scene& ioSurface, Scene& ioActive, const ui::HudScroll& iScroll, const math::vec2& iMousePos)
		-> bool {
	auto& registry = scene::RegistryAccess::get(ioSurface);
	auto* table = registry.try_get<component::UiTable>(iScroll.entity);
	auto* list = registry.try_get<component::UiList>(iScroll.entity);
	const auto& viewport = iScroll.geometry.viewport;
	if (table == nullptr || list == nullptr || iScroll.headerHeight <= 0.f || iMousePos.x() < viewport.position.x() ||
		iMousePos.x() >= viewport.position.x() + viewport.size.x() || iMousePos.y() >= viewport.position.y() ||
		iMousePos.y() < viewport.position.y() - iScroll.headerHeight)
		return false;
	const auto edges = table->getColumnEdges(viewport.size.x());
	const float along = iMousePos.x() - viewport.position.x();
	for (size_t column = 0; column < table->columns.size(); ++column) {
		if (along < edges[column] || along >= edges[column + 1])
			continue;
		if (table->toggleSort(column, *list))
			invokeTableCallback(&ioSurface, &ioActive, Entity{iScroll.entity, &ioSurface}, table->onSortCallback,
								"_sort_column", static_cast<int64_t>(column) + 1, table->sortAscending);
		break;
	}
	return true;
}

auto isInteractive(const Scene& iScene, const entt::entity iEntity) -> bool {
	if (scene::RegistryAccess::get(iScene).any_of<component::UiSlider, component::UiList>(iEntity))
		return true;
	const auto* checkbox = scene::RegistryAccess::get(iScene).try_get<component::UiCheckbox>(iEntity);
	if (checkbox != nullptr && checkbox->enabled)
		return true;
	const auto* dropdown = scene::RegistryAccess::get(iScene).try_get<component::UiDropdown>(iEntity);
	if (dropdown != nullptr && dropdown->enabled)
		return true;
	const auto* button = scene::RegistryAccess::get(iScene).try_get<component::UiButton>(iEntity);
	return button != nullptr && button->state != component::UiButton::State::Disabled;
}

// The scroll container data of a node, nullptr when the widget is not one.
auto scrollOf(const ui::HudLayout& iLayout, const ui::HudNode& iNode) -> const ui::HudScroll* {
	return iNode.scroll == ui::HudNode::noParent ? nullptr : &iLayout.getScrolls()[iNode.scroll];
}

// The bar a point is on: the vertical one, the horizontal one, or none.
enum struct BarHit : uint8_t { None, Vertical, Horizontal };

auto barUnder(const ui::HudScroll& iScroll, const math::vec2& iPoint) -> BarHit {
	if (iScroll.geometry.verticalBar && iScroll.geometry.verticalTrack.contains(iPoint))
		return BarHit::Vertical;
	if (iScroll.geometry.horizontalBar && iScroll.geometry.horizontalTrack.contains(iPoint))
		return BarHit::Horizontal;
	return BarHit::None;
}

// The row of a list under a point, nothing over a bar or between two rows.
auto rowUnder(const ui::HudScroll& iScroll, const math::vec2& iPoint) -> std::optional<size_t> {
	if (!iScroll.isList || !iScroll.geometry.viewport.contains(iPoint))
		return std::nullopt;
	return ui::rowAt(iPoint.y() - iScroll.geometry.viewport.position.y() + iScroll.offset.y(), iScroll.rowHeight,
					 iScroll.rowSpacing, iScroll.rowCount);
}

// Move a scroll container to an offset in screen pixels (kept inside its content); true when it moved.
auto setScrollPixels(Scene& ioSurface, const ui::HudScroll& iScroll, const math::vec2& iTarget) -> bool {
	const math::vec2 target{std::clamp(iTarget.x(), 0.f, iScroll.geometry.maxOffset.x()),
							std::clamp(iTarget.y(), 0.f, iScroll.geometry.maxOffset.y())};
	if (iScroll.isList) {
		auto& list = scene::RegistryAccess::get(ioSurface).get<component::UiList>(iScroll.entity);
		const float wanted = target.y() / iScroll.scale;
		const bool moved = std::abs(list.scrollOffset - wanted) > 1e-4f;
		list.scrollOffset = wanted;
		return moved;
	}
	auto& view = scene::RegistryAccess::get(ioSurface).get<component::UiScrollView>(iScroll.entity);
	const math::vec2 wanted = target / iScroll.scale;
	const bool moved = std::abs(view.scrollOffset.x() - wanted.x()) > 1e-4f ||
					   std::abs(view.scrollOffset.y() - wanted.y()) > 1e-4f;
	view.scrollOffset = wanted;
	return moved;
}

auto wheelStepOf(const Scene& iSurface, const ui::HudScroll& iScroll) -> float {
	return iScroll.isList ? scene::RegistryAccess::get(iSurface).get<component::UiList>(iScroll.entity).wheelStep
						  : scene::RegistryAccess::get(iSurface).get<component::UiScrollView>(iScroll.entity).wheelStep;
}

// What the mouse reaches in one surface; a window under it blocks everything drawn before it.
struct Probe {
	const ui::HudNode* interactive = nullptr;
	const ui::HudNode* top = nullptr;
	const ui::HudNode* window = nullptr;

	[[nodiscard]] auto consumes() const -> bool { return interactive != nullptr || window != nullptr; }
};

// Smallest side of the area that reaches a widget under a finger, in pixels.
constexpr float g_touchTargetSize = 48.f;

// The nearest interactive widget whose bounds, grown to the touch target size, hold the point.
auto nearestTouchTarget(const Scene& iScene, const ui::HudLayout& iLayout, const math::vec2& iPoint)
		-> const ui::HudNode* {
	const ui::HudNode* nearest = nullptr;
	float best = 0.f;
	for (const auto& node: iLayout.getNodes()) {
		if (!isInteractive(iScene, node.entity) || (node.clipped && !node.clip.contains(iPoint)))
			continue;
		const auto center = node.bounds.position + node.bounds.size * 0.5f;
		const float halfX = std::max(node.bounds.size.x(), g_touchTargetSize) * 0.5f;
		const float halfY = std::max(node.bounds.size.y(), g_touchTargetSize) * 0.5f;
		const auto offset = iPoint - center;
		if (std::abs(offset.x()) > halfX || std::abs(offset.y()) > halfY)
			continue;
		if (const float distance = offset.norm(); nearest == nullptr || distance < best) {
			nearest = &node;
			best = distance;
		}
	}
	return nearest;
}

auto isOnGrip(const Scene& iScene, const ui::HudNode& iWindow, const math::vec2& iPoint) -> bool {
	const auto* window = scene::RegistryAccess::get(iScene).try_get<component::UiWindow>(iWindow.entity);
	return window != nullptr && window->resizable && ui::getWindowParts(*window, iWindow).grip.contains(iPoint);
}

auto probeSurface(const Scene& iScene, const ui::HudLayout& iLayout, const math::vec2& iPoint, const bool iTouch)
		-> Probe {
	Probe result;
	const auto nodes = iLayout.getNodes();
	for (const auto& node: nodes | std::views::reverse) {
		if (!node.isHit(iPoint))
			continue;
		if (result.top == nullptr)
			result.top = &node;
		// The grip of a window lies over its content.
		if (node.window != ui::HudNode::noParent && isOnGrip(iScene, nodes[node.window], iPoint)) {
			result.window = &nodes[node.window];
			return result;
		}
		const auto* scroll = scrollOf(iLayout, node);
		if (isInteractive(iScene, node.entity) || (scroll != nullptr && barUnder(*scroll, iPoint) != BarHit::None)) {
			result.interactive = &node;
			if (node.window != ui::HudNode::noParent)
				result.window = &nodes[node.window];
			return result;
		}
		if (scene::RegistryAccess::get(iScene).all_of<component::UiWindow>(node.entity)) {
			result.window = &node;
			return result;
		}
	}
	if (iTouch && result.interactive == nullptr)
		if (const auto* target = nearestTouchTarget(iScene, iLayout, iPoint); target != nullptr) {
			result.interactive = target;
			if (target->window != ui::HudNode::noParent)
				result.window = &nodes[target->window];
		}
	return result;
}

// A focused button looks hovered; only the mouse presses and clicks it here (`ui_accept` clicks through `navigate`).
void updateButton(const Scene* iActive, const Entity& iWidget, const bool iHovered, const bool iFocused,
				  const bool iPressed, const bool iClicked) {
	auto& button = iWidget.getComponent<component::UiButton>();
	if (button.state == component::UiButton::State::Disabled)
		return;
	if (!iHovered && !iFocused) {
		button.state = component::UiButton::State::Normal;
		return;
	}
	button.state = iHovered && iPressed ? component::UiButton::State::Pressed : component::UiButton::State::Hovered;
	if (iHovered && iClicked) {
		playClickSound(iWidget.getScene(), iActive, button.clickSound);
		invokeLuaCallback(iWidget.getScene(), iActive, iWidget, button.onClickCallback,
						  static_cast<uint64_t>(iWidget.getUUID()));
	}
}

void updateSlider(const Scene* iActive, const Entity& iWidget, const ui::HudNode& iNode, const bool iHovered,
				  const bool iPressed, const math::vec2& iMousePos) {
	if (!iHovered || !iPressed || iNode.bounds.size.x() <= 0.f)
		return;
	auto& slider = iWidget.getComponent<component::UiSlider>();
	const float normalized = std::clamp((iMousePos.x() - iNode.bounds.position.x()) / iNode.bounds.size.x(), 0.f, 1.f);
	if (const float newValue = slider.minValue + normalized * (slider.maxValue - slider.minValue);
		std::abs(newValue - slider.value) > 1e-6f) {
		// A drag clicks once per notch crossed (the keyboard step), not once per value.
		const float step = slider.step > 0.f ? slider.step : (slider.maxValue - slider.minValue) / 20.f;
		const auto notch = [&slider, step](const float iValue) -> float {
			return step > 0.f ? std::floor((iValue - slider.minValue) / step) : 0.f;
		};
		if (notch(newValue) < notch(slider.value) || notch(newValue) > notch(slider.value))
			playClickSound(iWidget.getScene(), iActive, slider.clickSound);
		slider.value = newValue;
		invokeSliderCallback(iWidget.getScene(), iActive, iWidget, slider.onValueChangedCallback, slider.value);
	}
}

// A click or `ui_accept` toggles an enabled check box; a radio button only checks itself.
void clickCheckbox(const Scene* iActive, const Entity& iWidget) {
	const auto& checkbox = iWidget.getComponent<component::UiCheckbox>();
	if (!checkbox.enabled)
		return;
	const bool wanted = checkbox.group.empty() ? !checkbox.checked : true;
	if (wanted == checkbox.checked)
		return;
	const std::string callback = checkbox.onChangeCallback;
	storeChecked(iWidget, wanted);
	invokeCheckboxCallback(iWidget.getScene(), iActive, iWidget, callback, wanted);
}

// The layout of a surface (the scene or its HUD), reused from the frame drawn or computed again.
auto layoutOf(Scene& ioSurface, const math::vec2ui& iViewportSize, const Scene& iWorld) -> const ui::HudLayout& {
	auto& layout = ioSurface.getHudLayout();
	if (!layout.isComputedFor(iViewportSize))
		layout.compute(ioSurface, iViewportSize, false, &iWorld);
	return layout;
}

// Update the widgets of a surface; only the one the mouse reaches (`iTopmost`) is hovered.
void updateWidgets(Scene& ioSurface, Scene* iActive, const ui::HudLayout& iLayout, const ui::HudNode* iTopmost,
				   const entt::entity iFocused, const math::vec2& iMousePos, const bool iMousePressed,
				   const bool iClicked, const math::vec2ui& iViewport) {
	for (const auto& node: iLayout.getNodes()) {
		// A callback may destroy entities: the layout can name one that is gone.
		if (!ioSurface.isValid(node.entity))
			continue;
		const Entity widget{node.entity, &ioSurface};
		const bool hovered = &node == iTopmost;
		if (widget.hasComponent<component::UiButton>())
			updateButton(iActive, widget, hovered, node.entity == iFocused, iMousePressed, iClicked);
		if (widget.hasComponent<component::UiSlider>())
			updateSlider(iActive, widget, node, hovered, iMousePressed, iMousePos);
		if (const auto* scroll = scrollOf(iLayout, node); scroll != nullptr && scroll->isList) {
			const auto row = hovered ? rowUnder(*scroll, iMousePos) : std::nullopt;
			widget.getComponent<component::UiList>().hoverIndex = row ? static_cast<int32_t>(*row) : -1;
		}
		if (widget.hasComponent<component::UiCheckbox>()) {
			auto& checkbox = widget.getComponent<component::UiCheckbox>();
			checkbox.hovered = hovered && checkbox.enabled;
			if (checkbox.hovered && iClicked)
				clickCheckbox(iActive, widget);
		}
		if (widget.hasComponent<component::UiDropdown>()) {
			auto& dropdown = widget.getComponent<component::UiDropdown>();
			dropdown.hovered = hovered && dropdown.enabled;
			if (dropdown.hovered && iClicked)
				openDropdown(*iActive, widget, node, &ioSurface != iActive, iViewport);
		}
	}
}

}// namespace

auto UiInputSystem::raiseWindow(Scene& ioScene, const entt::entity iWindow) -> bool {
	const auto* hierarchy = scene::RegistryAccess::get(ioScene).try_get<component::Hierarchy>(iWindow);
	if (hierarchy == nullptr || hierarchy->parentId == core::UUID{0})
		return false;
	const Entity parent = ioScene.findEntityByUUID(hierarchy->parentId);
	if (!parent)
		return false;
	auto& siblings = parent.getComponent<component::Hierarchy>().childrenIds;
	const auto self = std::ranges::find(siblings, scene::RegistryAccess::get(ioScene).get<component::ID>(iWindow).id);
	if (self == siblings.end() || std::next(self) == siblings.end())
		return false;
	std::ranges::rotate(self, std::next(self), siblings.end());
	return true;
}

namespace {

// Tell a script of a window moved, resized or folded: its place and size as `ui.set_offset` and `ui.set_size` take them.
void invokeWindowCallback(const Scene* iSurface, const Scene* iActive, const Entity& iWindow,
						  const std::string& iCallbackName) {
	const auto uuid = iWindow.getUUID();
	const auto& rect = iWindow.getComponent<component::UiRect>();
	const math::vec2 place = rect.anchorOffset;
	const math::vec2 size = rect.size;
	const bool collapsed = iWindow.getComponent<component::UiWindow>().collapsed;
	invokeCallback(iSurface, iActive, iWindow, iCallbackName, [=](const script::ScriptInstance& iInstance) -> void {
		iInstance.setProperty("_window_entity", handleFor(iInstance, uuid));
		iInstance.setProperty("_window_x", place.x());
		iInstance.setProperty("_window_y", place.y());
		iInstance.setProperty("_window_width", size.x());
		iInstance.setProperty("_window_height", size.y());
		iInstance.setProperty("_window_collapsed", collapsed);
	});
}

void closeWindow(Scene& ioSurface, const Scene* iActive, const Entity& iWindow) {
	invokeLuaCallback(&ioSurface, iActive, iWindow, iWindow.getComponent<component::UiWindow>().onCloseCallback,
					  static_cast<uint64_t>(iWindow.getUUID()));
	if (ioSurface.isValid(static_cast<entt::entity>(iWindow)))
		ioSurface.setVisible(iWindow, false, false);
}

// A click on a window raises it, then its title bar closes, folds or drags it and its grip resizes it.
void clickWindow(Scene& ioSurface, Scene& ioActive, const bool iInHud, const Probe& iProbe,
				 const math::vec2& iMousePos) {
	const Entity window{iProbe.window->entity, &ioSurface};
	UiInputSystem::raiseWindow(ioSurface, iProbe.window->entity);
	if (iProbe.interactive != nullptr)
		return;
	auto& data = window.getComponent<component::UiWindow>();
	const auto parts = ui::getWindowParts(data, *iProbe.window);
	const bool resize = parts.grip.contains(iMousePos);
	if (!resize && !parts.titleBar.contains(iMousePos))
		return;
	if (data.closable && parts.closeButton.contains(iMousePos)) {
		closeWindow(ioSurface, &ioActive, window);
		return;
	}
	if (data.collapsible && parts.foldButton.contains(iMousePos)) {
		data.collapsed = !data.collapsed;
		const std::string callback = data.onCollapseCallback;
		invokeWindowCallback(&ioSurface, &ioActive, window, callback);
		return;
	}
	if (!resize && !data.draggable)
		return;
	auto& state = ioActive.getUiInputState();
	const auto& bounds = iProbe.window->bounds;
	state.dragWindow = iProbe.window->entity;
	state.dragInHud = iInHud;
	state.dragResizes = resize;
	state.dragChanged = false;
	state.dragGrab = iMousePos - (resize ? bounds.position + bounds.size : bounds.position);
}

// The end of a window drag: the script hears it when the window changed.
void endWindowDrag(Scene& ioActive, Scene& ioSurface) {
	auto& state = ioActive.getUiInputState();
	const auto entity = state.dragWindow;
	const bool changed = state.dragChanged;
	state.dragWindow = entt::null;
	state.dragChanged = false;
	if (!changed || !ioSurface.isValid(entity) ||
		!scene::RegistryAccess::get(ioSurface).all_of<component::UiWindow, component::UiRect>(entity))
		return;
	const Entity window{entity, &ioSurface};
	const auto& data = window.getComponent<component::UiWindow>();
	const std::string callback = state.dragResizes ? data.onResizeCallback : data.onMoveCallback;
	invokeWindowCallback(&ioSurface, &ioActive, window, callback);
}

// Move the dragged window under the mouse, or its corner, inside the screen; false once the drag is over.
auto dragWindow(Scene& ioActive, Scene* iHud, const math::vec2ui& iViewportSize, const math::vec2& iMousePos,
				const bool iMousePressed) -> bool {
	auto& state = ioActive.getUiInputState();
	if (state.dragWindow == entt::null)
		return false;
	Scene& surface = state.dragInHud && iHud != nullptr ? *iHud : ioActive;
	const auto* node = surface.isValid(state.dragWindow) && iMousePressed
							   ? layoutOf(surface, iViewportSize, ioActive).findNode(state.dragWindow)
							   : nullptr;
	if (node == nullptr) {
		endWindowDrag(ioActive, surface);
		return false;
	}
	const math::vec2 screen{static_cast<float>(iViewportSize.x()), static_cast<float>(iViewportSize.y())};
	// The offset and the size may be ratios: the change in reference pixels goes through the frame of the window.
	const auto& layout = layoutOf(surface, iViewportSize, ioActive);
	const auto above = node->parent == ui::HudNode::noParent
							   ? component::UiRect::Bounds{.position = {0.f, 0.f}, .size = screen}
							   : layout.getNodes()[node->parent].childArea();
	const component::UiRect::Frame frame{
			.parent = {.position = above.position / node->scale, .size = above.size / node->scale},
			.screen = screen / node->scale};
	auto& rect = scene::RegistryAccess::get(surface).get<component::UiRect>(state.dragWindow);
	const auto& bounds = node->bounds;
	const math::vec2 wanted = iMousePos - state.dragGrab;
	const auto clampAxis = [](const float iValue, const float iLow, const float iHigh) -> float {
		return std::clamp(iValue, iLow, std::max(iLow, iHigh));
	};
	math::vec2 delta;
	if (state.dragResizes) {
		const auto& data = scene::RegistryAccess::get(surface).get<component::UiWindow>(state.dragWindow);
		const float bar = data.titleBarHeight * node->scale;
		const math::vec2 least{std::max(data.minSize.x() * node->scale, bar),
							   std::max(data.minSize.y() * node->scale, bar)};
		const math::vec2 room = screen - bounds.position;
		const math::vec2 size = wanted - bounds.position;
		delta = math::vec2{clampAxis(size.x(), least.x(), room.x()), clampAxis(size.y(), least.y(), room.y())} -
				bounds.size;
		// The top-left corner stays in place: the pivot moves by its share of the growth.
		rect.setPixelSize(rect.getPixelSize(frame) + delta / node->scale, frame);
		rect.moveBy(math::vec2{delta.x() * rect.pivot.x(), delta.y() * rect.pivot.y()} / node->scale, frame);
	} else {
		delta = math::vec2{clampAxis(wanted.x(), 0.f, screen.x() - bounds.size.x()),
						   clampAxis(wanted.y(), 0.f, screen.y() - bounds.size.y())} -
				bounds.position;
		rect.moveBy(delta / node->scale, frame);
	}
	state.dragChanged = state.dragChanged || std::abs(delta.x()) > 1e-3f || std::abs(delta.y()) > 1e-3f;
	return true;
}

// Move the thumb of a bar so it sits `iGrab` pixels before the mouse along the track.
void dragThumb(Scene& ioSurface, const ui::HudScroll& iScroll, const bool iVertical, const math::vec2& iMousePos,
			   const float iGrab) {
	const auto& geometry = iScroll.geometry;
	math::vec2 target = iScroll.offset;
	if (iVertical) {
		const float start = iMousePos.y() - geometry.verticalTrack.position.y() - iGrab;
		target.y() = ui::offsetFromThumb(geometry.verticalTrack.size.y(), geometry.viewport.size.y(),
										 geometry.content.y(), start, iScroll.minThumb);
	} else {
		const float start = iMousePos.x() - geometry.horizontalTrack.position.x() - iGrab;
		target.x() = ui::offsetFromThumb(geometry.horizontalTrack.size.x(), geometry.viewport.size.x(),
										 geometry.content.x(), start, iScroll.minThumb);
	}
	setScrollPixels(ioSurface, iScroll, target);
}

// A callback of a tree: it reads `_tree_entity`, the 1-based node and the new state of its arrow.
void invokeTreeCallback(const Scene* iSurface, const Scene* iActive, const Entity& iEntity,
						const std::string& iCallbackName, const size_t iNode, const bool iExpanded) {
	const auto uuid = iEntity.getUUID();
	invokeCallback(iSurface, iActive, iEntity, iCallbackName,
				   [uuid, iNode, iExpanded](const script::ScriptInstance& iInstance) -> void {
					   iInstance.setProperty("_tree_entity", handleFor(iInstance, uuid));
					   iInstance.setProperty("_tree_node", static_cast<int64_t>(iNode) + 1);
					   iInstance.setProperty("_tree_expanded", iExpanded);
				   });
}

// Fold or unfold a node of a tree: the rows follow, the selection stays on its node, the script is told.
void toggleTreeNode(Scene& ioSurface, const Scene* iActive, const entt::entity iEntity, const size_t iNode,
					const bool iExpanded) {
	auto& registry = scene::RegistryAccess::get(ioSurface);
	auto& tree = registry.get<component::UiTree>(iEntity);
	tree.setExpanded(iNode, iExpanded);
	tree.rebuild(registry.get<component::UiList>(iEntity));
	ioSurface.getHudLayout().invalidate();
	const std::string callback = tree.onToggleCallback;
	invokeTreeCallback(&ioSurface, iActive, Entity{iEntity, &ioSurface}, callback, iNode, iExpanded);
}

// A click on the arrow of a row folds or unfolds its node; false when the click is elsewhere on the row.
auto clickTreeArrow(Scene& ioSurface, Scene& ioActive, const ui::HudScroll& iScroll, const math::vec2& iMousePos)
		-> bool {
	const auto* tree = scene::RegistryAccess::get(ioSurface).try_get<component::UiTree>(iScroll.entity);
	const auto row = rowUnder(iScroll, iMousePos);
	if (tree == nullptr || !row)
		return false;
	const auto node = tree->nodeOfRow(*row);
	if (!node || !tree->hasChildren(*node))
		return false;
	const float left = iScroll.geometry.viewport.position.x() +
					   static_cast<float>(std::max(0, tree->nodes[*node].depth)) * tree->indent * iScroll.scale;
	if (iMousePos.x() < left || iMousePos.x() >= left + component::UiTree::arrowWidth * iScroll.scale)
		return false;
	toggleTreeNode(ioSurface, &ioActive, iScroll.entity, *node, !tree->nodes[*node].expanded);
	return true;
}

// A click on a scroll bar grabs its thumb (the track jumps to the click first); a click on a list row selects it.
void clickScroll(Scene& ioSurface, Scene& ioActive, const bool iInHud, const ui::HudScroll& iScroll,
				 const math::vec2& iMousePos) {
	if (const auto bar = barUnder(iScroll, iMousePos); bar != BarHit::None) {
		const bool vertical = bar == BarHit::Vertical;
		const auto thumb = vertical ? iScroll.verticalThumb() : iScroll.horizontalThumb();
		const float along = vertical ? iMousePos.y() - thumb.position.y() : iMousePos.x() - thumb.position.x();
		const float half = (vertical ? thumb.size.y() : thumb.size.x()) * 0.5f;
		const float grab = thumb.contains(iMousePos) ? along : half;
		auto& state = ioActive.getUiInputState();
		state.dragScroll = iScroll.entity;
		state.dragScrollInHud = iInHud;
		state.dragScrollVertical = vertical;
		state.dragScrollGrab = grab;
		dragThumb(ioSurface, iScroll, vertical, iMousePos, grab);
		return;
	}
	if (clickTableHeader(ioSurface, ioActive, iScroll, iMousePos))
		return;
	if (clickTreeArrow(ioSurface, ioActive, iScroll, iMousePos))
		return;
	const auto row = rowUnder(iScroll, iMousePos);
	if (!row)
		return;
	auto& list = scene::RegistryAccess::get(ioSurface).get<component::UiList>(iScroll.entity);
	if (!list.select(static_cast<int64_t>(*row)))
		return;
	const std::string callback = list.onSelectCallback;
	invokeListCallback(&ioSurface, &ioActive, Entity{iScroll.entity, &ioSurface}, callback, "_selected_index",
					   static_cast<int64_t>(*row) + 1);
	notifyTableSelection(ioSurface, &ioActive, iScroll.entity);
}

// Keep a thumb under the mouse while the button is down; false once the drag is over.
auto dragScrollBar(Scene& ioActive, Scene* iHud, const math::vec2ui& iViewportSize, const math::vec2& iMousePos,
				   const bool iMousePressed) -> bool {
	auto& state = ioActive.getUiInputState();
	if (state.dragScroll == entt::null)
		return false;
	Scene& surface = state.dragScrollInHud && iHud != nullptr ? *iHud : ioActive;
	const auto& layout = layoutOf(surface, iViewportSize, ioActive);
	const auto* node = surface.isValid(state.dragScroll) && iMousePressed ? layout.findNode(state.dragScroll) : nullptr;
	const auto* scroll = node != nullptr ? scrollOf(layout, *node) : nullptr;
	if (scroll == nullptr) {
		state.dragScroll = entt::null;
		return false;
	}
	dragThumb(surface, *scroll, state.dragScrollVertical, iMousePos, state.dragScrollGrab);
	return true;
}

// Scroll the container under the mouse (or the first one above it that can move) by wheel notches.
auto scrollWithWheel(Scene& ioSurface, const ui::HudLayout& iLayout, const ui::HudNode* iTop, const math::vec2& iWheel)
		-> bool {
	const auto nodes = iLayout.getNodes();
	for (const auto* node = iTop; node != nullptr;
		 node = node->parent == ui::HudNode::noParent ? nullptr : &nodes[node->parent]) {
		const auto* scroll = scrollOf(iLayout, *node);
		if (scroll == nullptr)
			continue;
		const float step = wheelStepOf(ioSurface, *scroll) * scroll->scale;
		math::vec2 delta{-iWheel.x() * step, -iWheel.y() * step};
		if (scroll->geometry.maxOffset.y() <= 0.f && delta.x() == 0.f)
			std::swap(delta.x(), delta.y());
		if ((delta.x() != 0.f && scroll->geometry.maxOffset.x() > 0.f) ||
			(delta.y() != 0.f && scroll->geometry.maxOffset.y() > 0.f))
			return setScrollPixels(ioSurface, *scroll, scroll->offset + delta);
	}
	return false;
}

// The nearest widget at or above the one the mouse is on that carries a tooltip.
auto findTooltipWidget(const Scene& iScene, const ui::HudLayout& iLayout, const ui::HudNode* iTop) -> entt::entity {
	const auto nodes = iLayout.getNodes();
	for (const auto* node = iTop; node != nullptr;
		 node = node->parent == ui::HudNode::noParent ? nullptr : &nodes[node->parent]) {
		if (scene::RegistryAccess::get(iScene).all_of<component::UiTooltip>(node->entity))
			return node->entity;
	}
	return entt::null;
}

void trackTooltip(Scene::Scene::UiInputState& ioState, const entt::entity iWidget, const bool iInHud,
				  const bool iPressed, const float iDeltaTime) {
	if (iWidget != ioState.tooltipWidget || iInHud != ioState.tooltipInHud) {
		ioState.tooltipWidget = iWidget;
		ioState.tooltipInHud = iInHud;
		ioState.hoverTime = 0.f;
	} else
		ioState.hoverTime = iPressed ? 0.f : ioState.hoverTime + iDeltaTime;
}

enum struct Direction : uint8_t { None, Up, Down, Left, Right };

constexpr std::array g_directions{Direction::Up, Direction::Down, Direction::Left, Direction::Right};
// Seconds a direction is held before it repeats, then between two repeats.
constexpr float g_repeatDelay = 0.4f;
constexpr float g_repeatInterval = 0.1f;

auto actionOf(const Direction iDirection) -> std::string_view {
	switch (iDirection) {
		case Direction::Up:
			return "ui_up";
		case Direction::Down:
			return "ui_down";
		case Direction::Left:
			return "ui_left";
		case Direction::Right:
			return "ui_right";
		case Direction::None:
			break;
	}
	return {};
}

auto neighbourOf(const component::UiFocus& iFocus, const Direction iDirection) -> core::UUID {
	switch (iDirection) {
		case Direction::Up:
			return iFocus.up;
		case Direction::Down:
			return iFocus.down;
		case Direction::Left:
			return iFocus.left;
		case Direction::Right:
			return iFocus.right;
		case Direction::None:
			break;
	}
	return core::UUID{0};
}

// The edges of the frame of the actions, and the direction to move this frame (a press or a repeat).
struct NavInput {
	Direction direction = Direction::None;
	bool accept = false;
	bool cancel = false;

	[[nodiscard]] auto startsNavigation() const -> bool { return direction != Direction::None || accept; }
};

auto readNavInput(Scene::Scene::UiInputState& ioState, const input::ActionFrame& iActions, const float iDeltaTime)
		-> NavInput {
	const auto pressed = [&iActions](const std::string_view iName) -> bool {
		return iActions.has(iName) && iActions.isJustPressed(iName);
	};
	NavInput result{.accept = pressed("ui_accept"), .cancel = pressed("ui_cancel")};
	for (const auto direction: g_directions) {
		if (!pressed(actionOf(direction)))
			continue;
		result.direction = direction;
		ioState.repeatDirection = static_cast<uint8_t>(direction);
		ioState.repeatTime = 0.f;
		return result;
	}
	if (ioState.repeatDirection == static_cast<uint8_t>(Direction::None))
		return result;
	const auto held = static_cast<Direction>(ioState.repeatDirection);
	if (const auto name = actionOf(held); !iActions.has(name) || !iActions.isHeld(name)) {
		ioState.repeatDirection = static_cast<uint8_t>(Direction::None);
		return result;
	}
	ioState.repeatTime += iDeltaTime;
	if (ioState.repeatTime >= g_repeatDelay) {
		result.direction = held;
		ioState.repeatTime -= g_repeatInterval;
	}
	return result;
}

// One widget that can take the focus.
struct Candidate {
	Scene* surface = nullptr;
	const ui::HudNode* node = nullptr;
	bool inHud = false;
};

// The scene and its HUD asset, with their layouts of the frame.
struct FocusSurfaces {
	Scene* active = nullptr;
	Scene* hud = nullptr;
	const ui::HudLayout* activeLayout = nullptr;
	const ui::HudLayout* hudLayout = nullptr;

	[[nodiscard]] auto surfaceOf(const bool iInHud) const -> Scene* { return iInHud ? hud : active; }

	[[nodiscard]] auto layoutFor(const bool iInHud) const -> const ui::HudLayout* {
		return iInHud ? hudLayout : activeLayout;
	}
};

// The window drawn last (the HUD's over the scene's): the focus stays in it.
struct TopWindow {
	Scene* surface = nullptr;
	const ui::HudNode* node = nullptr;
};

auto findTopWindow(const FocusSurfaces& iSurfaces) -> TopWindow {
	for (const bool inHud: {true, false}) {
		Scene* const surface = iSurfaces.surfaceOf(inHud);
		if (surface == nullptr)
			continue;
		for (const auto& node: iSurfaces.layoutFor(inHud)->getNodes() | std::views::reverse) {
			if (const auto* window = scene::RegistryAccess::get(*surface).try_get<component::UiWindow>(node.entity);
				window != nullptr && window->modal)
				return {.surface = surface, .node = &node};
		}
	}
	for (const bool inHud: {true, false}) {
		Scene* const surface = iSurfaces.surfaceOf(inHud);
		if (surface == nullptr)
			continue;
		for (const auto& node: iSurfaces.layoutFor(inHud)->getNodes() | std::views::reverse) {
			if (scene::RegistryAccess::get(*surface).all_of<component::UiWindow>(node.entity))
				return {.surface = surface, .node = &node};
		}
	}
	return {};
}

auto isFocusable(const Scene& iSurface, const entt::entity iEntity) -> bool {
	if (!isInteractive(iSurface, iEntity))
		return false;
	const auto* focus = scene::RegistryAccess::get(iSurface).try_get<component::UiFocus>(iEntity);
	return focus == nullptr || focus->focusable;
}

auto isCutAway(const ui::HudNode& iNode) -> bool {
	if (!iNode.clipped)
		return false;
	const auto visible = iNode.bounds.intersect(iNode.clip);
	return visible.size.x() <= 0.f || visible.size.y() <= 0.f;
}

// A widget cut away by its clipping panel cannot be reached; one scrolled out of a scroll view can, the focus scrolls it in.
auto isReachable(const ui::HudNode& iNode, const ui::HudLayout& iLayout) -> bool {
	const auto nodes = iLayout.getNodes();
	for (const auto* node = &iNode; node != nullptr;
		 node = node->scrollAncestor == ui::HudNode::noParent ? nullptr : &nodes[node->scrollAncestor]) {
		if (!isCutAway(*node))
			return true;
	}
	return false;
}

auto isInTopWindow(const ui::HudNode& iNode, const ui::HudLayout& iLayout, const TopWindow& iTop) -> bool {
	if (iTop.node == nullptr)
		return true;
	return iNode.window != ui::HudNode::noParent && &iLayout.getNodes()[iNode.window] == iTop.node;
}

auto canHoldFocus(const Scene& iSurface, const ui::HudNode& iNode, const ui::HudLayout& iLayout, const TopWindow& iTop)
		-> bool {
	return isFocusable(iSurface, iNode.entity) && isReachable(iNode, iLayout) && isInTopWindow(iNode, iLayout, iTop);
}

auto locateFocus(const FocusSurfaces& iSurfaces, const Scene::UiInputState& iState, const TopWindow& iTop)
		-> std::optional<Candidate> {
	Scene* const surface = iSurfaces.surfaceOf(iState.focusInHud);
	if (iState.focus == entt::null || surface == nullptr || !surface->isValid(iState.focus))
		return std::nullopt;
	const auto& layout = *iSurfaces.layoutFor(iState.focusInHud);
	const auto* node = layout.findNode(iState.focus);
	if (node == nullptr || !canHoldFocus(*surface, *node, layout, iTop))
		return std::nullopt;
	return Candidate{.surface = surface, .node = node, .inHud = iState.focusInHud};
}

// The focusable widgets of the scene then of its HUD, in layout order.
auto collectCandidates(const FocusSurfaces& iSurfaces, const TopWindow& iTop) -> std::vector<Candidate> {
	std::vector<Candidate> result;
	for (const bool inHud: {false, true}) {
		Scene* const surface = iSurfaces.surfaceOf(inHud);
		if (surface == nullptr)
			continue;
		const auto& layout = *iSurfaces.layoutFor(inHud);
		for (const auto& node: layout.getNodes()) {
			if (canHoldFocus(*surface, node, layout, iTop))
				result.push_back({.surface = surface, .node = &node, .inHud = inHud});
		}
	}
	return result;
}

auto findInitial(const std::span<const Candidate> iCandidates) -> const Candidate* {
	for (const auto& candidate: iCandidates) {
		const auto* focus =
				scene::RegistryAccess::get(*candidate.surface).try_get<component::UiFocus>(candidate.node->entity);
		if (focus != nullptr && focus->initial)
			return &candidate;
	}
	return nullptr;
}

auto pickInitial(const std::span<const Candidate> iCandidates) -> const Candidate* {
	if (const auto* initial = findInitial(iCandidates); initial != nullptr)
		return initial;
	return iCandidates.empty() ? nullptr : &iCandidates.front();
}

auto findByUuid(const std::span<const Candidate> iCandidates, const core::UUID iUuid) -> const Candidate* {
	for (const auto& candidate: iCandidates) {
		if (Entity{candidate.node->entity, candidate.surface}.getUUID() == iUuid)
			return &candidate;
	}
	return nullptr;
}

// The canvas above a widget: its menu.
auto canvasOf(const Candidate& iCandidate) -> Entity {
	Entity entity{iCandidate.node->entity, iCandidate.surface};
	while (entity && !entity.hasComponent<component::Canvas>())
		entity = iCandidate.surface->findEntityByUUID(entity.getComponent<component::Hierarchy>().parentId);
	return entity;
}

// Distance travelled in the direction, and drift sideways, from one centre to another.
auto axesOf(const math::vec2& iDelta, const Direction iDirection) -> std::pair<float, float> {
	switch (iDirection) {
		case Direction::Up:
			return {-iDelta.y(), iDelta.x()};
		case Direction::Down:
			return {iDelta.y(), iDelta.x()};
		case Direction::Left:
			return {-iDelta.x(), iDelta.y()};
		case Direction::Right:
			return {iDelta.x(), iDelta.y()};
		case Direction::None:
			break;
	}
	return {0.f, 0.f};
}

// Half the extent of a widget along a direction.
auto halfExtentAlong(const component::UiRect::Bounds& iBounds, const Direction iDirection) -> float {
	return (iDirection == Direction::Left || iDirection == Direction::Right ? iBounds.size.x() : iBounds.size.y()) *
		   0.5f;
}

// Ahead in a direction: past the far edge of the current widget, or more along the direction than across it.
auto isAhead(const Candidate& iCurrent, const Candidate& iCandidate, const Direction iDirection, const float iAlong,
			 const float iAcross) -> bool {
	if (iAlong <= 0.5f)
		return false;
	const float gap = iAlong - halfExtentAlong(iCurrent.node->bounds, iDirection) -
					  halfExtentAlong(iCandidate.node->bounds, iDirection);
	return gap >= 0.f || iAlong >= std::abs(iAcross);
}

// The two widgets overlap across the direction: the candidate lies in the beam of the current one (same row or column).
auto isInBeam(const component::UiRect::Bounds& iCurrent, const component::UiRect::Bounds& iCandidate,
			  const Direction iDirection) -> bool {
	const size_t axis = iDirection == Direction::Left || iDirection == Direction::Right ? 1 : 0;
	return iCandidate.position[axis] < iCurrent.position[axis] + iCurrent.size[axis] &&
		   iCurrent.position[axis] < iCandidate.position[axis] + iCandidate.size[axis];
}

// The nearest widget ahead of the current one in a direction, one in its beam first; a sideways drift weighs double.
auto pickInDirection(const std::span<const Candidate> iCandidates, const Candidate& iCurrent,
					 const Direction iDirection) -> const Candidate* {
	const math::vec2 from = iCurrent.node->bounds.getCenter();
	const Candidate* best = nullptr;
	bool bestInBeam = false;
	float bestScore = std::numeric_limits<float>::max();
	for (const auto& candidate: iCandidates) {
		if (candidate.node == iCurrent.node)
			continue;
		const auto [along, across] = axesOf(candidate.node->bounds.getCenter() - from, iDirection);
		if (!isAhead(iCurrent, candidate, iDirection, along, across))
			continue;
		const bool inBeam = isInBeam(iCurrent.node->bounds, candidate.node->bounds, iDirection);
		const float score = along + 2.f * std::abs(across);
		if ((inBeam && !bestInBeam) || (inBeam == bestInBeam && score < bestScore)) {
			bestScore = score;
			bestInBeam = inBeam;
			best = &candidate;
		}
	}
	return best;
}

// With nothing ahead, the widget at the far end on the opposite side (same menu as the current one).
auto pickWrapped(const std::span<const Candidate> iCandidates, const Candidate& iCurrent, const Direction iDirection,
				 const Entity& iCanvas) -> const Candidate* {
	const math::vec2 from = iCurrent.node->bounds.getCenter();
	const Candidate* best = nullptr;
	float bestScore = std::numeric_limits<float>::max();
	for (const auto& candidate: iCandidates) {
		if (candidate.node == iCurrent.node || canvasOf(candidate) != iCanvas)
			continue;
		const auto [along, across] = axesOf(candidate.node->bounds.getCenter() - from, iDirection);
		if (const float score = along + 2.f * std::abs(across); score < bestScore) {
			bestScore = score;
			best = &candidate;
		}
	}
	return best;
}

void invokeFocusCallback(const Scene& iSurface, const Scene& iActive, const Entity& iWidget,
						 const std::string& iCallbackName) {
	const auto uuid = iWidget.getUUID();
	invokeCallback(&iSurface, &iActive, iWidget, iCallbackName,
				   [uuid](const script::ScriptInstance& iInstance) -> void {
					   iInstance.setProperty("_focused_entity", handleFor(iInstance, uuid));
				   });
}

// Put the focus on a widget; a new one runs its `onFocusCallback`.
void setFocusState(Scene& ioActive, Scene& ioSurface, const bool iInHud, const entt::entity iWidget,
				   const bool iVisible) {
	auto& state = ioActive.getUiInputState();
	const bool changed = state.focus != iWidget || state.focusInHud != iInHud;
	state.focus = iWidget;
	state.focusInHud = iInHud;
	state.focusVisible = iVisible;
	if (!changed)
		return;
	const auto* focus = scene::RegistryAccess::get(ioSurface).try_get<component::UiFocus>(iWidget);
	if (focus == nullptr || focus->onFocusCallback.empty())
		return;
	const std::string callback = focus->onFocusCallback;
	invokeFocusCallback(ioSurface, ioActive, Entity{iWidget, &ioSurface}, callback);
}

void focusCandidate(Scene& ioActive, const Candidate& iCandidate, const bool iVisible) {
	setFocusState(ioActive, *iCandidate.surface, iCandidate.inHud, iCandidate.node->entity, iVisible);
}

void activateFocus(Scene& ioActive, const Candidate& iCurrent, const math::vec2ui& iViewport) {
	if (const Entity checkbox{iCurrent.node->entity, iCurrent.surface};
		checkbox.hasComponent<component::UiCheckbox>()) {
		clickCheckbox(&ioActive, checkbox);
		return;
	}
	if (const Entity dropdown{iCurrent.node->entity, iCurrent.surface};
		dropdown.hasComponent<component::UiDropdown>()) {
		openDropdown(ioActive, dropdown, *iCurrent.node, iCurrent.inHud, iViewport);
		return;
	}
	const auto* button =
			scene::RegistryAccess::get(*iCurrent.surface).try_get<component::UiButton>(iCurrent.node->entity);
	if (button == nullptr)
		return;
	const Entity widget{iCurrent.node->entity, iCurrent.surface};
	const std::string callback = button->onClickCallback;
	playClickSound(iCurrent.surface, &ioActive, button->clickSound);
	invokeLuaCallback(iCurrent.surface, &ioActive, widget, callback, static_cast<uint64_t>(widget.getUUID()));
}

void adjustFocusedSlider(Scene& ioActive, const Candidate& iCurrent, const float iSign) {
	const Entity widget{iCurrent.node->entity, iCurrent.surface};
	auto& slider = widget.getComponent<component::UiSlider>();
	if (slider.maxValue <= slider.minValue)
		return;
	const float step = slider.step > 0.f ? slider.step : (slider.maxValue - slider.minValue) / 20.f;
	const float newValue = std::clamp(slider.value + iSign * step, slider.minValue, slider.maxValue);
	if (std::abs(newValue - slider.value) <= 1e-6f)
		return;
	slider.value = newValue;
	playClickSound(iCurrent.surface, &ioActive, slider.clickSound);
	const std::string callback = slider.onValueChangedCallback;
	invokeSliderCallback(iCurrent.surface, &ioActive, widget, callback, newValue);
}

// Move the selection of the focused list by a row; false when it is not a list or the selection is at its end.
auto stepListSelection(Scene& ioActive, const Candidate& iCurrent, const int64_t iStep) -> bool {
	auto* list = scene::RegistryAccess::get(*iCurrent.surface).try_get<component::UiList>(iCurrent.node->entity);
	if (list == nullptr)
		return false;
	int64_t wanted = list->selectedIndex + iStep;
	if (list->selectedIndex < 0)
		wanted = iStep > 0 ? 0 : static_cast<int64_t>(list->itemCount) - 1;
	if (wanted < 0 || wanted >= static_cast<int64_t>(list->itemCount) || !list->select(wanted))
		return false;
	const std::string callback = list->onSelectCallback;
	invokeListCallback(iCurrent.surface, &ioActive, Entity{iCurrent.node->entity, iCurrent.surface}, callback,
					   "_selected_index", wanted + 1);
	notifyTableSelection(*iCurrent.surface, &ioActive, iCurrent.node->entity);
	return true;
}

// Select a row of the focused list from the keyboard, its selection callback runs.
void selectFocusedRow(Scene& ioActive, const Candidate& iCurrent, const size_t iRow) {
	auto& list = scene::RegistryAccess::get(*iCurrent.surface).get<component::UiList>(iCurrent.node->entity);
	if (!list.select(static_cast<int64_t>(iRow)))
		return;
	const std::string callback = list.onSelectCallback;
	invokeListCallback(iCurrent.surface, &ioActive, Entity{iCurrent.node->entity, iCurrent.surface}, callback,
					   "_selected_index", static_cast<int64_t>(iRow) + 1);
}

// Fold, unfold or walk the focused tree sideways; false when the focused widget is not a tree with a selection.
auto stepTreeSelection(Scene& ioActive, const Candidate& iCurrent, const Direction iDirection) -> bool {
	const auto entity = iCurrent.node->entity;
	auto& registry = scene::RegistryAccess::get(*iCurrent.surface);
	const auto* tree = registry.try_get<component::UiTree>(entity);
	const auto* list = registry.try_get<component::UiList>(entity);
	if (tree == nullptr || list == nullptr || list->selectedIndex < 0)
		return false;
	const auto node = tree->nodeOfRow(static_cast<size_t>(list->selectedIndex));
	if (!node)
		return false;
	const bool expanded = tree->nodes[*node].expanded;
	const bool hasChildren = tree->hasChildren(*node);
	if (iDirection == Direction::Right) {
		if (!hasChildren)
			return true;
		if (!expanded) {
			toggleTreeNode(*iCurrent.surface, &ioActive, entity, *node, true);
			return true;
		}
		if (const auto child = tree->rowOfNode(*node + 1); child)
			selectFocusedRow(ioActive, iCurrent, *child);
		return true;
	}
	if (hasChildren && expanded) {
		toggleTreeNode(*iCurrent.surface, &ioActive, entity, *node, false);
		return true;
	}
	if (const auto parent = tree->parentOf(*node); parent) {
		if (const auto row = tree->rowOfNode(*parent); row)
			selectFocusedRow(ioActive, iCurrent, *row);
	}
	return true;
}

void closeTopWindow(Scene& ioActive, const TopWindow& iTop) {
	if (iTop.surface == nullptr)
		return;
	const Entity window{iTop.node->entity, iTop.surface};
	if (window.getComponent<component::UiWindow>().closable)
		closeWindow(*iTop.surface, &ioActive, window);
}

// The focus is lost (hidden, disabled, outside the top window...) or never was: pick the first widget, or none.
void acquireFocus(Scene& ioActive, const FocusSurfaces& iSurfaces, const TopWindow& iTop, const bool iVisible) {
	auto& state = ioActive.getUiInputState();
	state.focus = entt::null;
	state.focusVisible = false;
	if (!iVisible)
		return;
	const auto candidates = collectCandidates(iSurfaces, iTop);
	if (const auto* first = pickInitial(candidates); first != nullptr)
		focusCandidate(ioActive, *first, true);
}

void moveFocus(Scene& ioActive, const FocusSurfaces& iSurfaces, const TopWindow& iTop, const Candidate& iCurrent,
			   const Direction iDirection) {
	const auto* focus =
			scene::RegistryAccess::get(*iCurrent.surface).try_get<component::UiFocus>(iCurrent.node->entity);
	const core::UUID neighbour = focus != nullptr ? neighbourOf(*focus, iDirection) : core::UUID{0};
	const bool hasNeighbour = neighbour != core::UUID{0};
	const bool sideways = iDirection == Direction::Left || iDirection == Direction::Right;
	if (sideways && !hasNeighbour &&
		scene::RegistryAccess::get(*iCurrent.surface).all_of<component::UiSlider>(iCurrent.node->entity)) {
		adjustFocusedSlider(ioActive, iCurrent, iDirection == Direction::Right ? 1.f : -1.f);
		return;
	}
	if (sideways && !hasNeighbour && stepTreeSelection(ioActive, iCurrent, iDirection))
		return;
	if (!hasNeighbour && (iDirection == Direction::Up || iDirection == Direction::Down) &&
		stepListSelection(ioActive, iCurrent, iDirection == Direction::Down ? 1 : -1))
		return;
	const auto candidates = collectCandidates(iSurfaces, iTop);
	const Candidate* target = hasNeighbour ? findByUuid(candidates, neighbour) : nullptr;
	if (target == nullptr)
		target = pickInDirection(candidates, iCurrent, iDirection);
	if (const Entity canvas = target == nullptr ? canvasOf(iCurrent) : Entity{};
		canvas && canvas.getComponent<component::Canvas>().wrapFocus)
		target = pickWrapped(candidates, iCurrent, iDirection, canvas);
	if (target != nullptr)
		focusCandidate(ioActive, *target, true);
}

// Scroll the views above the focused widget so it is in view (once per focus change, when the focus is shown).
void revealFocus(Scene& ioActive, const Candidate& iCurrent) {
	auto& state = ioActive.getUiInputState();
	if (!state.focusVisible || state.revealedFocus == iCurrent.node->entity)
		return;
	state.revealedFocus = iCurrent.node->entity;
	const auto& layout = iCurrent.surface->getHudLayout();
	const auto nodes = layout.getNodes();
	const auto& item = iCurrent.node->bounds;
	for (size_t index = iCurrent.node->scrollAncestor; index != ui::HudNode::noParent;
		 index = nodes[index].scrollAncestor) {
		const auto& container = nodes[index];
		const auto* scroll = scrollOf(layout, container);
		if (scroll == nullptr || scroll->isList)
			continue;
		const auto& viewport = scroll->geometry.viewport;
		const math::vec2 start = item.position - viewport.position + scroll->offset;
		const math::vec2 target{
				ui::revealRange(scroll->offset.x(), viewport.size.x(), start.x(), start.x() + item.size.x()),
				ui::revealRange(scroll->offset.y(), viewport.size.y(), start.y(), start.y() + item.size.y())};
		setScrollPixels(*iCurrent.surface, *scroll, target);
	}
}

void navigateSurfaces(Scene& ioActive, const FocusSurfaces& iSurfaces, const NavInput& iInput,
					  const math::vec2ui& iViewport) {
	auto& state = ioActive.getUiInputState();
	const TopWindow top = findTopWindow(iSurfaces);
	const auto current = locateFocus(iSurfaces, state, top);
	if (!current) {
		const bool wasShown = state.focusVisible;
		acquireFocus(ioActive, iSurfaces, top, wasShown || iInput.startsNavigation());
		return;
	}
	revealFocus(ioActive, *current);
	if (!iInput.startsNavigation() && !iInput.cancel)
		return;
	if (!state.focusVisible) {
		state.focusVisible = iInput.startsNavigation();
		return;
	}
	if (iInput.accept)
		activateFocus(ioActive, *current, iViewport);
	else if (iInput.direction != Direction::None)
		moveFocus(ioActive, iSurfaces, top, *current, iInput.direction);
	else if (iInput.cancel)
		closeTopWindow(ioActive, top);
}

// The surfaces of a scene, laid out for the frame; the HUD handle keeps its asset alive.
auto surfacesOf(Scene& ioScene, const shared<Scene>& iHud, const math::vec2ui& iViewportSize) -> FocusSurfaces {
	Scene* const hud = iHud && iHud.get() != &ioScene ? iHud.get() : nullptr;
	return {.active = &ioScene,
			.hud = hud,
			.activeLayout = &layoutOf(ioScene, iViewportSize, ioScene),
			.hudLayout = hud != nullptr ? &layoutOf(*hud, iViewportSize, ioScene) : nullptr};
}

// Scroll the view holding the focus with the `ui_scroll` action (right stick, Page Up / Page Down).
void scrollWithAction(Scene& ioScene, const math::vec2ui& iViewportSize, const input::ActionFrame& iActions,
					  const float iDeltaTime) {
	static constexpr float actionScrollSpeed = 480.f;
	if (!iActions.has("ui_scroll"))
		return;
	const math::vec2 value = iActions.getVector("ui_scroll");
	const auto& state = ioScene.getUiInputState();
	if ((value.x() == 0.f && value.y() == 0.f) || state.focus == entt::null)
		return;
	const auto hudHandle = ioScene.getHud();
	Scene* const surface = state.focusInHud && hudHandle ? hudHandle.get() : &ioScene;
	if (!surface->isValid(state.focus))
		return;
	const auto& layout = layoutOf(*surface, iViewportSize, ioScene);
	const auto* node = layout.findNode(state.focus);
	for (const auto nodes = layout.getNodes(); node != nullptr;
		 node = node->scrollAncestor == ui::HudNode::noParent ? nullptr : &nodes[node->scrollAncestor]) {
		const auto* scroll = scrollOf(layout, *node);
		if (scroll == nullptr)
			continue;
		const math::vec2 delta = value * (actionScrollSpeed * scroll->scale * iDeltaTime);
		if (setScrollPixels(*surface, *scroll, scroll->offset + delta))
			return;
	}
}

// The mouse while a popup is open: a click on an enabled row chooses it, one outside closes it, the wheel scrolls.
void updatePopupPointer(Scene& ioActive, const ReplayPointer& iPointer, const bool iClicked, const bool iMouseMoved) {
	if (!popupOwnerLive(ioActive)) {
		closePopup(ioActive);
		return;
	}
	auto& popup = ioActive.getUiInputState().popup;
	const auto viewport = viewportOf(iPointer.viewport);
	if (iPointer.wheel.y() != 0.f) {
		const auto hit = popupHit(popup, iPointer.position);
		const size_t wheelLevel = hit ? hit->level : popup.submenus.size();
		auto& level = levelAt(popup, wheelLevel);
		const int32_t notch = iPointer.wheel.y() > 0.f ? -1 : 1;
		const auto lastScroll = std::max(0, static_cast<int32_t>(level.items.size()) - level.maxVisible);
		const int32_t scroll = std::clamp(level.scroll + notch, 0, lastScroll);
		if (scroll != level.scroll) {
			level.scroll = scroll;
			ui::closeSubmenus(popup, wheelLevel);
		}
	}
	const auto hit = popupHit(popup, iPointer.position);
	if (iClicked) {
		if (!hit) {
			closePopup(ioActive);
			return;
		}
		const auto& level = levelAt(popup, hit->level);
		if (!ui::isPopupRowEnabled(level, hit->row))
			return;
		if (ui::hasSubmenu(level, hit->row))
			ui::openSubmenu(popup, hit->level, hit->row, viewport);
		else
			chooseRow(ioActive, hit->level, hit->row);
		return;
	}
	if (!hit || !iMouseMoved || !ui::isPopupRowEnabled(levelAt(popup, hit->level), hit->row))
		return;
	// The submenu of a row sets its level's hover itself; a leaf closes the deeper levels first.
	if (ui::hasSubmenu(levelAt(popup, hit->level), hit->row)) {
		ui::openSubmenu(popup, hit->level, hit->row, viewport);
		return;
	}
	ui::closeSubmenus(popup, hit->level);
	levelAt(popup, hit->level).hover = static_cast<int32_t>(hit->row);
}

// The keyboard and gamepad while a popup is open: the arrows move and open or close the deepest level, accept chooses.
void navigatePopup(Scene& ioActive, const input::ActionFrame& iActions, const float iDeltaTime,
				   const math::vec2ui& iViewport) {
	if (!ioActive.getUiInputState().popup.open)
		return;
	if (!popupOwnerLive(ioActive)) {
		closePopup(ioActive);
		return;
	}
	auto& state = ioActive.getUiInputState();
	const NavInput input = readNavInput(state, iActions, iDeltaTime);
	const size_t depth = state.popup.submenus.size();
	if (input.cancel) {
		if (depth > 0)
			ui::closeSubmenus(state.popup, depth - 1);
		else
			closePopup(ioActive);
		return;
	}
	if (input.accept) {
		const auto& active = ui::activePopup(state.popup);
		if (active.hover < 0)
			return;
		const auto row = static_cast<size_t>(active.hover);
		if (!ui::isPopupRowEnabled(active, row))
			return;
		if (ui::hasSubmenu(active, row))
			openHoveredSubmenu(ioActive, iViewport);
		else
			chooseRow(ioActive, depth, row);
		return;
	}
	if (input.direction == Direction::Up)
		ui::movePopupHover(ui::activePopup(state.popup), -1);
	else if (input.direction == Direction::Down)
		ui::movePopupHover(ui::activePopup(state.popup), 1);
	else if (input.direction == Direction::Right)
		openHoveredSubmenu(ioActive, iViewport);
	else if (input.direction == Direction::Left && depth > 0)
		ui::closeSubmenus(state.popup, depth - 1);
}

void navigateFrame(Scene& ioScene, const math::vec2ui& iViewportSize, const input::ActionFrame& iActions,
				   const float iDeltaTime) {
	if (ioScene.getUiInputState().popup.open) {
		navigatePopup(ioScene, iActions, iDeltaTime, iViewportSize);
		return;
	}
	scrollWithAction(ioScene, iViewportSize, iActions, iDeltaTime);
	auto& state = ioScene.getUiInputState();
	const NavInput input = readNavInput(state, iActions, iDeltaTime);
	const bool starting = !state.focusStarted;
	if (!starting && state.focus == entt::null && !input.startsNavigation())
		return;
	const auto hudHandle = ioScene.getHud();
	const auto surfaces = surfacesOf(ioScene, hudHandle, iViewportSize);
	if (starting) {
		state.focusStarted = true;
		if (const auto candidates = collectCandidates(surfaces, findTopWindow(surfaces)); !candidates.empty()) {
			if (const auto* initial = findInitial(candidates); initial != nullptr)
				focusCandidate(ioScene, *initial, true);
		}
	}
	navigateSurfaces(ioScene, surfaces, input, iViewportSize);
}

// Ask for the rows of the lists that are in view and were never filled.
void bindVisibleRows(Scene& ioSurface, const Scene* iActive, const ui::HudLayout& iLayout) {
	std::vector<size_t> pending;
	for (const auto& scroll: iLayout.getScrolls()) {
		if (!scroll.isList || !ioSurface.isValid(scroll.entity))
			continue;
		auto& list = scene::RegistryAccess::get(ioSurface).get<component::UiList>(scroll.entity);
		if (list.onBindCallback.empty() || list.itemCount == 0)
			continue;
		list.rows.resize(list.itemCount);
		const float offset = std::clamp(list.scrollOffset * scroll.scale, 0.f, scroll.geometry.maxOffset.y());
		const auto [first, end] = ui::visibleRows(offset, scroll.geometry.viewport.size.y(), scroll.rowHeight,
												  scroll.rowSpacing, scroll.rowCount);
		pending.clear();
		// The layout may count the rows of the previous frame: a drop can have shortened the list since.
		for (size_t row = first; row < std::min(end, list.rows.size()); ++row) {
			if (!list.rows[row].bound) {
				list.rows[row].bound = true;
				pending.push_back(row);
			}
		}
		const std::string callback = list.onBindCallback;
		for (const auto row: pending) {
			if (!ioSurface.isValid(scroll.entity))
				break;
			invokeListCallback(&ioSurface, iActive, Entity{scroll.entity, &ioSurface}, callback, "_row_index",
							   static_cast<int64_t>(row) + 1);
		}
	}
}

// The modal window laid out last on a surface (a shown one: hidden entities are not laid out), or none.
auto modalWindowOf(const Scene& iSurface, const ui::HudLayout& iLayout) -> const ui::HudNode* {
	for (const auto& node: iLayout.getNodes() | std::views::reverse) {
		if (const auto* window = scene::RegistryAccess::get(iSurface).try_get<component::UiWindow>(node.entity);
			window != nullptr && window->modal)
			return &node;
	}
	return nullptr;
}

auto hasShownWindow(Scene& ioSurface) -> bool {
	for (const auto entity: ioSurface.view<component::UiWindow>()) {
		if (ioSurface.isEffectivelyVisible(Entity{entity, &ioSurface}, false))
			return true;
	}
	return false;
}

auto isWindowShown(Scene& ioScene) -> bool {
	if (hasShownWindow(ioScene))
		return true;
	const auto hud = ioScene.getHud();
	return hud && hud.get() != &ioScene && hasShownWindow(*hud);
}

// The mouse takes the focus where it moves or clicks, and hides its highlight.
void focusUnderMouse(Scene& ioActive, const Candidate& iHovered) {
	if (isFocusable(*iHovered.surface, iHovered.node->entity))
		focusCandidate(ioActive, iHovered, false);
}

}// namespace

void UiInputSystem::update(Scene* iScene, const math::vec2ui& iViewportSize, const math::vec2& iMousePos,
						   const bool iMousePressed, const float iDeltaTime, const math::vec2& iWheel) {
	OWL_PROFILE_FUNCTION()

	if (iScene == nullptr)
		return;
	if (iScene->status != Scene::Status::Playing) {
		auto& state = iScene->getUiInputState();
		state.consuming = false;
		state.windowShown = false;
		return;
	}
	const auto* context = iScene->getEngineContext();
	const bool touch = context != nullptr && context->getInput().isTouchPointer();
	iScene->getUiInputState().touchPointer = touch;
	// A finger hovers nothing: the pointer is out of the screen until a finger is down.
	const math::vec2 position = touch && !iMousePressed ? math::vec2{-1.e6f, -1.e6f} : iMousePos;
	const auto pointer = iScene->routeUiPointer({.viewport = iViewportSize,
												 .position = position,
												 .pressed = iMousePressed,
												 .wheel = iWheel,
												 .deltaTime = iDeltaTime});
	if (pointer.has_value())
		updatePointer(*iScene, *pointer);
}

namespace {

// What `updatePointer` knows of one pointer frame, the HUD asset being the optional second surface.
struct PointerFrame {
	Scene* scene;
	Scene* hud;
	const ReplayPointer* pointer;
	const ui::HudLayout* hudLayout;
	const ui::HudLayout* layout;
	Probe hudProbe;
	Probe sceneProbe;
	bool dragging;
	bool clicked;
	bool mouseMoved;
};

void clickSurfaces(const PointerFrame& iFrame) {
	if (!iFrame.clicked || iFrame.dragging)
		return;
	const auto& position = iFrame.pointer->position;
	if (iFrame.hudProbe.window != nullptr)
		clickWindow(*iFrame.hud, *iFrame.scene, true, iFrame.hudProbe, position);
	else if (iFrame.sceneProbe.window != nullptr)
		clickWindow(*iFrame.scene, *iFrame.scene, false, iFrame.sceneProbe, position);
	const bool inHud = iFrame.hudProbe.interactive != nullptr;
	const Probe& probe = inHud ? iFrame.hudProbe : iFrame.sceneProbe;
	Scene* const surface = inHud ? iFrame.hud : iFrame.scene;
	const auto& surfaceLayout = inHud ? *iFrame.hudLayout : *iFrame.layout;
	if (const auto* scroll = probe.interactive != nullptr ? scrollOf(surfaceLayout, *probe.interactive) : nullptr;
		scroll != nullptr)
		clickScroll(*surface, *iFrame.scene, inHud, *scroll, position);
}

void wheelAndFocus(const PointerFrame& iFrame) {
	const auto& wheel = iFrame.pointer->wheel;
	if (wheel.x() != 0.f || wheel.y() != 0.f) {
		const bool scrolled =
				iFrame.hud != nullptr && scrollWithWheel(*iFrame.hud, *iFrame.hudLayout, iFrame.hudProbe.top, wheel);
		if (!scrolled && !iFrame.hudProbe.consumes())
			scrollWithWheel(*iFrame.scene, *iFrame.layout, iFrame.sceneProbe.top, wheel);
	}
	if ((iFrame.mouseMoved || iFrame.clicked) && !iFrame.dragging) {
		if (iFrame.hudProbe.interactive != nullptr)
			focusUnderMouse(*iFrame.scene, {.surface = iFrame.hud, .node = iFrame.hudProbe.interactive, .inHud = true});
		else if (iFrame.sceneProbe.interactive != nullptr)
			focusUnderMouse(*iFrame.scene,
							{.surface = iFrame.scene, .node = iFrame.sceneProbe.interactive, .inHud = false});
	}
}

// The title bar button under the mouse of each window of a surface, none for the windows the mouse does not reach.
void hoverTitleButtons(Scene& ioSurface, const Probe& iProbe, const math::vec2& iMousePos, const bool iDragging) {
	using enum component::UiWindow::TitleButton;
	for (const auto view = ioSurface.view<component::UiWindow>(); const auto entity: view) {
		auto& window = view.get<component::UiWindow>(entity);
		window.hoveredButton = None;
		if (iDragging || iProbe.interactive != nullptr || iProbe.window == nullptr || iProbe.window->entity != entity)
			continue;
		const auto parts = ui::getWindowParts(window, *iProbe.window);
		if (window.closable && parts.closeButton.contains(iMousePos))
			window.hoveredButton = Close;
		else if (window.collapsible && parts.foldButton.contains(iMousePos))
			window.hoveredButton = Fold;
	}
}

void updateSurfaceWidgets(const PointerFrame& iFrame, const Scene::UiInputState& iState) {
	const auto& pointer = *iFrame.pointer;
	const auto shownFocus = [&iState](const bool iInHud) -> entt::entity {
		return iState.focusVisible && iState.focusInHud == iInHud ? iState.focus : entt::null;
	};
	hoverTitleButtons(*iFrame.scene, iFrame.sceneProbe, pointer.position, iFrame.dragging);
	if (iFrame.hud != nullptr)
		hoverTitleButtons(*iFrame.hud, iFrame.hudProbe, pointer.position, iFrame.dragging);
	updateWidgets(*iFrame.scene, iFrame.scene, *iFrame.layout, iFrame.sceneProbe.interactive, shownFocus(false),
				  pointer.position, pointer.pressed, iFrame.clicked, pointer.viewport);
	if (iFrame.hud != nullptr)
		updateWidgets(*iFrame.hud, iFrame.scene, *iFrame.hudLayout, iFrame.hudProbe.interactive, shownFocus(true),
					  pointer.position, pointer.pressed, iFrame.clicked, pointer.viewport);
}

void updateTooltip(const PointerFrame& iFrame, Scene::UiInputState& ioState) {
	entt::entity tooltip = entt::null;
	bool tooltipInHud = false;
	if (!iFrame.dragging) {
		if (iFrame.hud != nullptr)
			tooltip = findTooltipWidget(*iFrame.hud, *iFrame.hudLayout, iFrame.hudProbe.top);
		tooltipInHud = tooltip != entt::null;
		if (!tooltipInHud)
			tooltip = findTooltipWidget(*iFrame.scene, *iFrame.layout, iFrame.sceneProbe.top);
	}
	trackTooltip(ioState, tooltip, tooltipInHud, iFrame.pointer->pressed, iFrame.pointer->deltaTime);
}

constexpr float g_dragStartDistance = 6.f;

// A node a drag starts on or ends on: the topmost one under a point that satisfies a predicate, the HUD asset first.
struct DragNode {
	Scene* surface = nullptr;
	const ui::HudNode* node = nullptr;
	const ui::HudLayout* layout = nullptr;
	bool inHud = false;
};

template<typename Predicate>
auto findDragNode(const PointerFrame& iFrame, const math::vec2& iPoint, const Predicate& iWanted) -> DragNode {
	const auto search = [&](Scene* iSurface, const ui::HudLayout* iLayout, const bool iInHud) -> DragNode {
		if (iSurface == nullptr || iLayout == nullptr)
			return {};
		for (const auto& node: iLayout->getNodes() | std::views::reverse) {
			if (node.isHit(iPoint) && iSurface->isValid(node.entity) && iWanted(*iSurface, node.entity))
				return {.surface = iSurface, .node = &node, .layout = iLayout, .inHud = iInHud};
		}
		return {};
	};
	if (const auto inHud = search(iFrame.hud, iFrame.hudLayout, true); inHud.node != nullptr)
		return inHud;
	return search(iFrame.scene, iFrame.layout, false);
}

// The 1-based row of the list under a point in a node, 0 without one.
auto listRowUnder(const DragNode& iNode, const math::vec2& iPoint) -> int64_t {
	const auto* scroll = scrollOf(*iNode.layout, *iNode.node);
	if (scroll == nullptr)
		return 0;
	const auto row = rowUnder(*scroll, iPoint);
	return row ? static_cast<int64_t>(*row) + 1 : 0;
}

void invokeDropCallback(const Scene* iSurface, const Scene* iActive, const Entity& iTarget, const core::UUID iSource,
						const std::string& iCallbackName, const std::string& iPayload, const int64_t iDragRow,
						const int64_t iDropRow) {
	const auto target = iTarget.getUUID();
	invokeCallback(iSurface, iActive, iTarget, iCallbackName, [=](const script::ScriptInstance& iInstance) -> void {
		iInstance.setProperty("_drop_source", handleFor(iInstance, iSource));
		iInstance.setProperty("_drop_target", handleFor(iInstance, target));
		iInstance.setProperty("_drop_payload", iPayload);
		iInstance.setProperty("_drag_row", iDragRow);
		iInstance.setProperty("_drop_row", iDropRow);
	});
}

// Move a row of a reorderable list: the table data follows, the script is told.
void reorderRow(Scene& ioSurface, const Scene& iActive, const entt::entity iEntity, const int64_t iFrom,
				const int64_t iTo) {
	auto& registry = scene::RegistryAccess::get(ioSurface);
	auto* list = registry.try_get<component::UiList>(iEntity);
	if (list == nullptr || iFrom < 1 || iTo < 1 || iFrom == iTo || iFrom > static_cast<int64_t>(list->itemCount) ||
		iTo > static_cast<int64_t>(list->itemCount))
		return;
	if (auto* table = registry.try_get<component::UiTable>(iEntity); table != nullptr)
		table->moveRow(static_cast<size_t>(iFrom - 1), static_cast<size_t>(iTo - 1), *list);
	else {
		list->invalidateRows();
		list->selectedIndex = -1;
		list->select(iTo - 1);
	}
	const std::string callback = list->onReorderCallback;
	const Entity entity{iEntity, &ioSurface};
	const auto uuid = entity.getUUID();
	invokeCallback(&ioSurface, &iActive, entity, callback,
				   [uuid, iFrom, iTo](const script::ScriptInstance& iInstance) -> void {
					   iInstance.setProperty("_list_entity", handleFor(iInstance, uuid));
					   iInstance.setProperty("_from_index", iFrom);
					   iInstance.setProperty("_to_index", iTo);
				   });
}

// The button went up on a drag: reorder the list it started on, or drop on the widget under the mouse.
void finishDrag(const PointerFrame& iFrame, Scene::UiInputState& ioState) {
	const auto& position = iFrame.pointer->position;
	Scene* const sourceSurface = ioState.dragDropInHud && iFrame.hud != nullptr ? iFrame.hud : iFrame.scene;
	const entt::entity source = ioState.dragDropSource;
	if (!sourceSurface->isValid(source))
		return;
	const Entity sourceEntity{source, sourceSurface};
	const int64_t dragRow = ioState.dragDropRow >= 0 ? static_cast<int64_t>(ioState.dragDropRow) + 1 : 0;
	const std::string payload = ioState.dragDropPayload;
	const auto target = findDragNode(iFrame, position, [&](const Scene& iSurface, const entt::entity iEntity) -> bool {
		const auto* drop = scene::RegistryAccess::get(iSurface).try_get<component::UiDragDrop>(iEntity);
		return drop != nullptr && drop->accepting(payload);
	});
	if (target.node != nullptr) {
		const auto& drop = scene::RegistryAccess::get(*target.surface).get<component::UiDragDrop>(target.node->entity);
		invokeDropCallback(target.surface, iFrame.scene, Entity{target.node->entity, target.surface},
						   sourceEntity.getUUID(), drop.onDropCallback, payload, dragRow,
						   listRowUnder(target, position));
		return;
	}
	const auto* list = scene::RegistryAccess::get(*sourceSurface).try_get<component::UiList>(source);
	if (list == nullptr || !list->reorderable || dragRow == 0)
		return;
	const auto* node = (ioState.dragDropInHud ? iFrame.hudLayout : iFrame.layout)->findNode(source);
	if (node == nullptr || !node->isHit(position))
		return;
	const DragNode same{.surface = sourceSurface,
						.node = node,
						.layout = ioState.dragDropInHud ? iFrame.hudLayout : iFrame.layout,
						.inHud = ioState.dragDropInHud};
	if (const auto row = listRowUnder(same, position); row > 0)
		reorderRow(*sourceSurface, *iFrame.scene, source, dragRow, row);
}

// A press on a source starts a pending drag; a move of a few pixels makes it a drag; the release drops it.
void updateDragDrop(const PointerFrame& iFrame, Scene::UiInputState& ioState, const bool iReleased) {
	const auto& pointer = *iFrame.pointer;
	if (iFrame.clicked && !ioState.dragDropActive && !iFrame.dragging && ioState.dragWindow == entt::null) {
		ioState.dragDropPending = false;
		const auto source =
				findDragNode(iFrame, pointer.position, [](const Scene& iSurface, const entt::entity iEntity) -> bool {
					const auto& registry = scene::RegistryAccess::get(iSurface);
					const auto* drop = registry.try_get<component::UiDragDrop>(iEntity);
					const auto* list = registry.try_get<component::UiList>(iEntity);
					return (drop != nullptr && drop->dragSource) || (list != nullptr && list->reorderable);
				});
		if (source.node != nullptr) {
			const auto& registry = scene::RegistryAccess::get(*source.surface);
			const auto* drop = registry.try_get<component::UiDragDrop>(source.node->entity);
			const Entity entity{source.node->entity, source.surface};
			const auto row = listRowUnder(source, pointer.position);
			const bool isList = registry.all_of<component::UiList>(source.node->entity);
			ioState.dragDropPending = !isList || row > 0 || (drop != nullptr && drop->dragSource);
			ioState.dragDropSource = source.node->entity;
			ioState.dragDropInHud = source.inHud;
			ioState.dragDropRow = isList && row > 0 ? static_cast<int32_t>(row) - 1 : -1;
			ioState.dragDropStart = pointer.position;
			ioState.dragDropPayload = drop != nullptr && !drop->payload.empty() ? drop->payload : entity.getName();
			ioState.dragDropColor = drop != nullptr ? drop->ghostColor : math::vec4{0.2f, 0.36f, 0.62f, 0.9f};
		}
	}
	if (ioState.dragDropPending && pointer.pressed && !ioState.dragDropActive &&
		(pointer.position - ioState.dragDropStart).norm() > g_dragStartDistance)
		ioState.dragDropActive = true;
	if (!pointer.pressed || iReleased) {
		if (ioState.dragDropActive)
			finishDrag(iFrame, ioState);
		ioState.dragDropActive = false;
		ioState.dragDropPending = false;
		ioState.dragDropSource = entt::null;
		ioState.dragDropRow = -1;
	}
}

}// namespace

namespace {

// The scripts that hear a link of a rich text: its owner, then the HUD, scene and mod scripts.
void callTextLink(const Scene* iSurface, const Scene* iActive, const Entity& iText, const std::string& iKey) {
	const auto call = [&iText, &iKey](const script::ScriptInstance& iInstance) -> bool {
		if (!iInstance.isValid() || !iInstance.hasFunction("on_text_link"))
			return false;
		const std::array<script::CallValue, 2> args{handleFor(iInstance, iText.getUUID()), iKey};
		std::ignore = iInstance.callFunction("on_text_link", args);
		return true;
	};
	if (const Entity owner = findScriptOwner(iSurface, iText); owner)
		if (const auto& luaScript = owner.getComponent<component::LuaScript>();
			luaScript.instance && call(*luaScript.instance))
			return;
	if (iActive == nullptr)
		return;
	for (const auto* script: {&iActive->getHudScript(), &iActive->getSceneScript()})
		if (script->instance && call(*script->instance))
			return;
	for (const auto& script: iActive->getModScripts())
		if (script.instance && call(*script.instance))
			return;
}

// A press on a link of a rich text of a surface; true when one was hit.
auto clickTextLinks(Scene& ioSurface, Scene& ioActive, const ui::HudLayout& iLayout, const math::vec2& iPoint) -> bool {
	for (const auto& node: iLayout.getNodes()) {
		const auto* text = scene::RegistryAccess::get(ioSurface).try_get<component::UiText>(node.entity);
		if (text == nullptr || !text->markup || text->m_links.empty() || !node.bounds.contains(iPoint) ||
			node.bounds.size.x() <= 0.f || node.bounds.size.y() <= 0.f)
			continue;
		const math::vec2 local{(iPoint.x() - node.bounds.position.x()) / node.bounds.size.x(),
							   (iPoint.y() - node.bounds.position.y()) / node.bounds.size.y()};
		for (const auto& link: text->m_links) {
			if (local.x() < link.min.x() || local.x() > link.max.x() || local.y() < link.min.y() ||
				local.y() > link.max.y())
				continue;
			callTextLink(&ioSurface, &ioActive, Entity{node.entity, &ioSurface}, link.key);
			return true;
		}
	}
	return false;
}

}// namespace

void UiInputSystem::updatePointer(Scene& ioScene, const ReplayPointer& iPointer) {
	Scene* const scene = &ioScene;
	auto& state = scene->getUiInputState();
	state.consuming = false;
	state.windowShown = isWindowShown(*scene);

	const bool clicked = !state.wasPressed && iPointer.pressed;
	const bool released = state.wasPressed && !iPointer.pressed;
	const bool mouseMoved = state.hasMouse && (std::abs(iPointer.position.x() - state.mousePosition.x()) > 0.5f ||
											   std::abs(iPointer.position.y() - state.mousePosition.y()) > 0.5f);
	state.wasPressed = iPointer.pressed;
	state.hasMouse = true;
	state.mousePosition = iPointer.position;

	// An open popup takes all the input: the widgets and the windows below it get nothing this frame.
	if (state.popup.open) {
		updatePopupPointer(*scene, iPointer, clicked, mouseMoved);
		navigatePopup(*scene, scene->getActions(), iPointer.deltaTime, iPointer.viewport);
		state.tooltipWidget = entt::null;
		state.hoverTime = 0.f;
		state.consuming = true;
		scene->getHudLayout().invalidate();
		if (const auto hudHandle = scene->getHud(); hudHandle && hudHandle.get() != scene)
			hudHandle->getHudLayout().invalidate();
		return;
	}

	// The HUD asset is drawn over the scene: a widget of it takes the mouse before the scene's own.
	const auto hudHandle = scene->getHud();
	Scene* const hud = hudHandle && hudHandle.get() != scene ? hudHandle.get() : nullptr;
	const bool dragging = dragWindow(*scene, hud, iPointer.viewport, iPointer.position, iPointer.pressed) ||
						  dragScrollBar(*scene, hud, iPointer.viewport, iPointer.position, iPointer.pressed);
	const ui::HudLayout* hudLayout = hud != nullptr ? &layoutOf(*hud, iPointer.viewport, *scene) : nullptr;
	const auto& layout = layoutOf(*scene, iPointer.viewport, *scene);
	Probe hudProbe = hud != nullptr && !dragging ? probeSurface(*hud, *hudLayout, iPointer.position, state.touchPointer)
												 : Probe{};
	Probe sceneProbe = dragging || hudProbe.consumes()
							   ? Probe{}
							   : probeSurface(*scene, layout, iPointer.position, state.touchPointer);
	// A shown modal window takes the mouse: outside it, the click and the hover reach nothing.
	const ui::HudNode* modal = hud != nullptr ? modalWindowOf(*hud, *hudLayout) : nullptr;
	const bool modalInHud = modal != nullptr;
	if (modal == nullptr)
		modal = modalWindowOf(*scene, layout);
	const bool blockedByModal = modal != nullptr && (modalInHud ? hudProbe.window : sceneProbe.window) != modal;
	if (blockedByModal) {
		hudProbe = Probe{};
		sceneProbe = Probe{};
	}
	const PointerFrame frame{.scene = scene,
							 .hud = hud,
							 .pointer = &iPointer,
							 .hudLayout = hudLayout,
							 .layout = &layout,
							 .hudProbe = hudProbe,
							 .sceneProbe = sceneProbe,
							 .dragging = dragging,
							 .clicked = clicked,
							 .mouseMoved = mouseMoved};
	clickSurfaces(frame);
	if (clicked && !dragging && !blockedByModal &&
		(hud == nullptr || !clickTextLinks(*hud, *scene, *hudLayout, iPointer.position)))
		std::ignore = clickTextLinks(*scene, *scene, layout, iPointer.position);
	updateDragDrop(frame, state, released);
	wheelAndFocus(frame);
	navigateFrame(*scene, iPointer.viewport, scene->getActions(), iPointer.deltaTime);
	updateSurfaceWidgets(frame, state);
	state.consuming =
			dragging || state.dragDropActive || blockedByModal || hudProbe.consumes() || sceneProbe.consumes();
	bindVisibleRows(*scene, scene, layout);
	if (hud != nullptr)
		bindVisibleRows(*hud, scene, *hudLayout);
	updateTooltip(frame, state);

	// Drawing lays the HUD out again: the next update reuses that layout, or recomputes one when no frame was drawn.
	scene->getHudLayout().invalidate();
	if (hud != nullptr)
		hud->getHudLayout().invalidate();
}

void UiInputSystem::navigate(Scene& ioScene, const math::vec2ui& iViewportSize, const input::ActionFrame& iActions,
							 const float iDeltaTime) {
	OWL_PROFILE_FUNCTION()

	navigateFrame(ioScene, iViewportSize, iActions, iDeltaTime);
	ioScene.getHudLayout().invalidate();
	if (const auto hud = ioScene.getHud(); hud && hud.get() != &ioScene)
		hud->getHudLayout().invalidate();
}

auto UiInputSystem::setFocus(Scene& ioScene, const Entity& iWidget) -> bool {
	Scene* const surface = iWidget.getScene();
	if (!iWidget || surface == nullptr || !isFocusable(*surface, static_cast<entt::entity>(iWidget)))
		return false;
	setFocusState(ioScene, *surface, surface != &ioScene, static_cast<entt::entity>(iWidget), true);
	return true;
}

auto UiInputSystem::getFocus(Scene& ioScene) -> Entity {
	const auto& state = ioScene.getUiInputState();
	if (state.focus == entt::null)
		return {};
	const auto hud = ioScene.getHud();
	Scene* const surface = state.focusInHud ? hud.get() : &ioScene;
	if (surface == nullptr || !surface->isValid(state.focus))
		return {};
	return Entity{state.focus, surface};
}

void UiInputSystem::clearFocus(Scene& ioScene) {
	auto& state = ioScene.getUiInputState();
	state.focus = entt::null;
	state.focusVisible = false;
}

auto UiInputSystem::setChecked(const Entity& iCheckbox, const bool iChecked) -> bool {
	if (!iCheckbox.hasComponent<component::UiCheckbox>())
		return false;
	storeChecked(iCheckbox, iChecked);
	return true;
}

auto UiInputSystem::isUIConsuming(const Scene& iScene) -> bool { return iScene.getUiInputState().consuming; }

auto UiInputSystem::isWorldInteractionBlocked(Scene& ioScene) -> bool {
	return ioScene.getUiInputState().windowShown || isWindowShown(ioScene);
}

void UiInputSystem::reset(Scene& ioScene) { ioScene.getUiInputState() = {}; }

}// namespace owl::scene
