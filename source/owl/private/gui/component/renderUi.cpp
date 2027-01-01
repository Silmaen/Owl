/**
 * @file renderUi.cpp
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "renderHelpers.h"

#include "app/Application.h"
#include "app/EngineContext.h"
#include "gui/FontPreviewCache.h"
#include "gui/IconFont.h"
#include "gui/UiLayer.h"
#include "gui/component/render.h"
#include "gui/utils.h"
#include "gui/widgets/AssetField.h"
#include "gui/widgets/Badge.h"
#include "gui/widgets/Combo.h"
#include "gui/widgets/CurveEditor.h"
#include "gui/widgets/GradientEditor.h"
#include "gui/widgets/IconButton.h"
#include "gui/widgets/ImageTile.h"
#include "gui/widgets/PropertyGrid.h"
#include "gui/widgets/SectionHeader.h"
#include "gui/widgets/Toggle.h"
#include "input/ActionMap.h"
#include "math/trigonometry.h"
#include "renderer/MaterialLibrary.h"
#include "renderer/MeshCache.h"
#include "renderer/Renderer.h"
#include "renderer/RendererParticles.h"
#include "scene/ComponentRegistry.h"
#include "scene/HudTheme.h"
#include "scene/TilemapAsset.h"
#include "scene/Tileset.h"
#include "scene/ai/BehaviourTreeInstance.h"
#include "scene/nav/NavBake.h"
#include "scene/ui/HudLayout.h"
#include "script/ScriptEngine.h"
#include "script/visual/VisualScript.h"
#include "sound/AudioEffects.h"
#include "sound/Bus.h"
#include "sound/SoundCue.h"
#include "sound/SoundHelper.h"
#include "sound/SoundSystem.h"

#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <format>
#include <functional>
#include <initializer_list>
#include <numbers>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <variant>

using namespace owl::scene;
using namespace owl::scene::component;

namespace owl::gui::component {

using namespace detail;

namespace {
// Frame of the ratio units in reference pixels, from the last HUD layout (nothing when not laid out).
auto unitFrameOf(const Entity& iOwner) -> std::optional<UiRect::Frame> {
	const Scene* const scene = iOwner.getScene();
	if (scene == nullptr)
		return std::nullopt;
	const auto& layout = scene->getHudLayout();
	const auto* node = layout.findNode(static_cast<entt::entity>(iOwner));
	if (node == nullptr || node->scale <= 0.f)
		return std::nullopt;
	const math::vec2 screen =
			math::vec2{static_cast<float>(layout.getViewport().x()), static_cast<float>(layout.getViewport().y())} /
			node->scale;
	UiRect::Frame frame{.parent = {.position = {0.f, 0.f}, .size = screen}, .screen = screen};
	if (node->parent != scene::ui::HudNode::noParent) {
		const auto area = layout.getNodes()[node->parent].childArea();
		frame.parent = {.position = area.position / node->scale, .size = area.size / node->scale};
	}
	return frame;
}

// A number and its unit on one row: the value first, the unit selector at its right.
auto unitField(const char* iLabel, float& ioValue, UiRect::Unit& ioCurrent, UiRect::Unit& oPicked) -> bool {
	static constexpr float unitWidth = 112.f;
	const bool ratio = ioCurrent != UiRect::Unit::Pixels;
	bool picked = false;
	prop::row(iLabel, [&](const char* iId) -> bool {
		ImGui::SetNextItemWidth(-(unitWidth + ImGui::GetStyle().ItemSpacing.x));
		if (ratio)
			ImGui::DragFloat(iId, &ioValue, 0.005f, -10.f, 10.f, "%.3f");
		else
			ImGui::DragFloat(iId, &ioValue, 1.0f, -10000.f, 10000.f, "%.3f");
		ImGui::SameLine();
		ImGui::SetNextItemWidth(unitWidth);
		const std::string unitId = std::string{"##unit"} + iLabel;
		if (widgets::beginCombo(unitId.c_str(), std::string{magic_enum::enum_name(ioCurrent)}.c_str())) {
			for (const auto value: magic_enum::enum_values<UiRect::Unit>()) {
				if (ImGui::Selectable(std::string{magic_enum::enum_name(value)}.c_str(), value == ioCurrent)) {
					oPicked = value;
					picked = true;
				}
			}
			ImGui::EndCombo();
		}
		return picked;
	});
	return picked;
}

void textKeyPicker(std::string& ioKey) {
	const auto* context = app::Application::instanced() ? &app::Application::get().getEngineContext() : nullptr;
	if (prop::BeginCombo("Text Key", ioKey.empty() ? "(none)" : ioKey.c_str())) {
		if (ImGui::Selectable("(none)", ioKey.empty()))
			ioKey.clear();
		if (context != nullptr)
			for (const auto& entry: context->getLocalisation().strings) {
				const auto label = entry.table.empty() ? entry.key : std::format("{}  ({})", entry.key, entry.table);
				if (ImGui::Selectable(label.c_str(), entry.key == ioKey))
					ioKey = entry.key;
				if (ImGui::IsItemHovered())
					ImGui::SetTooltip("%s", std::string{context->translate(entry.key)}.c_str());
			}
		ImGui::EndCombo();
	}
	fieldTooltip("Localised text shown in place of Text, in the language of the game (strings of localisation.yml).");
	if (!ioKey.empty() && context != nullptr)
		ImGui::TextDisabled("%s: %s", context->getLanguage().c_str(), std::string{context->translate(ioKey)}.c_str());
}

using enum UiStyleProperty;

// A widget being inspected and the style of the inspected scene's theme it follows.
struct StyledWidget {
	UiStyleRef& ref;
	shared<const HudTheme> theme;
	const HudStyle* style = nullptr;
};

auto styledWidget(UiStyleRef& ioRef) -> StyledWidget {
	const Scene* scene = inspectedScene();
	StyledWidget widget{.ref = ioRef, .theme = scene != nullptr ? scene->getHudTheme() : nullptr, .style = nullptr};
	if (widget.theme && !ioRef.name.empty())
		widget.style = widget.theme->findStyle(ioRef.name);
	return widget;
}

auto colorData(math::vec4& ioColor) -> float* { return ioColor.data(); }

// The texture a node icon reference names, null when it is empty or no application runs.
auto nodeIcon(const std::string& iReference) -> shared<renderer::gpu::Texture2D> {
	if (iReference.empty() || !app::Application::instanced())
		return nullptr;
	return app::Application::get().getRenderer().getTexture(iReference);
}

// The style picker of a widget: the styles of the theme of the inspected scene.
void stylePicker(StyledWidget& ioWidget) {
	auto& name = ioWidget.ref.name;
	if (prop::BeginCombo("Style", name.empty() ? "(none)" : name.c_str())) {
		if (ImGui::Selectable("(none)", name.empty()))
			name.clear();
		if (ioWidget.theme)
			for (const auto& style: ioWidget.theme->styles)
				if (ImGui::Selectable(style.name.c_str(), style.name == name))
					name = style.name;
		ImGui::EndCombo();
	}
	fieldTooltip("Style of the HUD theme the widget follows (Scene Settings, else the project's default theme). A "
				 "property the style sets is read only here until its box is ticked to override it.");
	if (name.empty())
		return;
	if (!ioWidget.theme)
		ImGui::TextDisabled("No HUD theme: choose one in Scene Settings or Project Settings.");
	else if (ioWidget.theme->findStyle(name) == nullptr)
		ImGui::TextDisabled("The theme has no style '%s': the widget keeps its own values.", name.c_str());
}

// A field the style may set: an override box before it, the field read only while the style's value applies.
template<typename Draw>
void styled(StyledWidget& ioWidget, const UiStyleProperty iProperty, Draw&& iDraw) {
	if (ioWidget.style == nullptr || !ioWidget.style->defines(iProperty)) {
		std::forward<Draw>(iDraw)();
		return;
	}
	ImGui::PushID(static_cast<int>(iProperty));
	bool overridden = (ioWidget.ref.overrides & styleBit(iProperty)) != 0;
	if (ImGui::Checkbox("##override", &overridden)) {
		if (overridden)
			ioWidget.ref.overrides |= styleBit(iProperty);
		else
			ioWidget.ref.overrides &= ~styleBit(iProperty);
	}
	fieldTooltip("Override the style: unticked, the theme's value applies.");
	ImGui::SameLine();
	ImGui::BeginGroup();
	ImGui::BeginDisabled(!overridden);
	std::forward<Draw>(iDraw)();
	ImGui::EndDisabled();
	ImGui::EndGroup();
	ImGui::PopID();
}

void boxFields(UiBox& ioBox, const std::function<void(UiStyleProperty, const std::function<void()>&)>& iField) {
	iField(CornerRadius, [&ioBox]() -> void {
		prop::DragFloat("Corner Radius", &ioBox.cornerRadius, 0.5f, 0.f, 500.f, "%.1f");
		fieldTooltip("Radius of the rounded corners, in reference pixels (0: square).");
	});
	iField(Gradient, [&ioBox]() -> void {
		prop::ColorEdit4("Bottom Tint", colorData(ioBox.bottomTint));
		fieldTooltip("Multiplied with the fill colour at the bottom edge: a vertical gradient (white: flat).");
	});
	iField(Border, [&ioBox]() -> void {
		prop::DragFloat("Border Width", &ioBox.borderWidth, 0.1f, 0.f, 50.f, "%.1f");
		fieldTooltip("Border drawn inside the edge, in reference pixels (0: none).");
		prop::ColorEdit4("Border Color", colorData(ioBox.borderColor));
	});
	iField(Shadow, [&ioBox]() -> void {
		prop::ColorEdit4("Shadow Color", colorData(ioBox.shadowColor));
		fieldTooltip("Soft shadow drawn outside the box; a zero alpha draws none.");
		prop::DragFloat2("Shadow Offset", ioBox.shadowOffset.data(), 0.25f, -100.f, 100.f, "%.1f");
		fieldTooltip("Offset of the shadow, right and down, in reference pixels.");
		prop::DragFloat("Shadow Blur", &ioBox.shadowBlur, 0.25f, 0.f, 100.f, "%.1f");
	});
	iField(NineSlice, [&ioBox]() -> void {
		widgets::textureField("Nine-Slice", ioBox.texture);
		fieldTooltip(
				"Background texture tinted by the fill colour; its borders keep their size, the middle stretches.");
		if (ioBox.texture) {
			prop::DragFloat4("Slice Insets", ioBox.sliceInsets.data(), 0.5f, 0.f, 4096.f, "%.0f");
			fieldTooltip("Borders of the texture kept unstretched, in texture pixels: left, top, right, bottom.");
		}
	});
}

// The Box sub-section of a widget, each field behind the override box of its property.
void boxProps(StyledWidget& ioWidget, UiBox& ioBox) {
	if (!widgets::subHeader("Box"))
		return;
	boxFields(ioBox, [&ioWidget](const UiStyleProperty iProperty, const std::function<void()>& iDraw) -> void {
		styled(ioWidget, iProperty, iDraw);
	});
}

// A combo listing the UI entities of the scene by name, with a filter and a "none" entry.
void uiEntityPicker(const char* iLabel, core::UUID& ioTarget, const Entity& iOwner) {
	Scene* const scene = iOwner.getScene();
	const Entity current = scene != nullptr && ioTarget != core::UUID{0} ? scene->findEntityByUUID(ioTarget) : Entity{};
	std::string preview = ioTarget != core::UUID{0} ? "(missing)" : "(nearest)";
	if (current)
		preview = current.getName();
	if (!prop::BeginCombo(iLabel, preview.c_str()))
		return;
	static ImGuiTextFilter s_filter;
	s_filter.Draw("##filter", -FLT_MIN);
	if (ImGui::Selectable("(nearest)", ioTarget == core::UUID{0}))
		ioTarget = core::UUID{0};
	if (scene != nullptr) {
		for (const auto view = scene->view<UiRect, ID>(); const auto entity: view) {
			const Entity candidate{entity, scene};
			if (candidate == iOwner || !s_filter.PassFilter(candidate.getName().c_str()))
				continue;
			const auto uuid = view.get<ID>(entity).id;
			ImGui::PushID(static_cast<int>(static_cast<uint64_t>(uuid) & 0x7fffffff));
			if (ImGui::Selectable(candidate.getName().c_str(), uuid == ioTarget))
				ioTarget = uuid;
			ImGui::PopID();
		}
	}
	ImGui::EndCombo();
}

// The sound or cue a widget plays, typed or dropped from the content browser.
void clickSoundField(std::string& ioSound, const char* iTooltip) {
	prop::InputText("Click Sound", &ioSound);
	fieldTooltip(iTooltip);
	if (std::filesystem::path dropped; widgets::assetDropTarget(widgets::AssetKind::Sound, dropped))
		ioSound = dropped.string();
}
// What a widget follows in Play: an entity or a world point, and how it shows near the screen edges.
void followProps(UiRect::Follow& ioFollow) {
	if (!widgets::subHeader("Follow"))
		return;
	enumCombo("Follow", ioFollow.target);
	fieldTooltip(
			"In Play, put the pivot where the frame draws an entity of the world (a label over a craft) or a world "
			"point, every frame; the HUD editor shows the anchored place.");
	if (!ioFollow.isActive())
		return;
	if (ioFollow.target == UiRect::Follow::Target::Entity) {
		auto target = static_cast<uint64_t>(ioFollow.entity);
		prop::row("Entity", [&](const char*) -> bool {
			if (!scriptEntityPicker(target, ImGui::GetContentRegionAvail().x))
				return false;
			ioFollow.entity = core::UUID{target};
			return true;
		});
		fieldTooltip("Entity followed, of the world the HUD is drawn over (ui.follow sets it from a script).");
	}
	prop::DragFloat3(ioFollow.target == UiRect::Follow::Target::Entity ? "Local Point" : "World Point",
					 &ioFollow.offset.x(), 0.05f, -1.0e6f, 1.0e6f, "%.3f");
	fieldTooltip("Point followed: in the frame of the entity (its rotation and scale apply), or in the world.");
	prop::DragFloat2("Screen Offset", ioFollow.screenOffset.data(), 1.0f, -10000.f, 10000.f);
	fieldTooltip("From the projected point to the pivot, in reference pixels (positive Y goes down).");
	prop::Checkbox("Hide Behind", &ioFollow.hideBehind);
	fieldTooltip("Hide the widget while the point is behind the camera.");
	prop::Checkbox("Hide Off Screen", &ioFollow.hideOffscreen);
	fieldTooltip("Hide the widget while the point is outside the viewport.");
	prop::Checkbox("Clamp To Edge", &ioFollow.clampToEdge);
	fieldTooltip("Keep the widget on the screen edge towards a point outside the viewport or behind the camera.");
	if (ioFollow.clampToEdge)
		prop::DragFloat("Edge Margin", &ioFollow.edgeMargin, 0.5f, 0.0f, 500.0f);
}
}// namespace

void renderProps(UiRect& ioComponent, const Entity& iOwner) {
	const auto preset = ioComponent.getAnchor();
	const std::string currentAnchor = preset ? std::string{magic_enum::enum_name(*preset)} : std::string{"Custom"};
	if (prop::BeginCombo("Anchor Preset", currentAnchor.c_str())) {
		for (const auto value: magic_enum::enum_values<UiRect::Anchor>()) {
			if (ImGui::Selectable(std::string{magic_enum::enum_name(value)}.c_str(), preset == value))
				ioComponent.setAnchor(value);
		}
		ImGui::EndCombo();
	}
	fieldTooltip("Shortcut putting both anchors on one point of the parent (Custom when they differ or stretch).");
	prop::DragFloat2("Anchor Min", ioComponent.anchorMin.data(), 0.01f, 0.0f, 1.0f);
	fieldTooltip("Anchor of the top-left corner in the parent: (0,0) = top-left, (1,1) = bottom-right.");
	prop::DragFloat2("Anchor Max", ioComponent.anchorMax.data(), 0.01f, 0.0f, 1.0f);
	fieldTooltip("Anchor of the bottom-right corner; distinct from Anchor Min, the widget stretches with its parent.");
	prop::DragFloat2("Pivot", ioComponent.pivot.data(), 0.01f, 0.0f, 1.0f);
	fieldTooltip("Point of the widget placed at the anchors plus the offset: (0,0) = top-left, (1,1) = bottom-right.");
	// Changing a unit converts the value, so the widget keeps its place and size.
	const auto frame = unitFrameOf(iOwner);
	UiRect::Unit unit = UiRect::Unit::Pixels;
	const auto field = [&](const char* iLabel, float& ioValue, UiRect::Units& ioUnits, const UiRect::Axis iAxis,
						   const bool iSize) -> void {
		auto current = ioUnits.get(iAxis);
		if (!unitField(iLabel, ioValue, current, unit))
			return;
		if (frame && iSize)
			ioComponent.convertSizeUnit(iAxis, unit, *frame);
		else if (frame)
			ioComponent.convertOffsetUnit(iAxis, unit, *frame);
		else
			ioUnits.set(iAxis, unit);
	};
	field("Width", ioComponent.size.x(), ioComponent.sizeUnit, UiRect::Axis::X, true);
	fieldTooltip("Width added to the span of the anchors. Pixels (reference) or a ratio of the parent or screen width "
				 "or height (0.25 = a quarter).");
	field("Height", ioComponent.size.y(), ioComponent.sizeUnit, UiRect::Axis::Y, true);
	fieldTooltip("Height added to the span of the anchors. Use ParentHeight for both to keep a square.");
	field("Offset X", ioComponent.anchorOffset.x(), ioComponent.offsetUnit, UiRect::Axis::X, false);
	fieldTooltip("Offset of the pivot from its anchor, to the right. Pixels or a ratio, as the size.");
	field("Offset Y", ioComponent.anchorOffset.y(), ioComponent.offsetUnit, UiRect::Axis::Y, false);
	fieldTooltip("Offset of the pivot from its anchor, downwards. Pixels or a ratio, as the size.");
	// Stored in radians, edited in degrees.
	if (float degrees = math::degrees(ioComponent.rotation);
		prop::DragFloat("Rotation", &degrees, 0.5f, -360.f, 360.f, "%.1f deg"))
		ioComponent.rotation = math::radians(std::clamp(degrees, -360.f, 360.f));
	fieldTooltip("Turn of the widget about its pivot, counter-clockwise; its children turn with it and clicks follow "
				 "the turned shape. Windows, lists, scroll views, sliders, plots and tables are drawn upright.");
	followProps(ioComponent.follow);
}

void renderProps(UiText& ioComponent) {
	auto widget = styledWidget(ioComponent.style);
	stylePicker(widget);
	textKeyPicker(ioComponent.textKey);
	prop::InputTextMultiline("Text", &ioComponent.text, ImVec2(0, 60));
	styled(widget, TextColor, [&]() -> void { prop::ColorEdit4("Color", colorData(ioComponent.color)); });
	styled(widget, Font, [&]() -> void {
		fontPicker(ioComponent.font);
		fieldTooltip("Font of the text; the default font when none is chosen.");
	});
	styled(widget, FontSize, [&]() -> void {
		prop::DragFloat("Font Size", &ioComponent.fontSize, 0.5f, 1.0f, 200.0f);
		fieldTooltip("Ascender-to-descender height of the font, in pixels. Glyphs keep the font aspect ratio.");
	});
	enumCombo("Horizontal", ioComponent.horizontalAlignment);
	fieldTooltip("Placement of each line in the rectangle.");
	enumCombo("Vertical", ioComponent.verticalAlignment);
	fieldTooltip("Placement of the block of lines in the rectangle; Baseline puts the first baseline on its centre.");
	prop::Checkbox("Wrap", &ioComponent.wrap);
	fieldTooltip("Break the lines on spaces to stay within the rectangle width.");
	prop::Checkbox("Markup", &ioComponent.markup);
	fieldTooltip(
			"Read tags in the text: <b>bold</b>, <i>italic</i>, <color=#ffcc00>a colour</color>, <icon=nam:icon.png> "
			"an inline image, <link=key>a link</link> that calls on_text_link(id, key) when clicked; << writes <.");
	enumCombo("Fit", ioComponent.fit);
	fieldTooltip(
			"Text larger than the rectangle: Overflow draws it whole, Clip cuts it, Shrink reduces the font size.");
	if (ioComponent.fit == data::fonts::TextFit::Shrink) {
		prop::DragFloat("Min Font Size", &ioComponent.minFontSize, 0.5f, 1.0f, 200.0f);
		fieldTooltip("Smallest font size Shrink may reach, in pixels.");
	}
	prop::DragFloat("Kerning", &ioComponent.kerning, 0.01f);
	prop::DragFloat("Line Spacing", &ioComponent.lineSpacing, 0.01f);
	styled(widget, Outline, [&]() -> void {
		prop::DragFloat("Outline Width", &ioComponent.outlineWidth, 0.1f, 0.0f, 20.0f);
		fieldTooltip("Outline around the glyphs, in reference pixels; 0 draws none. Keeps white text readable on a "
					 "light background.");
		if (ioComponent.outlineWidth > 0.f)
			prop::ColorEdit4("Outline Color", colorData(ioComponent.outlineColor));
	});
	prop::ColorEdit4("Background", reinterpret_cast<float*>(&ioComponent.backgroundColor));
	fieldTooltip("Box behind the text block; a zero alpha draws none.");
	if (ioComponent.backgroundColor.a() > 0.f) {
		prop::DragFloat("Background Padding", &ioComponent.backgroundPadding, 0.5f, 0.0f, 100.0f);
		fieldTooltip("Margin between the text block and the edge of its background box, in reference pixels.");
	}
}

void renderProps(UiImage& ioComponent) {
	widgets::textureField("Texture", ioComponent.texture);
	prop::InputText("Render Target", &ioComponent.renderTarget);
	fieldTooltip("Name of a Render Target of the scene: the image shows what its camera sees (a minimap), in place of "
				 "the texture. Empty to show the texture.");
	prop::InputText("Preview Source", &ioComponent.previewSource);
	fieldTooltip(
			"Asset path of a mesh (.glb, .gltf, .obj) or a prefab (.owlprefab): the image shows it as a thumbnail, "
			"drawn when the scene plays into a render target the engine names for it. Needs the mesh layer in the "
			"renderer stack of the scene.");
	ImGui::BeginDisabled(ioComponent.previewSource.empty());
	auto previewWidth = static_cast<int>(ioComponent.previewSize.x());
	if (prop::DragInt("Preview Width", &previewWidth, 1.f, 16, 2048))
		ioComponent.previewSize.x() = static_cast<uint32_t>(std::max(previewWidth, 16));
	auto previewHeight = static_cast<int>(ioComponent.previewSize.y());
	if (prop::DragInt("Preview Height", &previewHeight, 1.f, 16, 2048))
		ioComponent.previewSize.y() = static_cast<uint32_t>(std::max(previewHeight, 16));
	prop::DragFloat("Preview Pitch", &ioComponent.previewPitch, 0.01f, -3.15f, 3.15f);
	prop::DragFloat("Preview Yaw", &ioComponent.previewYaw, 0.01f, -6.3f, 6.3f);
	ImGui::EndDisabled();
	prop::ColorEdit4("Tint", reinterpret_cast<float*>(&ioComponent.tint));
	auto columns = static_cast<int>(ioComponent.columns);
	if (prop::DragInt("Columns", &columns, 1.f, 1, 256))
		ioComponent.columns = static_cast<uint32_t>(std::max(columns, 1));
	fieldTooltip("Columns of the sprite sheet grid of the texture (1: the whole texture).");
	auto rows = static_cast<int>(ioComponent.rows);
	if (prop::DragInt("Rows", &rows, 1.f, 1, 256))
		ioComponent.rows = static_cast<uint32_t>(std::max(rows, 1));
	fieldTooltip("Rows of the sprite sheet grid of the texture.");
	const auto lastFrame = static_cast<int>(ioComponent.columns * ioComponent.rows) - 1;
	auto frame = static_cast<int>(ioComponent.frame);
	if (prop::DragInt("Frame", &frame, 1.f, 0, lastFrame))
		ioComponent.frame = static_cast<uint32_t>(std::clamp(frame, 0, lastFrame));
	fieldTooltip("Frame of the grid shown, row-major from the top left (Lua: ui.set_image_frame).");
}

auto renderProps(HudStyle& ioStyle) -> bool {
	const HudStyle before = ioStyle;
	prop::InputText("Name", &ioStyle.name);
	fieldTooltip("Name the widgets give in their Style field.");
	// Each property behind a box: ticked, the style sets it on the widgets that follow it.
	const auto field = [&ioStyle](const UiStyleProperty iProperty, const std::function<void()>& iDraw) -> void {
		ImGui::PushID(static_cast<int>(iProperty));
		bool defined = ioStyle.defines(iProperty);
		if (ImGui::Checkbox("##defined", &defined))
			ioStyle.setDefined(iProperty, defined);
		fieldTooltip("Ticked, the style sets this property on its widgets; unticked, the widgets keep their own.");
		ImGui::SameLine();
		ImGui::BeginGroup();
		ImGui::BeginDisabled(!defined);
		iDraw();
		ImGui::EndDisabled();
		ImGui::EndGroup();
		ImGui::PopID();
	};
	if (widgets::subHeader("Colours", true)) {
		field(Background, [&ioStyle]() -> void {
			prop::ColorEdit4("Background", colorData(ioStyle.background));
			fieldTooltip(
					"Panel background, button normal colour, slider track, bar background, list row, window body.");
		});
		field(Hover, [&ioStyle]() -> void { prop::ColorEdit4("Hover", colorData(ioStyle.hover)); });
		field(Pressed, [&ioStyle]() -> void { prop::ColorEdit4("Pressed", colorData(ioStyle.pressed)); });
		field(Disabled, [&ioStyle]() -> void { prop::ColorEdit4("Disabled", colorData(ioStyle.disabled)); });
		field(Accent, [&ioStyle]() -> void {
			prop::ColorEdit4("Accent", colorData(ioStyle.accent));
			fieldTooltip("Slider and bar fill, selected list row, window title bar.");
		});
		field(Secondary, [&ioStyle]() -> void {
			prop::ColorEdit4("Secondary", colorData(ioStyle.secondary));
			fieldTooltip("Slider handle, alternate list row.");
		});
	}
	if (widgets::subHeader("Text", true)) {
		field(TextColor, [&ioStyle]() -> void { prop::ColorEdit4("Text Color", colorData(ioStyle.textColor)); });
		field(Font, [&ioStyle]() -> void {
			if (prop::BeginCombo("Font", ioStyle.font.empty() ? "(default)" : ioStyle.font.c_str())) {
				if (ImGui::Selectable("(default)", ioStyle.font.empty()))
					ioStyle.font.clear();
				for (const auto& font: data::fonts::FontLibrary::getFoundFontNames())
					if (ImGui::Selectable(font.c_str(), font == ioStyle.font))
						ioStyle.font = font;
				ImGui::EndCombo();
			}
		});
		field(FontSize,
			  [&ioStyle]() -> void { prop::DragFloat("Font Size", &ioStyle.fontSize, 0.5f, 1.f, 200.f, "%.1f"); });
		field(Outline, [&ioStyle]() -> void {
			prop::DragFloat("Outline Width", &ioStyle.outlineWidth, 0.1f, 0.f, 20.f, "%.1f");
			prop::ColorEdit4("Outline Color", colorData(ioStyle.outlineColor));
		});
		field(Padding, [&ioStyle]() -> void {
			prop::DragFloat("Padding", &ioStyle.padding, 0.5f, 0.f, 200.f, "%.1f");
			fieldTooltip("Padding of the UiLayout of a panel following the style.");
		});
	}
	if (widgets::subHeader("Box", true))
		boxFields(ioStyle.box, field);
	return !(ioStyle == before);
}

void renderProps(UiPanel& ioComponent) {
	auto widget = styledWidget(ioComponent.style);
	stylePicker(widget);
	styled(widget, Background,
		   [&]() -> void { prop::ColorEdit4("Background", colorData(ioComponent.backgroundColor)); });
	prop::Checkbox("Clip Children", &ioComponent.clipChildren);
	fieldTooltip("Cut the children at the panel edges (scissor).");
	boxProps(widget, ioComponent.box);
}

void renderProps(UiButton& ioComponent) {
	auto widget = styledWidget(ioComponent.style);
	stylePicker(widget);
	styled(widget, Background, [&]() -> void {
		prop::ColorEdit4("Normal Color", colorData(ioComponent.normalColor));
		fieldTooltip("Button background color in the default (not hovered, not pressed) state.");
	});
	styled(widget, Hover, [&]() -> void {
		prop::ColorEdit4("Hover Color", colorData(ioComponent.hoverColor));
		fieldTooltip("Button background color when the mouse is hovering over it.");
	});
	styled(widget, Pressed, [&]() -> void {
		prop::ColorEdit4("Pressed Color", colorData(ioComponent.pressedColor));
		fieldTooltip("Button background color while the mouse button is held down.");
	});
	styled(widget, Disabled, [&]() -> void {
		prop::ColorEdit4("Disabled Color", colorData(ioComponent.disabledColor));
		fieldTooltip("Button background color when disabled (cannot be clicked).");
	});
	handlerRow("On Click Callback", ioComponent.onClickCallback, nullptr,
			   "Lua function name to call when the button is clicked (e.g. on_play_clicked).");
	clickSoundField(ioComponent.clickSound,
					"Sound or cue played when the button is clicked (e.g. sounds/click.owlsound).");
	boxProps(widget, ioComponent.box);
}

void renderProps(UiSlider& ioComponent) {
	prop::DragFloat("Value", &ioComponent.value, 0.01f, ioComponent.minValue, ioComponent.maxValue);
	fieldTooltip("Current slider value, clamped between Min and Max.");
	prop::DragFloat("Min", &ioComponent.minValue, 0.1f);
	fieldTooltip("Minimum allowed value.");
	prop::DragFloat("Max", &ioComponent.maxValue, 0.1f);
	fieldTooltip("Maximum allowed value.");
	auto widget = styledWidget(ioComponent.style);
	stylePicker(widget);
	styled(widget, Background, [&]() -> void { prop::ColorEdit4("Track Color", colorData(ioComponent.trackColor)); });
	styled(widget, Accent, [&]() -> void { prop::ColorEdit4("Fill Color", colorData(ioComponent.fillColor)); });
	styled(widget, Secondary, [&]() -> void { prop::ColorEdit4("Handle Color", colorData(ioComponent.handleColor)); });
	prop::DragFloat("Step", &ioComponent.step, 0.01f, 0.0f, 1000.0f);
	fieldTooltip(
			"Change of the value per ui_left / ui_right press on the focused slider. 0: a twentieth of the range.");
	handlerRow("On Value Changed", ioComponent.onValueChangedCallback, nullptr,
			   "Lua function called when the value changes. Receives the new value in _slider_value.");
	clickSoundField(ioComponent.clickSound, "Sound or cue played when the value changes (e.g. sounds/tick.owlsound).");
	boxProps(widget, ioComponent.box);
}

void renderProps(UiCheckbox& ioComponent) {
	auto widget = styledWidget(ioComponent.style);
	stylePicker(widget);
	prop::InputText("Label", &ioComponent.label);
	fieldTooltip("Text shown right of the box.");
	prop::Checkbox("Checked", &ioComponent.checked);
	fieldTooltip("Whether the box is checked.");
	prop::Checkbox("Enabled", &ioComponent.enabled);
	fieldTooltip("A disabled box takes no click and no focus.");
	prop::InputText("Group", &ioComponent.group);
	fieldTooltip("Radio group name: checking a box unchecks the others of its group. Empty for a check box.");
	prop::DragFloat("Box Size", &ioComponent.boxSize, 0.5f, 1.0f, 200.0f);
	fieldTooltip("Side of the box, in reference pixels.");
	prop::DragFloat("Spacing", &ioComponent.spacing, 0.5f, 0.0f, 200.0f);
	fieldTooltip("Gap between the box and the label, in reference pixels.");
	styled(widget, FontSize,
		   [&]() -> void { prop::DragFloat("Font Size", &ioComponent.fontSize, 0.5f, 1.0f, 200.0f); });
	styled(widget, Background, [&]() -> void { prop::ColorEdit4("Box Color", colorData(ioComponent.boxColor)); });
	styled(widget, Hover, [&]() -> void { prop::ColorEdit4("Hover Color", colorData(ioComponent.hoverColor)); });
	styled(widget, Accent, [&]() -> void { prop::ColorEdit4("Checked Color", colorData(ioComponent.checkedColor)); });
	prop::ColorEdit4("Mark Color", colorData(ioComponent.markColor));
	fieldTooltip("Mark drawn inside a checked box.");
	styled(widget, TextColor, [&]() -> void { prop::ColorEdit4("Text Color", colorData(ioComponent.textColor)); });
	prop::ColorEdit4("Disabled Tint", colorData(ioComponent.disabledTint));
	fieldTooltip("Multiplier of the box and label colours while the box is disabled.");
	handlerRow("On Change", ioComponent.onChangeCallback, nullptr,
			   "Lua function called when the state changes. Receives the entity in _checkbox_entity and the new state "
			   "in _checkbox_checked.");
	boxProps(widget, ioComponent.box);
}

void renderProps(UiDropdown& ioComponent) {
	auto widget = styledWidget(ioComponent.style);
	stylePicker(widget);
	prop::InputText("Placeholder", &ioComponent.placeholder);
	fieldTooltip("Text shown when no option is selected.");
	prop::Checkbox("Enabled", &ioComponent.enabled);
	fieldTooltip("A disabled drop-down takes no click and no focus.");
	prop::DragInt("Max Visible", &ioComponent.maxVisible, 0.2f, 1, 50);
	fieldTooltip("Number of options shown at once in the list; it scrolls past them.");
	styled(widget, FontSize,
		   [&]() -> void { prop::DragFloat("Font Size", &ioComponent.fontSize, 0.5f, 1.0f, 200.0f); });
	styled(widget, Background,
		   [&]() -> void { prop::ColorEdit4("Box Color", colorData(ioComponent.backgroundColor)); });
	styled(widget, Hover, [&]() -> void { prop::ColorEdit4("Hover Color", colorData(ioComponent.hoverColor)); });
	styled(widget, TextColor, [&]() -> void { prop::ColorEdit4("Text Color", colorData(ioComponent.textColor)); });
	prop::ColorEdit4("List Color", colorData(ioComponent.listColor));
	prop::ColorEdit4("List Hover Color", colorData(ioComponent.listHoverColor));
	prop::ColorEdit4("Disabled Tint", colorData(ioComponent.disabledTint));
	fieldTooltip("Multiplier of the box and text colours while the drop-down is disabled.");
	std::optional<size_t> removed;
	for (size_t index = 0; index < ioComponent.options.size(); ++index) {
		ImGui::PushID(static_cast<int>(index));
		if (removeButton("Delete the option"))
			removed = index;
		ImGui::SameLine();
		prop::InputText(std::format("Option {}", index + 1).c_str(), &ioComponent.options[index]);
		ImGui::PopID();
	}
	if (removed) {
		detail::eraseAt(ioComponent.options, removed);
		if (ioComponent.selectedIndex >= static_cast<int32_t>(ioComponent.options.size()))
			ioComponent.selectedIndex = -1;
	}
	if (ImGui::Button("Add Option"))
		ioComponent.options.push_back(std::format("Option {}", ioComponent.options.size() + 1));
	fieldTooltip("Texts of the options, in order.");
	handlerRow("On Change", ioComponent.onChangeCallback, nullptr,
			   "Lua function called when the selected option changes. Receives the entity in _dropdown_entity, the "
			   "option chosen (1 based) in _dropdown_index and its text in _dropdown_text.");
	boxProps(widget, ioComponent.box);
}

void renderProps(UiProgressBar& ioComponent) {
	auto widget = styledWidget(ioComponent.style);
	stylePicker(widget);
	prop::DragFloat("Value", &ioComponent.value, 0.01f, 0.0f, 1.0f);
	styled(widget, Background,
		   [&]() -> void { prop::ColorEdit4("Background", colorData(ioComponent.backgroundColor)); });
	styled(widget, Accent, [&]() -> void { prop::ColorEdit4("Fill Color", colorData(ioComponent.fillColor)); });
	enumCombo("Shape", ioComponent.shape);
	fieldTooltip("Bar: the rectangle filled from a side. Radial: an arc of the largest circle in the rectangle.");
	if (ioComponent.shape == UiProgressBar::Shape::Radial) {
		prop::DragFloat("Start Angle", &ioComponent.startAngle, 1.0f, -360.0f, 360.0f);
		fieldTooltip("Angle of the empty gauge, in degrees clockwise from the top.");
		prop::DragFloat("End Angle", &ioComponent.endAngle, 1.0f, -360.0f, 360.0f);
		fieldTooltip(
				"Angle of the full gauge; below Start Angle it fills anticlockwise, 360 degrees apart make a ring.");
		prop::DragFloat("Inner Radius", &ioComponent.innerRadius, 0.01f, 0.0f, 0.99f);
		fieldTooltip("Radius of the hole, as a share of the radius; 0 fills a pie.");
		return;
	}
	enumCombo("Direction", ioComponent.direction);
	fieldTooltip("The way the bar fills.");
	boxProps(widget, ioComponent.box);
}

void renderProps(UiWindow& ioComponent) {
	prop::InputText("Title", &ioComponent.title);
	fieldTooltip("Text of the title bar.");
	prop::DragFloat("Title Bar Height", &ioComponent.titleBarHeight, 0.5f, 0.0f, 200.0f);
	fieldTooltip("Height of the title bar in reference pixels; the children are laid out under it.");
	auto widget = styledWidget(ioComponent.style);
	stylePicker(widget);
	styled(widget, FontSize,
		   [&]() -> void { prop::DragFloat("Title Font Size", &ioComponent.titleFontSize, 0.5f, 1.0f, 200.0f); });
	styled(widget, Background, [&]() -> void { prop::ColorEdit4("Body Color", colorData(ioComponent.bodyColor)); });
	styled(widget, Accent, [&]() -> void { prop::ColorEdit4("Title Color", colorData(ioComponent.titleColor)); });
	styled(widget, TextColor,
		   [&]() -> void { prop::ColorEdit4("Title Text Color", colorData(ioComponent.titleTextColor)); });
	prop::Checkbox("Draggable", &ioComponent.draggable);
	fieldTooltip("The title bar drags the window; it stays inside the screen.");
	prop::Checkbox("Closable", &ioComponent.closable);
	fieldTooltip("Show a close button that hides the window (ui.set_visible shows it again).");
	if (ioComponent.closable) {
		prop::ColorEdit4("Close Color", colorData(ioComponent.closeColor));
		fieldTooltip("Colour behind the close mark; transparent for a mark alone.");
		prop::ColorEdit4("Close Hover Color", colorData(ioComponent.closeHoverColor));
		fieldTooltip("Colour behind the close mark while the mouse is over it.");
		widgets::textureField("Close Icon", ioComponent.closeIcon);
		fieldTooltip("Texture drawn in the colour of the title; empty for a cross.");
	}
	prop::Checkbox("Resizable", &ioComponent.resizable);
	fieldTooltip("A grip in the bottom-right corner resizes the window in Play.");
	if (ioComponent.resizable) {
		prop::DragFloat2("Min Size", ioComponent.minSize.data(), 1.0f, 0.0f, 10000.0f);
		fieldTooltip("Smallest size the grip gives the window, in reference pixels.");
	}
	prop::Checkbox("Collapsible", &ioComponent.collapsible);
	fieldTooltip("Show a button that folds the window to its title bar.");
	if (ioComponent.collapsible) {
		prop::ColorEdit4("Fold Color", colorData(ioComponent.foldColor));
		fieldTooltip("Colour behind the fold mark; transparent for a mark alone.");
		prop::ColorEdit4("Fold Hover Color", colorData(ioComponent.foldHoverColor));
		fieldTooltip("Colour behind the fold mark while the mouse is over it.");
		widgets::textureField("Fold Icon", ioComponent.foldIcon);
		fieldTooltip("Texture of the button of an open window; empty for a minus sign.");
		widgets::textureField("Unfold Icon", ioComponent.unfoldIcon);
		fieldTooltip("Texture of the button of a folded window; empty for a plus sign.");
	}
	prop::Checkbox("Collapsed", &ioComponent.collapsed);
	fieldTooltip("Start folded in Play; the editor always shows the window open.");
	prop::Checkbox("Modal", &ioComponent.modal);
	fieldTooltip("While shown, the window keeps the focus and the mouse reaches nothing outside it (a dialog).");
	handlerRow("On Close Callback", ioComponent.onCloseCallback, nullptr,
			   "Lua function called when the close button is pressed.");
	handlerRow("On Move Callback", ioComponent.onMoveCallback, nullptr,
			   "Lua function called when a drag of the title bar ends; _window_x and _window_y suit ui.set_offset.");
	handlerRow("On Resize Callback", ioComponent.onResizeCallback, nullptr,
			   "Lua function called when a drag of the grip ends; _window_width and _window_height suit ui.set_size.");
	handlerRow("On Collapse Callback", ioComponent.onCollapseCallback, nullptr,
			   "Lua function called when the fold button is pressed; _window_collapsed is the new state.");
	boxProps(widget, ioComponent.box);
}

void renderProps(UiLayout& ioComponent) {
	enumCombo("Arrangement", ioComponent.arrangement);
	fieldTooltip("Row: left to right. Column: top to bottom. Grid: Columns per line, then the next line.");
	enumCombo("Cross Align", ioComponent.crossAlign);
	fieldTooltip("Placement of a child across the arrangement direction (in its cell for a grid).");
	prop::DragFloat("Spacing", &ioComponent.spacing, 0.5f, 0.0f, 200.0f);
	prop::DragFloat("Padding", &ioComponent.padding, 0.5f, 0.0f, 200.0f);
	if (ioComponent.arrangement == UiLayout::Arrangement::Grid) {
		auto columns = static_cast<int>(ioComponent.columns);
		if (prop::DragInt("Columns", &columns, 1.0f, 1, 64))
			ioComponent.columns = static_cast<uint32_t>(std::max(columns, 1));
		prop::DragFloat2("Cell Size", ioComponent.cellSize.data(), 1.0f, 0.0f, 10000.0f);
		fieldTooltip("Size of a cell in reference pixels; 0 on an axis takes the largest child.");
	}
}

void renderProps(UiScrollView& ioComponent) {
	prop::Checkbox("Vertical", &ioComponent.vertical);
	fieldTooltip("The content scrolls up and down.");
	prop::Checkbox("Horizontal", &ioComponent.horizontal);
	fieldTooltip("The content scrolls left and right.");
	prop::DragFloat2("Content Size", ioComponent.contentSize.data(), 1.0f, 0.0f, 100000.0f);
	fieldTooltip("Size of the content in reference pixels; 0 on an axis takes the extent of the children a UiLayout "
				 "of this widget places, else the view (nothing to scroll).");
	prop::DragFloat2("Scroll Offset", ioComponent.scrollOffset.data(), 1.0f, 0.0f, 100000.0f);
	fieldTooltip("Distance the content is scrolled by, in reference pixels; kept inside the content.");
	prop::DragFloat("Wheel Step", &ioComponent.wheelStep, 0.5f, 1.0f, 1000.0f);
	fieldTooltip("Scroll distance of one mouse wheel notch, in reference pixels.");
	prop::Checkbox("Show Scroll Bar", &ioComponent.showScrollBar);
	fieldTooltip("Draw the bars (they take room) when the content overflows.");
	prop::DragFloat("Scroll Bar Width", &ioComponent.scrollBarWidth, 0.5f, 1.0f, 64.0f);
	prop::ColorEdit4("Track Color", reinterpret_cast<float*>(&ioComponent.trackColor));
	prop::ColorEdit4("Thumb Color", reinterpret_cast<float*>(&ioComponent.thumbColor));
}

namespace {

void nodeProps(UiTree::Node& ioNode) {
	prop::InputText("Text", &ioNode.text);
	auto depth = ioNode.depth;
	if (prop::DragInt("Depth", &depth, 0.1f, 0, 64))
		ioNode.depth = depth;
	fieldTooltip("Depth of the node, 0 for a root.");
	prop::Checkbox("Expanded", &ioNode.expanded);
	fieldTooltip("Whether the children of the node are shown.");
	prop::InputText("Detail", &ioNode.detail);
	fieldTooltip("Secondary text of the row, right aligned; empty for none.");
	auto icon = nodeIcon(ioNode.icon);
	if (widgets::textureField("Icon", icon))
		ioNode.icon = icon ? icon->getSerializeString() : std::string{};
	fieldTooltip("Icon drawn at the left of the row; the row has no icon when empty.");
	auto iconFrame = static_cast<int>(ioNode.iconFrame);
	if (prop::DragInt("Icon Frame", &iconFrame, 1.f, 0, 255))
		ioNode.iconFrame = static_cast<uint32_t>(std::max(iconFrame, 0));
	fieldTooltip("Cell of the icon in the sprite sheet grid of the list, row-major from the top left.");
	bool ownIconColor = ioNode.iconColor.has_value();
	if (prop::Checkbox("Own Icon Color", &ownIconColor))
		ioNode.iconColor = ownIconColor ? std::optional{math::vec4{1.f, 1.f, 1.f, 1.f}} : std::optional<math::vec4>{};
	fieldTooltip("Colour multiplied with the icon of this row; white when none.");
	if (ioNode.iconColor) {
		prop::ColorEdit4("Icon Color", colorData(*ioNode.iconColor));
		fieldTooltip("Colour multiplied with the icon of this row.");
	}
	bool ownColor = ioNode.color.has_value();
	if (prop::Checkbox("Own Color", &ownColor))
		ioNode.color = ownColor ? std::optional{math::vec4{1.f, 1.f, 1.f, 1.f}} : std::optional<math::vec4>{};
	fieldTooltip("Colour of the text and the detail of this row, in place of the list's text colour.");
	if (ioNode.color) {
		prop::ColorEdit4("Color", colorData(*ioNode.color));
		fieldTooltip("Colour of the text and the detail of this row.");
	}
}

}// namespace

void renderProps(UiTree& ioComponent) {
	ImGui::TextDisabled("Shown rows: %zu (rebuilt from the nodes).", ioComponent.rows.size());
	prop::DragFloat("Indent", &ioComponent.indent, 0.5f, 0.0f, 200.0f);
	fieldTooltip("Indentation of one level, in reference pixels.");
	prop::ColorEdit4("Arrow Color", colorData(ioComponent.arrowColor));
	std::optional<size_t> removed;
	for (size_t index = 0; index < ioComponent.nodes.size(); ++index) {
		auto& node = ioComponent.nodes[index];
		ImGui::PushID(static_cast<int>(index));
		if (ImGui::TreeNodeEx("Node", ImGuiTreeNodeFlags_DefaultOpen, "Node %zu: %s", index + 1, node.text.c_str())) {
			nodeProps(node);
			if (ImGui::SmallButton("Remove Node"))
				removed = index;
			ImGui::TreePop();
		}
		ImGui::PopID();
	}
	if (removed)
		ioComponent.nodes.erase(ioComponent.nodes.begin() + static_cast<std::ptrdiff_t>(*removed));
	if (ImGui::SmallButton("Add Node")) {
		const int32_t depth = ioComponent.nodes.empty() ? 0 : ioComponent.nodes.back().depth;
		ioComponent.nodes.push_back(
				{.text = std::format("Node {}", ioComponent.nodes.size() + 1), .depth = depth, .expanded = true});
	}
	handlerRow("On Toggle", ioComponent.onToggleCallback, nullptr,
			   "Lua function called when an arrow folds or unfolds a node. Reads _tree_entity, _tree_node (1-based) "
			   "and _tree_expanded.");
}

void renderProps(UiList& ioComponent) {
	auto count = static_cast<int>(ioComponent.itemCount);
	if (prop::DragInt("Item Count", &count, 1.0f, 0, 1000000))
		ioComponent.setCount(static_cast<uint32_t>(std::max(count, 0)));
	fieldTooltip("Number of rows of the model; a script sets it with ui.list_set_count.");
	auto iconColumns = static_cast<int>(ioComponent.iconColumns);
	if (prop::DragInt("Icon Columns", &iconColumns, 1.f, 1, 256))
		ioComponent.iconColumns = static_cast<uint32_t>(std::max(iconColumns, 1));
	fieldTooltip("Columns of the sprite sheet grid the row icons are cut from (1: the whole texture).");
	auto iconRows = static_cast<int>(ioComponent.iconRows);
	if (prop::DragInt("Icon Rows", &iconRows, 1.f, 1, 256))
		ioComponent.iconRows = static_cast<uint32_t>(std::max(iconRows, 1));
	fieldTooltip("Rows of the sprite sheet grid the row icons are cut from (1: the whole texture).");
	prop::DragFloat("Row Height", &ioComponent.rowHeight, 0.5f, 1.0f, 500.0f);
	prop::DragFloat("Row Spacing", &ioComponent.rowSpacing, 0.5f, 0.0f, 100.0f);
	auto selected = static_cast<int>(ioComponent.selectedIndex);
	if (prop::DragInt("Selected Index", &selected, 1.0f, -1, std::max(static_cast<int>(ioComponent.itemCount) - 1, -1)))
		ioComponent.select(selected);
	fieldTooltip("Selected row, 0 based (-1 for none).");
	prop::DragFloat("Scroll Offset", &ioComponent.scrollOffset, 1.0f, 0.0f, 10000000.0f);
	fieldTooltip("Distance the rows are scrolled by, in reference pixels; kept inside the content.");
	prop::DragFloat("Wheel Step", &ioComponent.wheelStep, 0.5f, 1.0f, 1000.0f);
	auto widget = styledWidget(ioComponent.style);
	stylePicker(widget);
	styled(widget, FontSize,
		   [&]() -> void { prop::DragFloat("Font Size", &ioComponent.fontSize, 0.5f, 1.0f, 200.0f); });
	styled(widget, Background, [&]() -> void { prop::ColorEdit4("Row Color", colorData(ioComponent.rowColor)); });
	styled(widget, Secondary,
		   [&]() -> void { prop::ColorEdit4("Alternate Row Color", colorData(ioComponent.rowAltColor)); });
	styled(widget, Hover, [&]() -> void { prop::ColorEdit4("Hover Color", colorData(ioComponent.hoverColor)); });
	styled(widget, Accent, [&]() -> void { prop::ColorEdit4("Selected Color", colorData(ioComponent.selectedColor)); });
	styled(widget, TextColor, [&]() -> void { prop::ColorEdit4("Text Color", colorData(ioComponent.textColor)); });
	prop::Checkbox("Show Scroll Bar", &ioComponent.showScrollBar);
	prop::DragFloat("Scroll Bar Width", &ioComponent.scrollBarWidth, 0.5f, 1.0f, 64.0f);
	prop::ColorEdit4("Track Color", reinterpret_cast<float*>(&ioComponent.trackColor));
	prop::ColorEdit4("Thumb Color", reinterpret_cast<float*>(&ioComponent.thumbColor));
	handlerRow("On Select", ioComponent.onSelectCallback, nullptr,
			   "Lua function called when the selection changes. Reads _list_entity and _selected_index (1-based).");
	prop::Checkbox("Reorderable", &ioComponent.reorderable);
	fieldTooltip("A row dragged onto another row of the list moves there; the table data follows, a script moves its "
				 "own model in On Reorder.");
	handlerRow("On Reorder", ioComponent.onReorderCallback, nullptr,
			   "Lua function called after a row was dragged to another place. Reads _list_entity, _from_index and "
			   "_to_index (1-based).");
	handlerRow("On Bind", ioComponent.onBindCallback, nullptr,
			   "Lua function called once for a row in view nobody filled. Reads _list_entity and _row_index "
			   "(1-based); it fills the row with ui.list_set_row. A row not filled shows Item N.");
	boxProps(widget, ioComponent.box);
}

void renderProps(UiPlot& ioComponent) {
	ImGui::TextDisabled("Lines: %zu (filled from Lua with ui.plot_*).", ioComponent.series.size());
	std::optional<size_t> removed;
	for (size_t index = 0; index < ioComponent.series.size(); ++index) {
		auto& line = ioComponent.series[index];
		ImGui::PushID(static_cast<int>(index));
		if (ImGui::TreeNodeEx("Line", ImGuiTreeNodeFlags_DefaultOpen, "Line %zu: %s", index + 1, line.name.c_str())) {
			prop::InputText("Name", &line.name);
			prop::ColorEdit4("Color", colorData(line.color));
			prop::DragFloat("Width", &line.width, 0.1f, 0.5f, 32.0f);
			ImGui::TextDisabled("%zu points", line.points.size());
			if (ImGui::SmallButton("Clear Points"))
				line.points.clear();
			ImGui::SameLine();
			if (ImGui::SmallButton("Remove Line"))
				removed = index;
			ImGui::TreePop();
		}
		ImGui::PopID();
	}
	if (removed)
		ioComponent.series.erase(ioComponent.series.begin() + static_cast<std::ptrdiff_t>(*removed));
	if (ImGui::SmallButton("Add Line"))
		ioComponent.addSeries(std::format("Line {}", ioComponent.series.size() + 1), {0.4f, 0.8f, 1.f, 1.f});
	prop::Checkbox("Auto Range", &ioComponent.autoRange);
	fieldTooltip("The axes follow the points; off, X Range and Y Range frame the plot and clip the lines.");
	ImGui::BeginDisabled(ioComponent.autoRange);
	prop::DragFloat2("X Range", ioComponent.xRange.data(), 0.1f, -1.0e6f, 1.0e6f);
	prop::DragFloat2("Y Range", ioComponent.yRange.data(), 0.1f, -1.0e6f, 1.0e6f);
	ImGui::EndDisabled();
	auto xTicks = static_cast<int>(ioComponent.xTicks);
	if (prop::DragInt("X Ticks", &xTicks, 0.2f, 1, 50))
		ioComponent.xTicks = static_cast<uint32_t>(xTicks);
	auto yTicks = static_cast<int>(ioComponent.yTicks);
	if (prop::DragInt("Y Ticks", &yTicks, 0.2f, 1, 50))
		ioComponent.yTicks = static_cast<uint32_t>(yTicks);
	prop::InputText("X Label", &ioComponent.xLabel);
	prop::InputText("Y Label", &ioComponent.yLabel);
	auto maxPoints = static_cast<int>(ioComponent.maxPoints);
	if (prop::DragInt("Max Points", &maxPoints, 1.0f, 0, 1000000))
		ioComponent.maxPoints = static_cast<uint32_t>(maxPoints);
	fieldTooltip("Points kept per line, the oldest dropped first; 0 keeps them all.");
	prop::Checkbox("Show Grid", &ioComponent.showGrid);
	prop::Checkbox("Show Legend", &ioComponent.showLegend);
	auto widget = styledWidget(ioComponent.style);
	stylePicker(widget);
	styled(widget, FontSize,
		   [&]() -> void { prop::DragFloat("Font Size", &ioComponent.fontSize, 0.5f, 1.0f, 200.0f); });
	styled(widget, Background,
		   [&]() -> void { prop::ColorEdit4("Background", colorData(ioComponent.backgroundColor)); });
	prop::ColorEdit4("Axis Color", colorData(ioComponent.axisColor));
	prop::ColorEdit4("Grid Color", colorData(ioComponent.gridColor));
	styled(widget, TextColor, [&]() -> void { prop::ColorEdit4("Text Color", colorData(ioComponent.textColor)); });
}

namespace {
// One end of a line: free, on a point of another widget, or on a point of an entity of the world.
void lineEndProps(const char* iTitle, UiLineEnd& ioEnd, const Entity& iOwner) {
	ImGui::PushID(iTitle);
	enumCombo(iTitle, ioEnd.attach);
	fieldTooltip("Attach the end to a widget (a point of its rectangle) or to an entity of the world (a point of its "
				 "frame, where the frame draws it); it then replaces the first or last point and follows its target.");
	if (ioEnd.attach == UiLineEnd::Attach::Widget) {
		uiEntityPicker("Widget", ioEnd.target, iOwner);
		prop::DragFloat2("Anchor", ioEnd.anchor.data(), 0.01f, 0.0f, 1.0f);
		fieldTooltip("Point of the rectangle of the widget: (0,0) top-left, (1,1) bottom-right.");
	} else if (ioEnd.attach == UiLineEnd::Attach::Entity) {
		auto target = static_cast<uint64_t>(ioEnd.target);
		prop::row("Entity", [&](const char*) -> bool {
			if (!scriptEntityPicker(target, ImGui::GetContentRegionAvail().x))
				return false;
			ioEnd.target = core::UUID{target};
			return true;
		});
		prop::DragFloat3("Local Point", &ioEnd.offset.x(), 0.05f, -1.0e6f, 1.0e6f, "%.3f");
	}
	ImGui::PopID();
}
}// namespace

void renderProps(UiLine& ioComponent, const Entity& iOwner) {
	ImGui::TextDisabled("Points: %zu (ui.set_points from Lua).", ioComponent.points.size());
	prop::Checkbox("Normalized", &ioComponent.normalized);
	fieldTooltip("Points in fractions of the rectangle ((1,1) its bottom-right corner) instead of reference pixels, "
				 "so resizing the widget scales the line.");
	std::optional<size_t> removed;
	const float speed = ioComponent.normalized ? 0.005f : 1.0f;
	for (size_t index = 0; index < ioComponent.points.size(); ++index) {
		ImGui::PushID(static_cast<int>(index));
		prop::DragFloat2(std::format("Point {}", index + 1).c_str(), ioComponent.points[index].data(), speed, -10000.f,
						 10000.f);
		ImGui::SameLine();
		if (ImGui::SmallButton(gui::icon::trash2))
			removed = index;
		ImGui::PopID();
	}
	if (removed)
		ioComponent.points.erase(ioComponent.points.begin() + static_cast<std::ptrdiff_t>(*removed));
	if (ImGui::SmallButton("Add Point")) {
		const math::vec2 last = ioComponent.points.empty() ? math::vec2{0.f, 0.f} : ioComponent.points.back();
		ioComponent.points.push_back(last + (ioComponent.normalized ? math::vec2{0.1f, 0.f} : math::vec2{20.f, 0.f}));
	}
	ImGui::SameLine();
	if (ImGui::SmallButton("Reverse"))
		std::ranges::reverse(ioComponent.points);
	ImGui::SameLine();
	if (ImGui::SmallButton("Clear"))
		ioComponent.points.clear();
	prop::DragFloat("Width", &ioComponent.width, 0.1f, 0.5f, 64.0f);
	auto widget = styledWidget(ioComponent.style);
	stylePicker(widget);
	styled(widget, Accent, [&]() -> void { prop::ColorEdit4("Color", colorData(ioComponent.color)); });
	prop::Checkbox("Closed", &ioComponent.closed);
	fieldTooltip("Join the last point to the first.");
	prop::DragFloat("Dash Length", &ioComponent.dashLength, 0.2f, 0.0f, 1000.0f);
	fieldTooltip("Length of a dash in reference pixels; 0 draws a solid line.");
	if (ioComponent.dashLength > 0.f)
		prop::DragFloat("Gap Length", &ioComponent.gapLength, 0.2f, 0.0f, 1000.0f);
	prop::Checkbox("Start Arrow", &ioComponent.startArrow);
	prop::Checkbox("End Arrow", &ioComponent.endArrow);
	if (ioComponent.startArrow || ioComponent.endArrow)
		prop::DragFloat("Arrow Size", &ioComponent.arrowSize, 0.2f, 1.0f, 200.0f);
	if (widgets::subHeader("Ends")) {
		lineEndProps("Start", ioComponent.start, iOwner);
		lineEndProps("End", ioComponent.end, iOwner);
	}
}

void renderProps(UiDragDrop& ioComponent) {
	prop::Checkbox("Drag Source", &ioComponent.dragSource);
	fieldTooltip("The mouse can pick the widget up (the row under the mouse for a list).");
	prop::Checkbox("Drop Target", &ioComponent.dropTarget);
	fieldTooltip("Something dragged can be dropped on the widget.");
	prop::InputText("Payload", &ioComponent.payload);
	fieldTooltip("Text carried by a drag from this widget and drawn at the mouse; the name of the widget when empty.");
	prop::InputText("Accepts", &ioComponent.accepts);
	fieldTooltip("Payload the target takes; empty takes every payload.");
	prop::ColorEdit4("Ghost Color", colorData(ioComponent.ghostColor));
	handlerRow("On Drop", ioComponent.onDropCallback, nullptr,
			   "Lua function called on the target when a drag is dropped on it. Reads _drop_source, _drop_target, "
			   "_drop_payload, _drag_row and _drop_row (rows 1-based, 0 for none).");
}

void renderProps(UiTable& ioComponent) {
	constexpr std::array<const char*, 3> alignments{"Left", "Center", "Right"};
	ImGui::TextDisabled("Rows: %zu (filled from Lua with ui.table_set_rows).", ioComponent.rows.size());
	std::optional<size_t> removed;
	for (size_t index = 0; index < ioComponent.columns.size(); ++index) {
		auto& column = ioComponent.columns[index];
		ImGui::PushID(static_cast<int>(index));
		if (ImGui::TreeNodeEx("Column", ImGuiTreeNodeFlags_DefaultOpen, "Column %zu: %s", index + 1,
							  column.title.c_str())) {
			prop::InputText("Title", &column.title);
			prop::DragFloat("Weight", &column.weight, 0.05f, 0.0f, 100.0f);
			fieldTooltip("Share of the width of the table this column takes, against the other columns.");
			auto alignment = static_cast<int>(column.alignment);
			if (widgets::combo("Alignment", &alignment, alignments))
				column.alignment = static_cast<data::fonts::HorizontalAlignment>(alignment);
			prop::Checkbox("Sortable", &column.sortable);
			fieldTooltip("A click on the header sorts by the column.");
			if (ImGui::SmallButton("Remove Column"))
				removed = index;
			ImGui::TreePop();
		}
		ImGui::PopID();
	}
	if (removed) {
		ioComponent.columns.erase(ioComponent.columns.begin() + static_cast<std::ptrdiff_t>(*removed));
		if (ioComponent.sortColumn >= static_cast<int32_t>(ioComponent.columns.size()))
			ioComponent.sortColumn = -1;
	}
	if (ImGui::SmallButton("Add Column"))
		ioComponent.columns.push_back({.title = std::format("Column {}", ioComponent.columns.size() + 1)});
	prop::DragFloat("Header Height", &ioComponent.headerHeight, 0.5f, 4.0f, 200.0f);
	fieldTooltip("Height of the header above the rows, in reference pixels.");
	auto sortColumn = ioComponent.sortColumn;
	if (prop::DragInt("Sort Column", &sortColumn, 1.0f, -1,
					  std::max(static_cast<int>(ioComponent.columns.size()) - 1, -1)))
		ioComponent.sortColumn = sortColumn;
	fieldTooltip("Column the rows are sorted by, 0-based; -1 keeps the order of the data.");
	prop::Checkbox("Sort Ascending", &ioComponent.sortAscending);
	auto widget = styledWidget(ioComponent.style);
	stylePicker(widget);
	styled(widget, Secondary, [&]() -> void { prop::ColorEdit4("Header Color", colorData(ioComponent.headerColor)); });
	styled(widget, TextColor,
		   [&]() -> void { prop::ColorEdit4("Header Text Color", colorData(ioComponent.headerTextColor)); });
	prop::ColorEdit4("Grid Color", colorData(ioComponent.gridColor));
	handlerRow("On Sort", ioComponent.onSortCallback, nullptr,
			   "Lua function called after a header click sorted the table. Reads _table_entity, _sort_column "
			   "(1-based) and _sort_ascending.");
	handlerRow("On Select", ioComponent.onSelectCallback, nullptr,
			   "Lua function called when the selection changes. Reads _table_entity and _selected_row (1-based, "
			   "in the order the data was given).");
}

void renderProps(UiTooltip& ioComponent) {
	prop::InputTextMultiline("Text", &ioComponent.text, ImVec2(0, 60));
	fieldTooltip("Text shown near the mouse once the widget has been hovered for the delay.");
	prop::DragFloat("Delay", &ioComponent.delay, 0.01f, 0.0f, 10.0f);
	fieldTooltip("Hover time before the tooltip shows, in seconds.");
	prop::DragFloat("Font Size", &ioComponent.fontSize, 0.5f, 1.0f, 200.0f);
	prop::DragFloat("Padding", &ioComponent.padding, 0.5f, 0.0f, 100.0f);
	prop::DragFloat2("Offset", ioComponent.offset.data(), 0.5f, -500.0f, 500.0f);
	fieldTooltip("Offset of the box from the mouse, in reference pixels.");
	prop::ColorEdit4("Background", reinterpret_cast<float*>(&ioComponent.backgroundColor));
	prop::ColorEdit4("Text Color", reinterpret_cast<float*>(&ioComponent.textColor));
}

void renderProps(UiToolCursor& ioComponent) {
	widgets::textureField("Texture", ioComponent.texture);
	prop::ColorEdit4("Tint", reinterpret_cast<float*>(&ioComponent.tint));
	prop::DragFloat2("Size", ioComponent.size.data(), 1.0f, 1.0f, 1024.0f);
	fieldTooltip("Size of the sprite in reference pixels.");
	prop::DragFloat2("Hotspot", ioComponent.hotspot.data(), 0.01f, 0.0f, 1.0f);
	fieldTooltip("Point of the sprite put on the mouse: (0,0) = top-left, (1,1) = bottom-right.");
	prop::Checkbox("Active", &ioComponent.active);
	fieldTooltip("Drawn over the HUD in play; a script switches it with ui.set_tool_cursor.");
}

void renderProps(HudMarker& ioComponent) {
	prop::Checkbox("Enabled", &ioComponent.enabled);
	fieldTooltip("Draw the marker; a script switches it with entity.set_hud_marker_enabled.");
	widgets::textureField("Icon", ioComponent.icon);
	fieldTooltip("Icon drawn over the entity; a diamond of the colour without one.");
	prop::ColorEdit4("Color", reinterpret_cast<float*>(&ioComponent.color));
	fieldTooltip("Colour multiplied with the icon, also the colour of the edge arrow.");
	prop::DragFloat2("Size", ioComponent.size.data(), 1.0f, 1.0f, 512.0f, "%.0f");
	fieldTooltip("Size of the icon in reference pixels (1280x720, scaled with the screen height).");
	drawVec3Control("Offset", ioComponent.offset);
	fieldTooltip("Anchor relative to the entity origin, in world units: above the head of a character.");
	prop::InputText("Label", &ioComponent.label);
	fieldTooltip("Text drawn under the icon; empty draws none.");
	prop::ColorEdit4("Label Color", reinterpret_cast<float*>(&ioComponent.labelColor));
	prop::DragFloat("Font Size", &ioComponent.fontSize, 0.5f, 4.0f, 128.0f, "%.1f");
	fieldTooltip("Font size of the label, in reference pixels.");
	prop::Checkbox("Show Distance", &ioComponent.showDistance);
	fieldTooltip("Append the distance to the player (the camera without a Player) to the label.");
	prop::DragFloat("Max Distance", &ioComponent.maxDistance, 0.5f, 0.0f, 100000.f, "%.1f");
	fieldTooltip("Hide the marker farther than this distance from the player; 0 never hides it.");
	prop::Checkbox("Off-screen Indicator", &ioComponent.offscreenIndicator);
	fieldTooltip("Keep the marker on the screen edge with an arrow when the entity is out of view.");
	ImGui::BeginDisabled(!ioComponent.offscreenIndicator);
	prop::DragFloat("Edge Margin", &ioComponent.edgeMargin, 0.5f, 0.0f, 512.0f, "%.0f");
	fieldTooltip("Distance between an edge marker and the screen border, in reference pixels.");
	widgets::textureField("Arrow", ioComponent.arrow);
	fieldTooltip("Sprite of the edge arrow, pointing right in the texture; a chevron of the colour without one.");
	ImGui::EndDisabled();
}

void renderProps(UiFocus& ioComponent, const Entity& iOwner) {
	prop::Checkbox("Focusable", &ioComponent.focusable);
	fieldTooltip("Whether the keyboard and the gamepad can reach the widget.");
	prop::Checkbox("Initial", &ioComponent.initial);
	fieldTooltip("Takes the focus, shown, as soon as the scene plays; a lost focus restarts from it.");
	uiEntityPicker("Up", ioComponent.up, iOwner);
	fieldTooltip("Widget the focus goes to on ui_up. (nearest): the nearest one above.");
	uiEntityPicker("Down", ioComponent.down, iOwner);
	fieldTooltip("Widget the focus goes to on ui_down. (nearest): the nearest one below.");
	uiEntityPicker("Left", ioComponent.left, iOwner);
	fieldTooltip("Widget the focus goes to on ui_left. (nearest): the nearest one on the left.");
	uiEntityPicker("Right", ioComponent.right, iOwner);
	fieldTooltip("Widget the focus goes to on ui_right. (nearest): the nearest one on the right.");
	handlerRow("On Focus", ioComponent.onFocusCallback, nullptr,
			   "Lua function called when the widget takes the focus. Receives the widget id in _focused_entity.");
	prop::ColorEdit4("Highlight", reinterpret_cast<float*>(&ioComponent.highlightColor));
	prop::DragFloat("Thickness", &ioComponent.highlightThickness, 0.1f, 0.5f, 32.0f);
	fieldTooltip("Thickness of the frame around the focused widget, in reference pixels.");
}

}// namespace owl::gui::component
