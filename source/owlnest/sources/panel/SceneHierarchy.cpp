/**
 * @file SceneHierarchy.cpp
 * @author Silmaen
 * @date 26/12/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "SceneHierarchy.h"

#include "../DockLayout.h"

#include "../EditorLayer.h"
#include "../UndoManager.h"
#include "../commands/ComponentCommands.h"
#include "../commands/EntityCommands.h"
#include "../commands/HierarchyCommands.h"
#include "../commands/PrefabCommands.h"
#include "../document/Document.h"
#include "AppContext.h"
#include "ComponentMenu.h"
#include "core/Log.h"

#include <app/Application.h>
#include <data/assets/pack/ExtensionRegistry.h>
#include <gui/IconBank.h>
#include <gui/IconFont.h>
#include <gui/UiLayer.h>
#include <gui/utils.h>
#include <gui/widgets/Badge.h>
#include <gui/widgets/EmptyState.h>
#include <gui/widgets/IconButton.h>
#include <gui/widgets/Menu.h>
#include <gui/widgets/SearchField.h>
#include <gui/widgets/SectionHeader.h>
#include <gui/widgets/Tooltip.h>
#include <gui/widgets/TreeRow.h>
#include <imgui_internal.h>
#include <imgui_stdlib.h>
#include <platform/FileDialog.h>
#include <renderer/RenderLayer.h>
#include <renderer/RenderStack.h>
#include <renderer/Renderer.h>
#include <scene/ComponentRegistry.h>
#include <scene/PrefabSerializer.h>
#include <scene/ScriptedComponents.h>
#include <scene/component/AdaptiveMusic.h>
#include <scene/component/Camera.h>
#include <scene/component/Canvas.h>
#include <scene/component/Environment.h>
#include <scene/component/Hierarchy.h>
#include <scene/component/Light.h>
#include <scene/component/NavMeshVolume.h>
#include <scene/component/Planet.h>
#include <scene/component/ReflectionProbe.h>
#include <scene/component/ReverbZone.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

using namespace owl::scene::component;

namespace owl::nest::panel {

namespace {
std::string g_lastHoveredComponentName;

auto isPrefabRoot(const scene::Entity& iEntity) -> bool { return iEntity && iEntity.hasComponent<PrefabLink>(); }

auto findPrefabRoot(const scene::Entity& iEntity, const scene::Scene& iScene) -> scene::Entity {
	auto current = iEntity;
	while (current) {
		if (current.hasComponent<PrefabLink>())
			return current;
		const auto pid = current.getComponent<Hierarchy>().parentId;
		if (pid == core::UUID{0})
			break;
		current = iScene.findEntityByUUID(pid);
	}
	return {};
}

auto resolvePrefabPath(const PrefabLink& iLink) -> std::filesystem::path {
	for (const auto& [title, assetsPath]: app::Application::get().getAssetDirectories()) {
		if (auto candidate = assetsPath / iLink.prefabAssetPath; exists(candidate))
			return candidate;
	}
	return {};
}

auto isComponentOverridden(const scene::Entity& iEntity, const std::string& iComponentKey) -> bool {
	const auto* scene = iEntity.getScene();
	if (scene == nullptr)
		return false;
	const auto root = scene::PrefabSerializer::findInstanceRoot(iEntity, *scene);
	if (!root)
		return false;
	const auto& link = root.getComponent<PrefabLink>();
	const auto canonical = link.findCanonicalUuid(static_cast<uint64_t>(iEntity.getUUID()));
	return canonical.has_value() && link.isOverridden(*canonical, iComponentKey);
}

auto entityArgOf(const scene::Entity& iEntity) -> commands::ArgValue {
	return static_cast<int64_t>(static_cast<uint64_t>(iEntity.getUUID()));
}

void revertComponentToPrefab(const scene::Entity& iEntity, const std::string& iComponentKey,
							 const commands::CommandTarget& iCommands) {
	const auto* scene = iEntity.getScene();
	if (scene == nullptr)
		return;
	const auto root = scene::PrefabSerializer::findInstanceRoot(iEntity, *scene);
	if (!root)
		return;
	const auto prefabPath = resolvePrefabPath(root.getComponent<PrefabLink>());
	if (prefabPath.empty()) {
		OWL_ERROR("SceneHierarchy: Prefab '{}' not found in the asset directories.",
				  root.getComponent<PrefabLink>().prefabAssetPath)
		return;
	}
	std::ignore = iCommands.execute(
			"prefab.revert_component",
			{{"entity", entityArgOf(iEntity)}, {"component", iComponentKey}, {"path", prefabPath.generic_string()}});
}

void drawOverrideMarker(const gui::widgets::SectionHeaderResult& iHeader) {
	ImGui::GetWindowDrawList()->AddRectFilled(gui::vec(iHeader.min), {iHeader.min.x() + 3.0f, iHeader.max.y()},
											  ImGui::GetColorU32(gui::vec(gui::UiLayer::getTheme().accent)));
	if (iHeader.hovered)
		ImGui::SetTooltip("Overrides the prefab: kept by Update from Prefab");
}

// Glyph and colour of an entity row, from its most telling component.
struct EntityKind {
	const char* glyph;
	uint32_t color;
};

struct KindRule {
	bool (*matches)(const scene::Entity&);
	const char* glyph;
	uint32_t color;
};

template<typename... Components>
auto hasAny(const scene::Entity& iEntity) -> bool {
	return (iEntity.hasComponent<Components>() || ...);
}

auto findKind(const std::span<const KindRule> iRules, const scene::Entity& iEntity) -> std::optional<EntityKind> {
	const auto found =
			std::ranges::find_if(iRules, [&iEntity](const KindRule& iRule) -> bool { return iRule.matches(iEntity); });
	if (found == iRules.end())
		return std::nullopt;
	return EntityKind{found->glyph, found->color};
}

const std::array<KindRule, 4> g_kindsBeforeLight{{
		{&hasAny<Camera, FlyCamera>, gui::icon::video, 0x7fb4ff},
		{&hasAny<SpriteRenderer, AnimatedSpriteRenderer, BackgroundTexture>, gui::icon::image, 0xf08ab0},
		{&hasAny<CircleRenderer>, gui::icon::circle, 0xf2a65a},
		{&hasAny<MeshRenderer>, gui::icon::package, 0x7fb83e},
}};

const std::array<KindRule, 6> g_kindsBeforeLight2D{{
		{&hasAny<ReflectionProbe>, gui::icon::scan, 0x73d9ff},
		{&hasAny<ParticleEmitter>, gui::icon::sparkles, 0xffa94d},
		{&hasAny<ReverbZone>, gui::icon::audioLines, 0x9fd36b},
		{&hasAny<AdaptiveMusic>, gui::icon::music, 0x9fd36b},
		{&hasAny<Planet>, gui::icon::globe, 0x6fb3ff},
		{&hasAny<StreamingSource>, gui::icon::route, 0x8ce99a},
}};

const std::array<KindRule, 34> g_kindsAfterLight2D{{
		{&hasAny<Environment>, gui::icon::globe, 0x5ec8e8},
		{&hasAny<Text, UiText>, gui::icon::type, 0xc7a6ff},
		{&hasAny<UiButton>, gui::icon::mousePointerClick, 0x6fd6c0},
		{&hasAny<UiCheckbox>, gui::icon::check, 0x6fd6c0},
		{&hasAny<UiDropdown>, gui::icon::chevronDown, 0x6fd6c0},
		{&hasAny<UiImage>, gui::icon::image, 0x6fd6c0},
		{&hasAny<UiWindow>, gui::icon::appWindow, 0x6fd6c0},
		{&hasAny<UiLayout>, gui::icon::layoutGrid, 0x6fd6c0},
		{&hasAny<UiPlot>, gui::icon::trendingUp, 0x6fd6c0},
		{&hasAny<UiLine>, gui::icon::spline, 0x6fd6c0},
		{&hasAny<UiTable>, gui::icon::table, 0x6fd6c0},
		{&hasAny<UiTree>, gui::icon::listTree, 0x6fd6c0},
		{&hasAny<UiList>, gui::icon::list, 0x6fd6c0},
		{&hasAny<UiScrollView>, gui::icon::scrollText, 0x6fd6c0},
		{&hasAny<UiToolCursor>, gui::icon::mousePointer2, 0x6fd6c0},
		{&hasAny<UiPanel>, gui::icon::panelsTopLeft, 0x6fd6c0},
		{&hasAny<Canvas>, gui::icon::appWindow, 0x6fd6c0},
		{&hasAny<Tilemap>, gui::icon::grid3x3, 0xd65fb8},
		{&hasAny<IsometricObject>, gui::icon::house, 0xd65fb8},
		{&hasAny<Spline>, gui::icon::route, 0x4cd98a},
		{&hasAny<WalkArea>, gui::icon::squareDashed, 0x4cd98a},
		{&hasAny<NavMeshVolume>, gui::icon::boxes, 0x4cd98a},
		{&hasAny<NavLink>, gui::icon::signpost, 0xe066d1},
		{&hasAny<NavObstacle>, gui::icon::box, 0xffa94d},
		{&hasAny<NavAgent>, gui::icon::user, 0xf2d24b},
		{&hasAny<BehaviourTreeAgent>, gui::icon::workflow, 0xf2d24b},
		{&hasAny<SteeringAgent>, gui::icon::rabbit, 0xf2d24b},
		{&hasAny<VoxelWorld>, gui::icon::cuboid, 0xe8c15a},
		{&hasAny<Player, VoxelPlayer>, gui::icon::userRound, 0xe8c15a},
		{&hasAny<Trigger>, gui::icon::zap, 0xef8a3c},
		{&hasAny<HudMarker>, gui::icon::flag, 0x6fd6c0},
		{&hasAny<SoundSource>, gui::icon::volume2, 0x3faa72},
		{&hasAny<LuaScript>, gui::icon::fileCode2, 0x2fb5a0},
		{&hasAny<PhysicBody>, gui::icon::box, 0x8a929e},
}};

auto lightKind(const Light& iLight) -> std::optional<EntityKind> {
	const uint32_t colour = iLight.enabled ? 0xffd75e : 0x7a7a7a;
	switch (iLight.type) {
		case Light::Type::Directional:
			return EntityKind{gui::icon::sun, colour};
		case Light::Type::Point:
			return EntityKind{gui::icon::lightbulb, colour};
		case Light::Type::Spot:
			return EntityKind{gui::icon::flashlight, colour};
		case Light::Type::Rectangle:
			return EntityKind{gui::icon::square, colour};
		case Light::Type::Disc:
			return EntityKind{gui::icon::circleDot, colour};
		case Light::Type::Sphere:
			return EntityKind{gui::icon::globe, colour};
	}
	return std::nullopt;
}

auto light2DKind(const Light2D& iLight) -> std::optional<EntityKind> {
	const uint32_t colour = iLight.enabled ? 0xffb347 : 0x7a7a7a;
	switch (iLight.type) {
		case Light2D::Type::Ambient:
			return EntityKind{gui::icon::sun, colour};
		case Light2D::Type::Point:
			return EntityKind{gui::icon::lightbulb, colour};
		case Light2D::Type::Spot:
			return EntityKind{gui::icon::flashlight, colour};
	}
	return std::nullopt;
}

auto entityKind(const scene::Entity& iEntity, const bool iHasChildren) -> EntityKind {
	if (const auto kind = findKind(g_kindsBeforeLight, iEntity))
		return *kind;
	if (iEntity.hasComponent<Light>())
		if (const auto kind = lightKind(iEntity.getComponent<Light>()))
			return *kind;
	if (const auto kind = findKind(g_kindsBeforeLight2D, iEntity))
		return *kind;
	if (iEntity.hasComponent<Light2D>())
		if (const auto kind = light2DKind(iEntity.getComponent<Light2D>()))
			return *kind;
	if (const auto kind = findKind(g_kindsAfterLight2D, iEntity))
		return *kind;
	return {iHasChildren ? gui::icon::folder : gui::icon::box, 0};
}

// Kind colours are tuned for the dark theme; on a light ground they are darkened to stay readable.
auto kindColor(const uint32_t iHex) -> math::vec4 {
	const auto& theme = gui::UiLayer::getTheme();
	if (iHex == 0)
		return theme.textMuted;
	const math::vec4 color{static_cast<float>((iHex >> 16U) & 0xffU) / 255.f,
						   static_cast<float>((iHex >> 8U) & 0xffU) / 255.f, static_cast<float>(iHex & 0xffU) / 255.f,
						   1.f};
	const bool light = theme.surface1.x() + theme.surface1.y() + theme.surface1.z() > 1.5f;
	return light ? gui::Theme::mix(color, theme.text, 0.45f) : color;
}

// "Light" submenu: `entity.create_light` per 3D kind, `entity.create_light2d` per 2D kind, optionally under a parent.
void drawCreateLightMenu(const auto& iTarget, const std::optional<commands::ArgValue>& iParent) {
	if (!ImGui::BeginMenu("Light"))
		return;
	for (const auto& [kind, glyph]:
		 {std::pair{"Directional", gui::icon::sun}, std::pair{"Point", gui::icon::lightbulb},
		  std::pair{"Spot", gui::icon::flashlight}, std::pair{"Rectangle", gui::icon::square},
		  std::pair{"Disc", gui::icon::circleDot}, std::pair{"Sphere", gui::icon::globe}}) {
		if (!gui::widgets::menuItem({.glyph = glyph, .label = kind}))
			continue;
		const commands::CommandArgs args =
				iParent ? commands::CommandArgs{{"type", std::string{kind}}, {"parent", *iParent}}
						: commands::CommandArgs{{"type", std::string{kind}}};
		std::ignore = iTarget.execute("entity.create_light", args);
	}
	if (gui::widgets::menuItem({.glyph = gui::icon::scan, .label = "Reflection Probe"})) {
		const commands::CommandArgs args =
				iParent ? commands::CommandArgs{{"parent", *iParent}} : commands::CommandArgs{};
		std::ignore = iTarget.execute("entity.create_reflection_probe", args);
	}
	ImGui::Separator();
	for (const auto& [kind, glyph]: {std::pair{"Ambient", gui::icon::sun}, std::pair{"Point", gui::icon::lightbulb},
									 std::pair{"Spot", gui::icon::flashlight}}) {
		const std::string label = std::format("{} 2D", kind);
		if (!gui::widgets::menuItem({.glyph = glyph, .label = label.c_str()}))
			continue;
		const commands::CommandArgs args =
				iParent ? commands::CommandArgs{{"type", std::string{kind}}, {"parent", *iParent}}
						: commands::CommandArgs{{"type", std::string{kind}}};
		std::ignore = iTarget.execute("entity.create_light2d", args);
	}
	ImGui::EndMenu();
}

// "Effects" submenu: particle presets, planet, optionally under a parent; a planet river under a planet parent.
void drawCreateEffectsMenu(const auto& iTarget, const std::optional<commands::ArgValue>& iParent,
						   const bool iPlanet = false) {
	if (!ImGui::BeginMenu("Effects"))
		return;
	for (const auto& [kind, glyph]: {std::pair{"Fire", gui::icon::zap}, std::pair{"Smoke", gui::icon::eyeOff},
									 std::pair{"Sparks", gui::icon::sparkles}, std::pair{"Magic", gui::icon::atom},
									 std::pair{"Snow", gui::icon::circleDot}}) {
		const std::string label = std::format("{} Particles", kind);
		if (!gui::widgets::menuItem({.glyph = glyph, .label = label.c_str()}))
			continue;
		const commands::CommandArgs args =
				iParent ? commands::CommandArgs{{"type", std::string{kind}}, {"parent", *iParent}}
						: commands::CommandArgs{{"type", std::string{kind}}};
		std::ignore = iTarget.execute("entity.create_particle_emitter", args);
	}
	ImGui::Separator();
	if (gui::widgets::menuItem({.glyph = gui::icon::globe, .label = "Planet"})) {
		const commands::CommandArgs args =
				iParent ? commands::CommandArgs{{"parent", *iParent}} : commands::CommandArgs{};
		std::ignore = iTarget.execute("entity.create_planet", args);
	}
	if (iPlanet && gui::widgets::menuItem({.glyph = gui::icon::globe, .label = "Planet River"}))
		std::ignore = iTarget.execute("entity.create_planet_river", commands::CommandArgs{{"planet", *iParent}});
	if (iPlanet && gui::widgets::menuItem({.glyph = gui::icon::globe, .label = "Planet Lake"}))
		std::ignore = iTarget.execute("entity.create_planet_river",
									  commands::CommandArgs{{"planet", *iParent}, {"lake", true}});
	ImGui::EndMenu();
}

// "Audio" submenu: `entity.create_reverb_zone`, `entity.create_adaptive_music`, optionally under a parent.
void drawCreateAudioMenu(const auto& iTarget, const std::optional<commands::ArgValue>& iParent) {
	if (!ImGui::BeginMenu("Audio"))
		return;
	const commands::CommandArgs args = iParent ? commands::CommandArgs{{"parent", *iParent}} : commands::CommandArgs{};
	if (gui::widgets::menuItem({.glyph = gui::icon::audioLines, .label = "Reverb Zone"}))
		std::ignore = iTarget.execute("entity.create_reverb_zone", args);
	if (gui::widgets::menuItem({.glyph = gui::icon::music, .label = "Adaptive Music"}))
		std::ignore = iTarget.execute("entity.create_adaptive_music", args);
	ImGui::EndMenu();
}

// "Plugins" submenu: the prefabs the enabled plugin packs serve, the templates they share with the project.
void drawCreatePluginMenu(const auto& iTarget) {
	if (!app::Application::instanced())
		return;
	const auto& extensions = app::Application::get().getExtensions();
	const auto prefabs = extensions.findEntries(".owlprefab");
	if (prefabs.empty() || !ImGui::BeginMenu("Plugins"))
		return;
	for (const auto& [id, path]: prefabs) {
		const auto* pack = extensions.find(id);
		if (pack == nullptr || pack->isPacked())
			continue;
		const auto label = std::format("{} / {}", id, std::filesystem::path{path}.stem().string());
		if (gui::widgets::menuItem({.glyph = gui::icon::package, .label = label.c_str()}))
			std::ignore = iTarget.execute("prefab.instantiate",
										  {{"path", (pack->getSource() / path).string()}, {"asset_path", path}});
	}
	ImGui::EndMenu();
}

auto componentIconName(const char* iCompName) -> const char* {
	static const std::unordered_map<std::string_view, const char*> map = {
			{"Transform", "comp_transform"},
			{"Camera", "comp_camera"},
			{"Sprite Renderer", "comp_sprite"},
			{"Animated Sprite", "comp_animated_sprite"},
			{"Circle Renderer", "comp_circle"},
			{"Text Renderer", "comp_text"},
			{"Physical body", "comp_physics"},
			{"Physics Joint", "comp_physics"},
			{"Gravity Source", "comp_physics"},
			{"Simulation LOD", "comp_physics"},
			{"Native Script", "comp_script"},
			{"Trigger", "comp_trigger"},
			{"Player", "comp_player"},
			{"Entity Link", "comp_link"},
			{"Background Texture", "comp_background"},
			{"Visibility", "comp_visibility"},
			{"Sound Source", "comp_sound"},
			{"Sound Listener", "comp_sound"},
			{"Reverb Zone", "comp_sound"},
			{"Adaptive Music", "comp_sound"},
			{"Lua Script", "comp_lua_script"},
			{"Canvas", "comp_canvas"},
			{"UI Rect", "comp_ui_rect"},
			{"UI Text", "comp_ui_text"},
			{"UI Image", "comp_ui_image"},
			{"UI Panel", "comp_ui_panel"},
			{"UI Button", "comp_ui_button"},
			{"UI Slider", "comp_ui_slider"},
			{"UI Progress Bar", "comp_ui_progress"},
			{"Prefab Link", "prefab_icon"},
			{"Tilemap", "owltileset_icon"},
			{"Voxel World", "comp_voxel_world"},
			{"Fly Camera", "comp_fly_camera"},
			{"Voxel Player", "comp_player"},
			{"Mesh Renderer", "gltf_icon"},
			{"Ship Controller", "comp_fly_camera"},
			{"Replicated", "comp_link"},
			{"Persistent", "comp_link"},
			{"Polyline", "comp_link"},
	};
	if (const auto it = map.find(iCompName); it != map.end())
		return it->second;
	// A component without a drawn icon shows the glyph of the Add Component menu.
	return componentMenuEntry(iCompName).glyph;
}

}// namespace

[[maybe_unused]] SceneHierarchy::SceneHierarchy(const shared<scene::Scene>& iScene) { setContext(iScene); }

void SceneHierarchy::setContext(const shared<scene::Scene>& iContext) {
	m_inspector.flush(getCommandTarget());
	// The same scene again (the sequencer taking the focus from it) keeps its selection.
	if (iContext == m_context)
		return;
	m_context = iContext;
	clearSelection();
	m_visibleOrder.clear();
	m_nextOrder.clear();
}

void SceneHierarchy::setSelectedEntity(const scene::Entity& iEntity) {
	m_selection = iEntity;
	m_selected.clear();
	if (iEntity)
		m_selected.push_back(iEntity.getUUID());
	m_anchor = iEntity ? iEntity.getUUID() : core::UUID{0};
}

void SceneHierarchy::clearSelection() {
	m_selection = {};
	m_selected.clear();
	m_anchor = core::UUID{0};
}

auto SceneHierarchy::isSelected(const core::UUID iUuid) const -> bool {
	return std::ranges::contains(m_selected, iUuid);
}

void SceneHierarchy::setSelectedEntities(const std::vector<core::UUID>& iUuids) {
	clearSelection();
	if (!m_context)
		return;
	for (const auto uuid: iUuids) {
		if (const auto entity = m_context->findEntityByUUID(uuid); entity && !isSelected(uuid)) {
			m_selected.push_back(uuid);
			m_selection = entity;
		}
	}
	m_anchor = m_selection ? m_selection.getUUID() : core::UUID{0};
}

void SceneHierarchy::selectClicked(const scene::Entity& iEntity) {
	const auto uuid = iEntity.getUUID();
	const auto& io = ImGui::GetIO();
	if (io.KeyCtrl) {
		if (isSelected(uuid)) {
			std::erase(m_selected, uuid);
			m_selection = m_selected.empty() ? scene::Entity{} : m_context->findEntityByUUID(m_selected.back());
		} else {
			m_selected.push_back(uuid);
			m_selection = iEntity;
		}
		m_anchor = uuid;
		return;
	}
	const auto from = std::ranges::find(m_visibleOrder, m_anchor);
	const auto to = std::ranges::find(m_visibleOrder, uuid);
	if (io.KeyShift && from != m_visibleOrder.end() && to != m_visibleOrder.end()) {
		const auto [first, last] = std::minmax(from, to);
		m_selected.clear();
		for (auto row = first; row <= last; ++row) m_selected.push_back(*row);
		// The clicked row is the primary one: last in the selection.
		std::erase(m_selected, uuid);
		m_selected.push_back(uuid);
		m_selection = iEntity;
		return;
	}
	setSelectedEntity(iEntity);
}

void SceneHierarchy::deleteSelection() {
	if (m_selected.empty())
		return;
	std::string ids;
	for (const auto uuid: m_selected) ids += std::format("{}{}", ids.empty() ? "" : " ", static_cast<uint64_t>(uuid));
	clearSelection();
	std::ignore = getCommandTarget().execute("entity.delete_many", {{"entities", ids}, {"children", false}});
}

void SceneHierarchy::copySelection() {
	if (m_selected.empty())
		return;
	std::string ids;
	for (const auto uuid: m_selected) ids += std::format("{}{}", ids.empty() ? "" : " ", static_cast<uint64_t>(uuid));
	const auto copied = getCommandTarget().execute("entity.copy", {{"entities", ids}});
	if (!copied)
		return;
	if (const auto found = copied->data.find("text"); found != copied->data.end())
		ImGui::SetClipboardText(std::get<std::string>(found->second).c_str());
}

void SceneHierarchy::pasteClipboard(const bool iUnderSelection) {
	const char* clipboard = ImGui::GetClipboardText();
	if (clipboard == nullptr || !std::string_view{clipboard}.starts_with("OwlCopy:"))
		return;
	commands::CommandArgs args{{"text", std::string{clipboard}}};
	if (iUnderSelection && m_selection)
		args.set("parent", entityArgOf(m_selection));
	const auto pasted = getCommandTarget().execute("entity.paste", args);
	if (!pasted)
		return;
	std::vector<core::UUID> created;
	if (const auto found = pasted->data.find("entities"); found != pasted->data.end()) {
		std::istringstream items{std::get<std::string>(found->second)};
		for (uint64_t uuid = 0; items >> uuid;) created.emplace_back(uuid);
	}
	setSelectedEntities(created);
}

void SceneHierarchy::reparentDropped(const uint64_t iDropped, const std::optional<scene::Entity>& iParent) {
	if (m_selected.size() > 1 && isSelected(core::UUID{iDropped})) {
		std::string ids;
		for (const auto uuid: m_selected)
			ids += std::format("{}{}", ids.empty() ? "" : " ", static_cast<uint64_t>(uuid));
		commands::CommandArgs args{{"entities", ids}};
		if (iParent)
			args.set("parent", entityArgOf(*iParent));
		std::ignore = getCommandTarget().execute("entity.reparent_many", args);
		return;
	}
	commands::CommandArgs args{{"entity", static_cast<int64_t>(iDropped)}};
	if (iParent)
		args.set("parent", entityArgOf(*iParent));
	std::ignore = getCommandTarget().execute("entity.reparent", args);
}

void SceneHierarchy::onImGuiRender() {
	g_lastHoveredComponentName.clear();
	renderHierarchy();
	renderProperties();
}

auto SceneHierarchy::lastHoveredComponentName() -> const std::string& { return g_lastHoveredComponentName; }

// Function displaying the Hierarchy panel.
void SceneHierarchy::renderHierarchy() {
	m_visibleOrder = std::move(m_nextOrder);
	m_nextOrder.clear();
	const bool overridden = mp_activeDocument != nullptr && mp_activeDocument->overridesHierarchyPanel();
	const std::string title = panelWindow::title(
			gui::icon::listTree, overridden ? mp_activeDocument->hierarchyPanelTitle() : std::string{"Scene Hierarchy"},
			panelWindow::hierarchy);
	ImGui::Begin(title.c_str());

	if (overridden) {
		mp_activeDocument->renderHierarchyPanel();
		ImGui::End();
		return;
	}

	if (m_context) {
		// Rows are the only lists where the selection takes the accent; headers and combos stay grey.
		ImGui::PushStyleColor(ImGuiCol_Header, gui::vec(gui::UiLayer::getTheme().getSelection()));
		renderHierarchyToolbar();
		if (!m_searchFilter.empty()) {
			renderSearchResults();
			ImGui::PopStyleColor();
			ImGui::End();
			return;
		}
		if (ImGui::IsMouseDown(0) && ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered())
			clearSelection();

		// Right-click on blank space
		ImGui::PushID("...");
		if (ImGui::BeginPopupContextWindow(nullptr, 1)) {
			if (gui::widgets::menuItem({.glyph = gui::icon::plus, .label = "Create Empty Entity"})) {
				std::ignore = getCommandTarget().execute("entity.create", {});
			}
			drawCreateLightMenu(getCommandTarget(), std::nullopt);
			drawCreateEffectsMenu(getCommandTarget(), std::nullopt);
			drawCreateAudioMenu(getCommandTarget(), std::nullopt);
			drawCreatePluginMenu(getCommandTarget());
			ImGui::EndPopup();
		}
		ImGui::PopID();

		if (gui::widgets::treeRow("root", {.label = "Scene",
										   .glyph = gui::icon::clapperboard,
										   .glyphColor = gui::UiLayer::getTheme().accent,
										   .hasChildren = true,
										   .defaultOpen = true})
					.open) {
			// Drop target on root node: unparent dragged entity.
			if (ImGui::BeginDragDropTarget()) {
				if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("HIERARCHY_ENTITY")) {
					reparentDropped(*static_cast<const uint64_t*>(payload->Data), std::nullopt);
				}
				ImGui::EndDragDropTarget();
			}
			renderRootEntities();
			gui::widgets::endTreeRow();
		}
		ImGui::PopStyleColor();
	} else {
		std::ignore = gui::widgets::emptyState(gui::icon::listTree, "No scene",
											   "The active document has no entities. Open a scene to see them here.");
	}
	ImGui::End();
}

void SceneHierarchy::renderHierarchyToolbar() {
	if (gui::widgets::button("addEntity", {.glyph = gui::icon::plus,
										   .label = "Add",
										   .tooltip = "Add entity",
										   .description = "Create an empty entity, or a child of the selection."}))
		ImGui::OpenPopup("##addEntity");
	if (ImGui::BeginPopup("##addEntity")) {
		if (gui::widgets::menuItem({.glyph = gui::icon::box, .label = "Empty entity"}))
			std::ignore = getCommandTarget().execute("entity.create", {});
		if (gui::widgets::menuItem({.glyph = gui::icon::listTree,
									.label = "Child of the selection",
									.enabled = static_cast<bool>(m_selection)}))
			std::ignore = getCommandTarget().execute(
					"entity.create", {{"parent", static_cast<int64_t>(static_cast<uint64_t>(m_selection.getUUID()))}});
		drawCreateLightMenu(getCommandTarget(), std::nullopt);
		drawCreateEffectsMenu(getCommandTarget(), std::nullopt);
		drawCreateAudioMenu(getCommandTarget(), std::nullopt);
		ImGui::EndPopup();
	}
	ImGui::SameLine();
	std::ignore = gui::widgets::searchField("##hierarchySearch", m_searchFilter, "Search entities");
	ImGui::Separator();
}

void SceneHierarchy::renderSearchResults() {
	size_t matches = 0;
	for (const auto& entity: m_context->getAllEntities()) {
		if (!entity.hasComponent<Tag>())
			continue;
		const auto& tag = entity.getComponent<Tag>().tag;
		if (!gui::widgets::matchesFilter(tag, m_searchFilter))
			continue;
		++matches;
		ImGui::PushID(static_cast<int>(static_cast<uint32_t>(entity)));
		if (ImGui::Selectable(tag.c_str(), isSelected(entity.getUUID())))
			selectClicked(entity);
		ImGui::PopID();
	}
	if (matches == 0)
		std::ignore = gui::widgets::emptyState(gui::icon::search, "No entity matches",
											   "Check the spelling, or clear the search to see the whole scene.");
}

namespace {

auto effectiveLayerName(const scene::Entity& iEntity, const std::string& iFirstLayerName) -> std::string {
	if (!iEntity.hasComponent<RendererTag>())
		return iFirstLayerName;
	const auto& name = iEntity.getComponent<RendererTag>().rendererName;
	return name.empty() ? iFirstLayerName : name;
}

}// namespace

void SceneHierarchy::dropEntityOnLayer(const std::string& iName) const {
	if (ImGui::BeginDragDropTarget()) {
		if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("HIERARCHY_ENTITY")) {
			const uint64_t droppedUuid = *static_cast<const uint64_t*>(payload->Data);
			std::ignore = getCommandTarget().execute("entity.set_layer",
													 {{"entity", static_cast<int64_t>(droppedUuid)}, {"layer", iName}});
		}

		ImGui::EndDragDropTarget();
	}
}

void SceneHierarchy::renderUnroutedEntities(const std::vector<scene::Entity>& iUnrouted) {
	ImGui::PushID("__unrouted__");

	const std::string countText = std::format("{}", iUnrouted.size());
	const bool open = gui::widgets::treeRow("##layer_unrouted", {.label = "(iUnrouted)",
																 .glyph = gui::icon::triangleAlert,
																 .glyphColor = gui::UiLayer::getTheme().warning,
																 .trailing = countText.c_str(),
																 .labelColor = gui::UiLayer::getTheme().warning,
																 .hasChildren = true,
																 .defaultOpen = true})
							  .open;
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_NoSharedDelay))

		ImGui::SetTooltip("These root entities have a RendererTag whose name does not match\n"
						  "any active layer — they will be skipped at render time.");
	if (open) {
		for (auto entity: iUnrouted) drawEntityNode(entity);

		gui::widgets::endTreeRow();
	}

	ImGui::PopID();
}

void SceneHierarchy::renderRootEntities() {
	const auto& stack = appRenderer().getRenderStack();
	const auto& layers = stack.getLayers();
	const auto roots = m_context->getRootEntities();
	// 0 or 1 layer → flat list, no extra nesting.
	if (layers.size() < 2) {
		for (auto entity: roots) drawEntityNode(entity);
		return;
	}

	const std::string firstLayerName = layers.front()->getName();
	std::unordered_map<std::string, std::vector<scene::Entity>> bucketed;
	std::vector<scene::Entity> unrouted;
	for (auto entity: roots) {
		const std::string effective = effectiveLayerName(entity, firstLayerName);
		const bool known =
				std::ranges::any_of(layers, [&](const auto& l) -> bool { return l->getName() == effective; });
		if (known)
			bucketed[effective].push_back(entity);
		else
			unrouted.push_back(entity);
	}
	for (const auto& layer: layers) {
		const auto& name = layer->getName();
		const auto count = bucketed.contains(name) ? bucketed.at(name).size() : 0u;
		const std::string countText = std::format("{}", count);

		ImGui::PushID(name.c_str());
		const bool open = gui::widgets::treeRow("##layer", {.label = name.c_str(),
															.glyph = gui::icon::layers,
															.glyphColor = kindColor(0xe8c15a),
															.trailing = countText.c_str(),
															.hasChildren = true,
															.defaultOpen = true})
								  .open;
		dropEntityOnLayer(name);
		if (open) {
			if (const auto it = bucketed.find(name); it != bucketed.end()) {
				for (auto entity: it->second) drawEntityNode(entity);
			}

			gui::widgets::endTreeRow();
		}

		ImGui::PopID();
	}

	if (!unrouted.empty())
		renderUnroutedEntities(unrouted);
}

// NOLINTNEXTLINE(misc-no-recursion)
void SceneHierarchy::drawEntityNode(const scene::Entity& iEntity) {
	const auto& theme = gui::UiLayer::getTheme();
	const auto& tag = iEntity.getComponent<Tag>().tag;
	const auto& [parentId, childrenIds] = iEntity.getComponent<Hierarchy>();
	const bool hasChildren = !childrenIds.empty();
	auto& [gameVisible, editorVisible, gameplay] = iEntity.getComponent<Visibility>();
	const bool isPartOfPrefab = static_cast<bool>(findPrefabRoot(iEntity, *m_context));
	const auto kind = entityKind(iEntity, hasChildren);
	const std::string countText = hasChildren ? std::format("{}", childrenIds.size()) : std::string{};
	auto labelColor = isPartOfPrefab ? theme.info : math::vec4{0.f, 0.f, 0.f, 0.f};
	if (!editorVisible)
		labelColor = theme.textDisabled;

	m_nextOrder.push_back(iEntity.getUUID());
	ImGui::PushID(static_cast<int>(static_cast<uint32_t>(iEntity)));
	const auto row = gui::widgets::treeRow("##node", {.label = tag.c_str(),
													  .glyph = kind.glyph,
													  .glyphColor = kindColor(kind.color),
													  .trailing = hasChildren ? countText.c_str() : nullptr,
													  .labelColor = labelColor,
													  .selected = isSelected(iEntity.getUUID()),
													  .hasChildren = hasChildren,
													  .defaultOpen = true});
	const bool open = row.open;
	const bool treeNodeClicked = row.clicked;

	// Bind context menu to the row (must be right after it).
	ImGui::OpenPopupOnItemClick("EntityContext", ImGuiPopupFlags_MouseButtonRight);

	// Drag source for reparenting.
	if (ImGui::BeginDragDropSource()) {
		const uint64_t uuid = iEntity.getUUID();
		ImGui::SetDragDropPayload("HIERARCHY_ENTITY", &uuid, sizeof(uuid));
		gui::widgets::dragPreview(kind.glyph, tag.c_str(), "Entity");
		ImGui::EndDragDropSource();
	}

	// Drop target for reparenting.
	if (ImGui::BeginDragDropTarget()) {
		if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("HIERARCHY_ENTITY")) {
			const uint64_t droppedUuid = *static_cast<const uint64_t*>(payload->Data);
			if (core::UUID{droppedUuid} != iEntity.getUUID())
				reparentDropped(droppedUuid, iEntity);
		}
		ImGui::EndDragDropTarget();
	}

	// Visibility switches on the right of every row.
	{
		gui::UiLayer::pushTextStyle(gui::TextStyle::Label);
		const ImVec2 cursor = ImGui::GetCursorScreenPos();
		const float side = row.max.y() - row.min.y();
		const auto toggleButton = [&](const char* iId, const char* iGlyph, bool& ioFlag, const char* iTip,
									  const float iX) -> void {
			ImGui::SetCursorScreenPos({iX, row.min.y()});
			if (ImGui::InvisibleButton(iId, {side, side}))
				ioFlag = !ioFlag;
			const bool hovered = ImGui::IsItemHovered();
			const auto glyphSize = ImGui::CalcTextSize(iGlyph);
			auto color = ioFlag ? theme.textMuted : theme.textDisabled;
			if (hovered)
				color = theme.text;
			ImGui::GetWindowDrawList()->AddText({std::floor(iX + (side - glyphSize.x) * 0.5f),
												 std::floor(row.min.y() + (side - glyphSize.y) * 0.5f)},
												ImGui::GetColorU32(gui::vec(color)), iGlyph);
			gui::widgets::itemTooltip(iTip);
		};
		const float right = row.max.x() - 4.f;
		const bool wasEditorVisible = editorVisible;
		const bool wasGameVisible = gameVisible;
		toggleButton("##edVis", editorVisible ? gui::icon::eye : gui::icon::eyeOff, editorVisible,
					 "Visible in the editor", right - side * 2.f);
		toggleButton("##gameVis", gameVisible ? gui::icon::video : gui::icon::videoOff, gameVisible,
					 "Visible in the game", right - side);
		if (editorVisible != wasEditorVisible || gameVisible != wasGameVisible)
			m_context->markVisibilityChanged();
		ImGui::SetCursorScreenPos(cursor);
		gui::UiLayer::popTextStyle();
	}

	drawEntityContextMenu(iEntity, hasChildren, parentId);

	if (open) {
		// Recursively draw children.
		for (const auto childId: childrenIds) {
			if (const auto child = m_context->findEntityByUUID(childId); child)
				drawEntityNode(child);
		}
		gui::widgets::endTreeRow();
	}

	ImGui::PopID();

	if (treeNodeClicked)
		selectClicked(iEntity);
}

// NOLINTNEXTLINE(readability-function-cognitive-complexity)
void SceneHierarchy::drawEntityContextMenu(const scene::Entity& iEntity, const bool iHasChildren,
										   const core::UUID iParentId) {
	if (!ImGui::BeginPopup("EntityContext"))
		return;
	gui::widgets::menuHeader(iEntity.getName().c_str(), "Entity");
	// --- Create ---
	const auto target = getCommandTarget();
	const commands::ArgValue entityArg = static_cast<int64_t>(static_cast<uint64_t>(iEntity.getUUID()));
	if (gui::widgets::menuItem({.glyph = gui::icon::plus, .label = "Create Root Entity"}))
		std::ignore = target.execute("entity.create", {});
	if (gui::widgets::menuItem({.glyph = gui::icon::plus, .label = "Create Child Entity"}))
		std::ignore = target.execute("entity.create", {{"name", std::string{"Child Entity"}}, {"parent", entityArg}});
	drawCreateLightMenu(target, std::optional<commands::ArgValue>{entityArg});
	drawCreateEffectsMenu(target, std::optional<commands::ArgValue>{entityArg},
						  iEntity.hasComponent<scene::component::Planet>());
	drawCreateAudioMenu(target, std::optional<commands::ArgValue>{entityArg});

	ImGui::Separator();
	// --- Duplicate ---
	if (gui::widgets::menuItem({.glyph = gui::icon::copy, .label = "Duplicate Entity"}))
		std::ignore = target.execute("entity.duplicate", {{"entity", entityArg}});
	if (iHasChildren && gui::widgets::menuItem({.glyph = gui::icon::copy, .label = "Duplicate Subtree"}))
		std::ignore = target.execute("entity.duplicate", {{"entity", entityArg}, {"children", true}});

	if (!isSelected(iEntity.getUUID()))
		setSelectedEntity(iEntity);
	if (gui::widgets::menuItem({.glyph = gui::icon::copy, .label = "Copy"}))
		copySelection();
	if (gui::widgets::menuItem({.glyph = gui::icon::clipboardPaste, .label = "Paste as Child"}))
		pasteClipboard(true);

	// --- Prefab ---
	ImGui::Separator();
	if (isPrefabRoot(iEntity)) {
		const auto prefabFullPath = resolvePrefabPath(iEntity.getComponent<PrefabLink>());
		const bool prefabExists = !prefabFullPath.empty();
		const bool outdated =
				prefabExists && scene::PrefabSerializer::isOutdated(prefabFullPath, iEntity.getComponent<PrefabLink>());
		if (gui::widgets::menuItem({.glyph = gui::icon::refreshCw,
									.label = outdated ? "Update from Prefab (changed)" : "Update from Prefab",
									.enabled = prefabExists})) {
			std::ignore =
					target.execute("prefab.update", {{"entity", entityArg}, {"path", prefabFullPath.generic_string()}});
		}
		if (gui::widgets::menuItem(
					{.glyph = gui::icon::rotateCcw, .label = "Revert to Prefab", .enabled = prefabExists}))
			std::ignore =
					target.execute("prefab.revert", {{"entity", entityArg}, {"path", prefabFullPath.generic_string()}});

		ImGui::Separator();
		if (gui::widgets::menuItem({.glyph = gui::icon::unlink, .label = "Unlink Prefab"}))
			std::ignore = target.execute("component.remove",
										 {{"entity", entityArg}, {"component", std::string{PrefabLink::name()}}});

		ImGui::Separator();
	}
	if (gui::widgets::menuItem({.glyph = gui::icon::packagePlus, .label = "Create Prefab..."})) {
		if (const auto filepath = platform::FileDialog::saveFile("Owl Prefab (*.owlprefab)|owlprefab\n");
			!filepath.empty())
			if (const auto done =
						target.execute("prefab.create", {{"entity", entityArg}, {"path", filepath.generic_string()}});
				!done)
				OWL_ERROR("SceneHierarchy: Prefab '{}' was not created: {}.", filepath.string(), done.error().message)
	}
	// --- HUD: a root canvas moves to an `.owlhud` the scene then draws.
	if (iEntity.hasComponent<scene::component::Canvas>() && iParentId == core::UUID{0}) {
		if (gui::widgets::menuItem({.glyph = gui::icon::packagePlus, .label = "Extract Canvas to .owlhud..."})) {
			if (const auto filepath = platform::FileDialog::saveFile("Owl HUD (*.owlhud)|owlhud\n");
				!filepath.empty()) {
				if (m_selection == iEntity)
					clearSelection();
				if (const auto done = target.execute("hud.extract_canvas",
													 {{"entity", entityArg}, {"path", filepath.generic_string()}});
					!done)
					OWL_ERROR("SceneHierarchy: Canvas not extracted: {}.", done.error().message)
			}
		}
	}
	// --- Camera quick actions, run on the active viewport.
	if (iEntity.hasComponent<scene::component::Camera>() && mp_parentEditor != nullptr) {
		ImGui::Separator();
		if (gui::widgets::menuItem({.glyph = gui::icon::video, .label = "Camera Viewpoint"})) {
			mp_parentEditor->setSelectedEntity(iEntity);
			std::ignore = mp_parentEditor->runAction("view.cameraViewpoint");
		}
		if (gui::widgets::menuItem({.glyph = gui::icon::move3d, .label = "Pilot Camera"})) {
			mp_parentEditor->setSelectedEntity(iEntity);
			std::ignore = mp_parentEditor->runAction("view.pilotCamera");
		}
	}
	// --- Tilemap quick action: open the referenced asset in the tilemap editor.
	if (iEntity.hasComponent<scene::component::Tilemap>() && mp_parentEditor != nullptr) {
		const auto& tilemap = iEntity.getComponent<scene::component::Tilemap>();
		if (!tilemap.tilemapPath.empty()) {
			ImGui::Separator();
			if (gui::widgets::menuItem({.glyph = gui::icon::grid3x3, .label = "Open in Tilemap Editor"})) {
				const auto& app = app::Application::get();
				std::filesystem::path resolved;
				for (const auto& [title, assetsPath]: app.getAssetDirectories()) {
					if (const auto candidate = assetsPath / tilemap.tilemapPath; exists(candidate)) {
						resolved = candidate;
						break;
					}
				}
				if (!resolved.empty())
					mp_parentEditor->requestDeferredOpen(resolved);
				else
					OWL_CORE_ERROR("SceneHierarchy: Tilemap '{}' is in no asset folder.", tilemap.tilemapPath.string())
			}
		}
	}

	// --- Hierarchy ---
	if (iParentId != core::UUID{0}) {
		if (gui::widgets::menuItem({.glyph = gui::icon::arrowUp, .label = "Unparent"}))
			std::ignore = target.execute("entity.reparent", {{"entity", entityArg}});
	}
	if (auto* scene = iEntity.getScene(); scene != nullptr && ImGui::BeginMenu("Attach to Socket")) {
		bool any = false;
		for (const auto handle: scene->view<scene::component::Tag>()) {
			const scene::Entity owner{handle, scene};
			if (owner == iEntity)
				continue;
			const auto sockets = scene->getSocketNames(owner);
			if (sockets.empty() ||
				!ImGui::BeginMenu(
						std::format("{}##{}", owner.getName(), static_cast<uint64_t>(owner.getUUID())).c_str()))
				continue;
			any = true;
			for (const auto& socket: sockets) {
				if (ImGui::MenuItem(socket.c_str()))
					std::ignore =
							target.execute("entity.attach_socket",
										   {{"entity", entityArg},
											{"owner", static_cast<int64_t>(static_cast<uint64_t>(owner.getUUID()))},
											{"socket", socket}});
			}
			ImGui::EndMenu();
		}
		if (!any)
			ImGui::TextDisabled("No entity has a socket: add Mesh Sockets or a mesh with socket_ nodes.");
		ImGui::EndMenu();
	}
	if (iEntity.hasComponent<scene::component::SocketAttachment>() &&
		gui::widgets::menuItem({.glyph = gui::icon::arrowUp, .label = "Release from Socket"}))
		std::ignore = target.execute("entity.detach_socket", {{"entity", entityArg}});

	ImGui::Separator();
	// --- Delete ---
	const bool deleteOne = gui::widgets::menuItem({.glyph = gui::icon::trash2,
												   .label = iHasChildren ? "Delete Entity Only" : "Delete Entity",
												   .danger = true});
	const bool deleteAll =
			iHasChildren &&
			gui::widgets::menuItem({.glyph = gui::icon::trash2, .label = "Delete with Children", .danger = true});
	if (deleteOne || deleteAll) {
		if (isSelected(iEntity.getUUID()))
			std::erase(m_selected, iEntity.getUUID());
		if (m_selection == iEntity)
			m_selection = m_selected.empty() ? scene::Entity{} : m_context->findEntityByUUID(m_selected.back());
		std::ignore = target.execute("entity.delete", {{"entity", entityArg}, {"children", deleteAll}});
	}
	if (const auto label = std::format("Delete the {} Selected Entities", m_selected.size());
		m_selected.size() > 1 && isSelected(iEntity.getUUID()) &&
		gui::widgets::menuItem({.glyph = gui::icon::trash2, .label = label.c_str(), .danger = true}))
		deleteSelection();

	ImGui::EndPopup();
}

// Function displaying the Entity Property panel.
void SceneHierarchy::renderProperties() {
	const std::string title = panelWindow::title(
			gui::icon::slidersHorizontal,
			mp_activeDocument != nullptr ? mp_activeDocument->propertiesPanelTitle() : std::string{"Properties"},
			panelWindow::properties);
	ImGui::Begin(title.c_str());
	if (mp_activeDocument != nullptr && mp_activeDocument->overridesGlobalPanels()) {
		m_inspector.flush(getCommandTarget());
		mp_activeDocument->renderPropertiesPanel();
	} else {
		m_inspector.beginFrame(m_selection, getCommandTarget());
		if (m_selection) {
			gui::UiLayer::pushTextStyle(gui::TextStyle::Label);
			drawComponents(m_selection);
			gui::UiLayer::popTextStyle();
		} else if (m_context) {
			std::ignore = gui::widgets::emptyState(gui::icon::mousePointer2, "No entity selected",
												   "Click an entity in the viewport or in the Hierarchy to edit its "
												   "components here.");
		} else {
			std::ignore = gui::widgets::emptyState(gui::icon::slidersHorizontal, "Nothing to inspect",
												   "The active document has no properties here.");
		}
		m_inspector.endFrame(getCommandTarget());
	}
	ImGui::End();
}

namespace {
template<typename>
constexpr bool isRaycastOnlyComponent = false;
template<>
constexpr bool isRaycastOnlyComponent<scene::component::RaycastDoor> = true;
template<>
constexpr bool isRaycastOnlyComponent<scene::component::RaycastPushWall> = true;

template<typename>
constexpr bool isUiOnlyComponent = false;
template<>
constexpr bool isUiOnlyComponent<scene::component::UiButton> = true;
template<>
constexpr bool isUiOnlyComponent<scene::component::UiCheckbox> = true;
template<>
constexpr bool isUiOnlyComponent<scene::component::UiDropdown> = true;
template<>
constexpr bool isUiOnlyComponent<scene::component::UiImage> = true;
template<>
constexpr bool isUiOnlyComponent<scene::component::UiPanel> = true;
template<>
constexpr bool isUiOnlyComponent<scene::component::UiProgressBar> = true;
template<>
constexpr bool isUiOnlyComponent<scene::component::UiRect> = true;
template<>
constexpr bool isUiOnlyComponent<scene::component::UiSlider> = true;
template<>
constexpr bool isUiOnlyComponent<scene::component::UiText> = true;
template<>
constexpr bool isUiOnlyComponent<scene::component::UiWindow> = true;
template<>
constexpr bool isUiOnlyComponent<scene::component::UiLayout> = true;
template<>
constexpr bool isUiOnlyComponent<scene::component::UiTooltip> = true;
template<>
constexpr bool isUiOnlyComponent<scene::component::UiToolCursor> = true;
template<>
constexpr bool isUiOnlyComponent<scene::component::UiFocus> = true;
template<>
constexpr bool isUiOnlyComponent<scene::component::UiScrollView> = true;
template<>
constexpr bool isUiOnlyComponent<scene::component::UiList> = true;
template<>
constexpr bool isUiOnlyComponent<scene::component::UiTable> = true;
template<>
constexpr bool isUiOnlyComponent<scene::component::UiTree> = true;
template<>
constexpr bool isUiOnlyComponent<scene::component::UiDragDrop> = true;
template<>
constexpr bool isUiOnlyComponent<scene::component::UiPlot> = true;
template<>
constexpr bool isUiOnlyComponent<scene::component::UiLine> = true;

auto layerTypeKeyForEntity(const scene::Entity& iEntity) -> std::string {
	const auto& stack = appRenderer().getRenderStack();
	if (stack.isEmpty())
		return {};
	shared<renderer::RenderLayer> layer;
	if (iEntity.hasComponent<scene::component::RendererTag>()) {
		const auto& tag = iEntity.getComponent<scene::component::RendererTag>();
		if (!tag.rendererName.empty())
			layer = stack.findByName(tag.rendererName);
	}
	if (!layer)
		layer = stack.getDefaultLayer();
	return layer ? std::string{layer->getTypeKey()} : std::string{};
}

template<isNamedComponent Comp>
void collectAddable(const scene::Entity& iEntity, const std::string& iLayerTypeKey, std::vector<std::string>& ioNames) {
	if constexpr (isRaycastOnlyComponent<Comp>) {
		if (!iLayerTypeKey.empty() && iLayerTypeKey != "RendererRaycast")
			return;
	}
	if constexpr (isUiOnlyComponent<Comp>) {
		if (!iLayerTypeKey.empty() && iLayerTypeKey != "Renderer2D")
			return;
	}
	if (!iEntity.hasComponent<Comp>())
		ioNames.emplace_back(Comp::name());
}

// The inspector drawers of the Owl Nest plugins and what draws their widgets.
struct PluginDrawers {
	session::PluginHost* host{nullptr};
	PluginUiRenderer* ui{nullptr};

	// Draws the body of a component a plugin has a drawer for; false when the editor draws it itself.
	[[nodiscard]] auto draw(const scene::Entity& iEntity, const std::string& iKey) const -> bool {
		if (host == nullptr || ui == nullptr ||
			host->findContribution(session::PluginContributionKind::Drawer, iKey) == nullptr)
			return false;
		ui->begin(iKey, true);
		std::ignore = host->drawComponent(iEntity, iKey, *ui);
		ui->end();
		return true;
	}
};

// The inspector edits in place: a visibility edit tells the scene.
template<isNamedComponent T>
void drawProps(T& ioComponent, scene::Entity& ioEntity) {
	if constexpr (std::same_as<T, scene::component::Visibility>) {
		const scene::component::Visibility before = ioComponent;
		gui::component::renderProps(ioComponent);
		if (before != ioComponent)
			ioEntity.getScene()->markVisibilityChanged();
	} else if constexpr (requires { gui::component::renderProps(ioComponent, ioEntity); }) {
		gui::component::renderProps(ioComponent, ioEntity);
	} else {
		gui::component::renderProps(ioComponent);
	}
}

template<isNamedComponent T>
void drawComponent(scene::Entity& ioEntity, const commands::CommandTarget& iCommands, InspectorEditTracker& ioInspector,
				   const PluginDrawers& iPlugins) {
	if (ioEntity.hasComponent<T>()) {
		ImGui::PushID(T::name());
		auto& component = ioEntity.getComponent<T>();
		const auto header = gui::widgets::sectionHeader(T::name(), componentIconName(T::name()));
		const bool open = header.open;
		const bool overridden = isComponentOverridden(ioEntity, T::key());
		if (overridden)
			drawOverrideMarker(header);

		// Track which component header is currently hovered so F1 can open the matching help page.
		if (header.hovered)
			g_lastHoveredComponentName = T::name();
		if (header.menuClicked)
			ImGui::OpenPopup("ComponentSettings");
		bool removeComponent = false;
		bool revertComponent = false;
		if (ImGui::BeginPopup("ComponentSettings")) {
			if (overridden && ImGui::MenuItem("Revert this component"))
				revertComponent = true;
			if (ImGui::MenuItem("Remove component"))
				removeComponent = true;
			ImGui::EndPopup();
		}
		// A plugin drawer edits through commands of its own: the edit tracker stays out of it.
		if (open && !iPlugins.draw(ioEntity, std::string{T::key()})) {
			ioInspector.beginComponent(ioEntity, T::key());
			drawProps(component, ioEntity);
			ioInspector.endComponent(T::key(), T::name(), iCommands);
		}
		if (open)
			gui::widgets::endSection();
		if (revertComponent)
			revertComponentToPrefab(ioEntity, T::key(), iCommands);
		if (removeComponent)
			std::ignore = iCommands.execute("component.remove",
											{{"entity", entityArgOf(ioEntity)}, {"component", std::string{T::name()}}});
		ImGui::PopID();
	}
}

// The components the Add Component menu offers: the optional engine ones the entity lacks, then those of the game.
template<typename... Component>
auto addableComponents(const scene::Entity& iEntity, const std::string& iLayerTypeKey, const std::tuple<Component...>&)
		-> std::vector<std::string> {
	std::vector<std::string> names;
	const auto addOne = [&]<typename Comp>() -> void {
		if constexpr (isNamedComponent<Comp> && scene::component::traitsOf<Comp>().optional)
			collectAddable<Comp>(iEntity, iLayerTypeKey, names);
	};
	(..., addOne.template operator()<Component>());
	for (const auto& desc: scene::ComponentRegistry::getAll())
		if (!desc.builtin && desc.optional && !desc.has(iEntity))
			names.push_back(desc.name);
	return names;
}

template<isNamedComponent... Component>
void drawComponentsFromTuple(scene::Entity& ioEntity, const commands::CommandTarget& iCommands,
							 InspectorEditTracker& ioInspector, const PluginDrawers& iPlugins,
							 const std::tuple<Component...>&) {
	(..., drawComponent<Component>(ioEntity, iCommands, ioInspector, iPlugins));
}

void drawGameComponents(scene::Entity& ioEntity, const commands::CommandTarget& iCommands,
						InspectorEditTracker& ioInspector, const PluginDrawers& iPlugins) {
	for (const auto& desc: scene::ComponentRegistry::getAll()) {
		if (desc.builtin || !desc.has(ioEntity))
			continue;
		ImGui::PushID(desc.key.c_str());
		const auto header =
				gui::widgets::sectionHeader(desc.name.c_str(), componentIconName(desc.name.c_str()), desc.optional);
		const bool open = header.open;
		if (header.menuClicked)
			ImGui::OpenPopup("ComponentSettings");
		if (ImGui::BeginPopup("ComponentSettings")) {
			if (desc.optional && ImGui::MenuItem("Remove component"))
				std::ignore = iCommands.execute("component.remove",
												{{"entity", entityArgOf(ioEntity)}, {"component", desc.name}});
			ImGui::EndPopup();
		}
		if (open && !iPlugins.draw(ioEntity, desc.key)) {
			ioInspector.beginComponent(ioEntity, desc.key);
			if (desc.inspect)
				std::ignore = desc.inspect(ioEntity);
			else if (auto* scripted = scene::ScriptedComponents::get(ioEntity, desc.key); scripted != nullptr)
				gui::component::renderProps(*scripted);
			else
				ImGui::TextDisabled("No inspector registered for this component.");
			ioInspector.endComponent(desc.key, desc.name, iCommands);
		}
		if (open)
			gui::widgets::endSection();
		ImGui::PopID();
	}
}

// The components of a pack that is not mounted, kept as text and written back: shown greyed, read only.
void drawUnknownComponents(const scene::Entity& iEntity) {
	if (!iEntity.hasComponent<scene::component::UnknownComponents>())
		return;
	const auto& unknown = iEntity.getComponent<scene::component::UnknownComponents>();
	for (const auto& entry: unknown.entries) {
		ImGui::PushID(entry.key.c_str());
		const auto title = std::format("Unknown component (pack missing): {}", entry.key);
		if (gui::widgets::sectionHeader(title.c_str(), nullptr, false).open) {
			ImGui::BeginDisabled();
			ImGui::TextWrapped("No mounted pack declares '%s': the component is kept as read and saved back "
							   "unchanged. Mount its pack to edit it.",
							   entry.key.c_str());
			ImGui::TextUnformatted(entry.yaml.c_str());
			ImGui::EndDisabled();
			gui::widgets::endSection();
		}
		ImGui::PopID();
	}
}

}// namespace

void SceneHierarchy::drawComponents(const scene::Entity& iEntity) {
	gui::component::setInspectedScene(m_context.get());
	if (iEntity.hasComponent<Tag>()) {
		auto& tag = iEntity.getComponent<Tag>().tag;
		const auto frameTag = tag;
		const auto& theme = gui::UiLayer::getTheme();
		const bool hasChildren =
				iEntity.hasComponent<Hierarchy>() && !iEntity.getComponent<Hierarchy>().childrenIds.empty();
		const auto kind = entityKind(iEntity, hasChildren);
		const float box = std::round(ImGui::GetFrameHeight() * 1.2f);
		ImGui::Dummy({box, box});
		{
			const ImVec2 min = ImGui::GetItemRectMin();
			auto* draw = ImGui::GetWindowDrawList();
			draw->AddRectFilled(min, {min.x + box, min.y + box}, ImGui::GetColorU32(gui::vec(theme.surface3)),
								theme.frameRounding);
			const ImVec2 glyphSize = ImGui::CalcTextSize(kind.glyph);
			draw->AddText(
					{std::floor(min.x + (box - glyphSize.x) * 0.5f), std::floor(min.y + (box - glyphSize.y) * 0.5f)},
					ImGui::GetColorU32(gui::vec(kindColor(kind.color))), kind.glyph);
		}
		ImGui::SameLine();
		const float addWidth = ImGui::CalcTextSize("Add").x + ImGui::GetFontSize() * 2.6f;
		ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - addWidth - ImGui::GetStyle().ItemSpacing.x);
		ImGui::SetCursorPosY(ImGui::GetCursorPosY() + std::floor((box - ImGui::GetFrameHeight()) * 0.5f));
		gui::UiLayer::pushTextStyle(gui::TextStyle::Strong);
		ImGui::InputTextWithHint("##Tag", "Entity name", &tag);
		gui::UiLayer::popTextStyle();
		if (ImGui::IsItemActivated())
			m_renameBefore = frameTag;
		if (ImGui::IsItemDeactivatedAfterEdit() && m_renameBefore.has_value() && tag != *m_renameBefore) {
			const auto currentTag = tag;
			tag = *m_renameBefore;
			if (const auto renamed = getCommandTarget().execute(
						"entity.rename", {{"entity", entityArgOf(iEntity)}, {"name", currentTag}});
				!renamed)
				tag = currentTag;
		}
		if (ImGui::IsItemDeactivated())
			m_renameBefore.reset();
	}
	ImGui::SameLine();
	if (gui::widgets::button("addComponent", {.glyph = gui::icon::plus,
											  .label = "Add",
											  .tooltip = "Add component",
											  .description = "Pick a component to add to this entity.",
											  .primary = true}))
		ImGui::OpenPopup("AddComponent");
	gui::widgets::badge(std::format("{} {}", gui::icon::hash, static_cast<uint64_t>(iEntity.getUUID())).c_str());
	if (isComponentOverridden(iEntity, Tag::key())) {
		ImGui::SameLine();
		if (gui::widgets::iconButton("revertName", {.glyph = gui::icon::rotateCcw,
													.tooltip = "Revert the name",
													.description = "The name overrides the prefab: take the prefab "
																   "name back."}))
			revertComponentToPrefab(iEntity, Tag::key(), getCommandTarget());
	}

	const float menuHeight = ImGui::GetFontSize() * 30.f;
	ImGui::SetNextWindowSizeConstraints({ImGui::GetFontSize() * 16.f, 0.f}, {ImGui::GetFontSize() * 24.f, menuHeight});
	if (ImGui::BeginPopup("AddComponent")) {
		const auto names = addableComponents(m_selection, layerTypeKeyForEntity(m_selection),
											 scene::component::EngineComponents{});
		if (const auto picked = drawComponentMenu(names, m_componentFilter); !picked.empty()) {
			std::ignore = getCommandTarget().execute("component.add",
													 {{"entity", entityArgOf(m_selection)}, {"component", picked}});
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	}
	const PluginDrawers plugins{.host = mp_plugins, .ui = &m_pluginUi};
	drawComponentsFromTuple(m_selection, getCommandTarget(), m_inspector, plugins,
							gui::component::DrawableComponents{});
	drawGameComponents(m_selection, getCommandTarget(), m_inspector, plugins);
	drawUnknownComponents(m_selection);
}

}// namespace owl::nest::panel
