/**
 * @file renderScript.cpp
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
// A value as the reset tooltip shows it.
auto describeValue(const script::ScriptValue& iValue) -> std::string {
	return std::visit(
			[](const auto& iAlternative) -> std::string {
				using Alternative = std::decay_t<decltype(iAlternative)>;
				if constexpr (std::is_same_v<Alternative, bool>) {
					return iAlternative ? "true" : "false";
				} else if constexpr (std::is_same_v<Alternative, std::string>) {
					return "\"" + iAlternative + "\"";
				} else if constexpr (std::is_same_v<Alternative, std::vector<double>> ||
									 std::is_same_v<Alternative, std::vector<std::string>>) {
					return std::format("{} items", iAlternative.size());
				} else if constexpr (std::is_same_v<Alternative, std::array<float, 2>> ||
									 std::is_same_v<Alternative, std::array<float, 3>> ||
									 std::is_same_v<Alternative, std::array<float, 4>>) {
					std::string text;
					for (const auto component: iAlternative)
						text += std::format("{}{:g}", text.empty() ? "" : ", ", component);
					return text;
				} else {
					return std::format("{}", iAlternative);
				}
			},
			iValue);
}

// Clamp a component to the range the script declares.
auto clampToRange(const float iValue, const script::ScriptProperty& iProperty) -> float {
	return std::clamp(iValue, iProperty.min.value_or(-FLT_MAX), iProperty.max.value_or(FLT_MAX));
}

// One element row of a list property: the value and a remove button; true when the element is to be removed.
template<typename Draw>
auto listElementRow(const size_t iIndex, Draw&& iDraw) -> bool {
	ImGui::PushID(static_cast<int>(iIndex));
	const float side = ImGui::GetFrameHeight();
	ImGui::Indent();
	ImGui::SetNextItemWidth(std::max(side, ImGui::GetContentRegionAvail().x - side - ImGui::GetStyle().ItemSpacing.x));
	std::forward<Draw>(iDraw)();
	ImGui::SameLine();
	const bool removed = widgets::iconButton("##remove", {.glyph = icon::x, .tooltip = "Remove"});
	ImGui::Unindent();
	ImGui::PopID();
	return removed;
}

// The editor of a list property, under its row: one row per element and the add button on the property row.
template<typename Element, typename DrawElement>
auto editList(std::vector<Element>& ioList, const bool iAdd, DrawElement&& iDrawElement) -> bool {
	bool changed = false;
	if (iAdd) {
		ioList.emplace_back();
		changed = true;
	}
	std::optional<size_t> removed;
	for (size_t index = 0; index < ioList.size(); ++index) {
		if (listElementRow(index, [&]() -> void { changed |= iDrawElement(ioList[index]); }))
			removed = index;
	}
	if (removed) {
		ioList.erase(ioList.begin() + static_cast<std::ptrdiff_t>(*removed));
		changed = true;
	}
	return changed;
}

// Height of a string property field: its wrapped text, from one line up to eight, then it scrolls.
auto stringFieldHeight(const std::string& iText, const float iWidth) -> float {
	constexpr float maxLines = 8.f;
	const auto& style = ImGui::GetStyle();
	const float lineHeight = ImGui::GetTextLineHeight();
	const float wrapWidth = std::max(1.f, iWidth - style.FramePadding.x * 2.f - style.ScrollbarSize);
	const float textHeight = ImGui::CalcTextSize(iText.c_str(), nullptr, false, wrapWidth).y;
	return std::clamp(textHeight, lineHeight, lineHeight * maxLines) + style.FramePadding.y * 2.f;
}

struct ScriptPropertyRange {
	float step = 0.1f;
	bool ranged = false;
	float min = 0.f;
	float max = 0.f;
};

auto drawScriptPropertyField(script::ScriptProperty& ioProperty, const char* iId, const float iFieldWidth,
							 const ScriptPropertyRange& iRange) -> bool {
	using Type = script::ScriptPropertyType;
	const auto [step, ranged, rangeMin, rangeMax] = iRange;
	const float fieldWidth = iFieldWidth;
	bool addRequested = false;
	switch (ioProperty.type) {
		case Type::Float:
			{
				auto value = std::get<float>(ioProperty.value);
				if (ImGui::DragFloat(iId, &value, step, rangeMin, rangeMax))
					ioProperty.value = value;
				break;
			}
		case Type::Int:
			{
				auto value = static_cast<int>(std::get<int64_t>(ioProperty.value));
				const auto minInt = ranged ? static_cast<int>(ioProperty.min.value_or(-1e9f)) : 0;
				const auto maxInt = ranged ? static_cast<int>(ioProperty.max.value_or(1e9f)) : 0;
				if (ImGui::DragInt(iId, &value, ioProperty.step.value_or(1.f), minInt, maxInt))
					ioProperty.value = static_cast<int64_t>(value);
				break;
			}
		case Type::String:
			{
				auto value = std::get<std::string>(ioProperty.value);
				if (ImGui::InputTextMultiline(iId, &value, {fieldWidth, stringFieldHeight(value, fieldWidth)},
											  ImGuiInputTextFlags_WordWrap))
					ioProperty.value = value;
				break;
			}
		case Type::Bool:
			{
				auto value = std::get<bool>(ioProperty.value);
				if (widgets::toggle(iId, &value))
					ioProperty.value = value;
				break;
			}
		case Type::Color:
			{
				auto value = std::get<std::array<float, 4>>(ioProperty.value);
				if (ImGui::ColorEdit4(iId, value.data()))
					ioProperty.value = value;
				break;
			}
		case Type::Vec2:
			{
				auto value = std::get<std::array<float, 2>>(ioProperty.value);
				if (widgets::vectorField(iId, value, step, "%.2f", fieldWidth)) {
					for (auto& component: value) component = clampToRange(component, ioProperty);
					ioProperty.value = value;
				}
				break;
			}
		case Type::Vec3:
			{
				auto value = std::get<std::array<float, 3>>(ioProperty.value);
				if (widgets::vectorField(iId, value, step, "%.2f", fieldWidth)) {
					for (auto& component: value) component = clampToRange(component, ioProperty);
					ioProperty.value = value;
				}
				break;
			}
		case Type::Entity:
			{
				auto value = std::get<uint64_t>(ioProperty.value);
				if (scriptEntityPicker(value, fieldWidth))
					ioProperty.value = value;
				break;
			}
		case Type::Numbers:
			ImGui::AlignTextToFramePadding();
			ImGui::TextDisabled("%zu items", std::get<std::vector<double>>(ioProperty.value).size());
			ImGui::SameLine();
			addRequested = widgets::iconButton("##add", {.glyph = icon::plus, .tooltip = "Add an item"});
			break;
		case Type::Strings:
			ImGui::AlignTextToFramePadding();
			ImGui::TextDisabled("%zu items", std::get<std::vector<std::string>>(ioProperty.value).size());
			ImGui::SameLine();
			addRequested = widgets::iconButton("##add", {.glyph = icon::plus, .tooltip = "Add an item"});
			break;
	}
	return addRequested;
}

// Inspector row of one script property: the editor of its type, then a reset button to the value the script declares.
void drawScriptProperty(script::ScriptProperty& ioProperty) {
	using Type = script::ScriptPropertyType;
	const bool modified = ioProperty.value != ioProperty.defaultValue;
	const float side = ImGui::GetFrameHeight();
	const float step = ioProperty.step.value_or(0.1f);
	const bool ranged = ioProperty.min || ioProperty.max;
	const float rangeMin = ranged ? ioProperty.min.value_or(-FLT_MAX) : 0.f;
	const float rangeMax = ranged ? ioProperty.max.value_or(FLT_MAX) : 0.f;
	bool addRequested = false;
	prop::row(ioProperty.name.c_str(), [&](const char* iId) -> bool {
		// Measured after the label: the field takes what is left of the row but the reset button.
		const float fieldWidth =
				std::max(side, std::floor(ImGui::GetContentRegionAvail().x) - side - ImGui::GetStyle().ItemSpacing.x);
		ImGui::SetNextItemWidth(fieldWidth);
		addRequested = drawScriptPropertyField(ioProperty, iId, fieldWidth, {step, ranged, rangeMin, rangeMax});
		ImGui::SameLine();
		const auto description =
				std::format("Back to {}, the default of the script.", describeValue(ioProperty.defaultValue));
		if (widgets::iconButton("##reset", {.glyph = icon::rotateCcw,
											.tooltip = "Reset to default",
											.description = description.c_str(),
											.disabled = !modified}))
			ioProperty.value = ioProperty.defaultValue;
		return false;
	});
	if (ioProperty.type == Type::Numbers) {
		auto list = std::get<std::vector<double>>(ioProperty.value);
		if (editList(list, addRequested, [&](double& ioElement) -> bool {
				auto value = static_cast<float>(ioElement);
				const bool edited = ImGui::DragFloat("##value", &value, step, rangeMin, rangeMax);
				if (edited)
					ioElement = static_cast<double>(value);
				return edited;
			}))
			ioProperty.value = std::move(list);
	} else if (ioProperty.type == Type::Strings) {
		auto list = std::get<std::vector<std::string>>(ioProperty.value);
		if (editList(list, addRequested,
					 [](std::string& ioElement) -> bool { return ImGui::InputText("##value", &ioElement); }))
			ioProperty.value = std::move(list);
	}
}
}// namespace

namespace detail {
// Combo over the entities of the inspected scene by name, with a filter and a "none" entry.
auto scriptEntityPicker(uint64_t& ioTarget, const float iWidth) -> bool {
	const Scene* const scene = inspectedScene();
	const core::UUID current{ioTarget};
	std::string preview = ioTarget != 0 ? "(missing)" : "(none)";
	if (scene != nullptr && ioTarget != 0) {
		if (const Entity found = scene->findEntityByUUID(current); found)
			preview = found.getName();
	}
	ImGui::SetNextItemWidth(iWidth);
	bool changed = false;
	if (widgets::beginCombo("##entity", preview.c_str())) {
		static ImGuiTextFilter s_filter;
		s_filter.Draw("##filter", -FLT_MIN);
		if (ImGui::Selectable("(none)", ioTarget == 0)) {
			ioTarget = 0;
			changed = true;
		}
		if (scene != nullptr) {
			for (const auto view = scene->view<ID>(); const auto entity: view) {
				const Entity candidate{entity, const_cast<Scene*>(scene)};
				if (!s_filter.PassFilter(candidate.getName().c_str()))
					continue;
				const auto uuid = view.get<ID>(entity).id;
				ImGui::PushID(static_cast<int>(static_cast<uint64_t>(uuid) & 0x7fffffff));
				if (ImGui::Selectable(candidate.getName().c_str(), static_cast<uint64_t>(uuid) == ioTarget)) {
					ioTarget = static_cast<uint64_t>(uuid);
					changed = true;
				}
				ImGui::PopID();
			}
		}
		ImGui::EndCombo();
	}
	return changed;
}
}// namespace detail

void renderProps(LuaScript& ioComponent) {
	if (assetPathRow("Script", ioComponent.scriptPath, "drop a .lua or .owlvs file",
					 "Open the script in its editor.")) {
		ioComponent.scriptPath.clear();
		ioComponent.properties.clear();
	}
	if (ioComponent.scriptPath.empty())
		widgets::notice("No script: drop a .lua file or a visual script from the Content Browser on the field.");
	if (std::filesystem::path dropped; widgets::assetDropTarget(widgets::AssetKind::LuaScript, dropped))
		ioComponent.scriptPath = dropped.string();
	syncScriptProperties(ioComponent);
	renderHooks(ioComponent);
	if (!ioComponent.properties.empty() && widgets::subHeader("Properties", true)) {
		for (size_t idx = 0; idx < ioComponent.properties.size(); ++idx) {
			// Index-based PushID prevents collisions if two properties share a name.
			ImGui::PushID(static_cast<int>(idx));
			drawScriptProperty(ioComponent.properties[idx]);
			ImGui::PopID();
		}
	}
}

void renderProps(ScriptedComponent& ioComponent) {
	if (ioComponent.fields.empty())
		widgets::notice("The mod declares no field for this component.");
	for (size_t idx = 0; idx < ioComponent.fields.size(); ++idx) {
		ImGui::PushID(static_cast<int>(idx));
		drawScriptProperty(ioComponent.fields[idx]);
		ImGui::PopID();
	}
}

void renderProps(Canvas& ioComponent) {
	enumCombo("Space", ioComponent.space);
	fieldTooltip("ScreenOverlay: drawn by the HUD pass, in pixels on top of every render layer.");
	prop::DragInt("Sort Order", &ioComponent.sortOrder);
	fieldTooltip("Higher sort order renders on top. Used to layer multiple canvases.");
	prop::DragFloat2("Reference Resolution", ioComponent.referenceResolution.data(), 1.0f, 1.0f, 16384.0f);
	fieldTooltip("Resolution the widgets are authored at, in pixels (1280 x 720 by default).");
	enumCombo("Scale Mode", ioComponent.scaleMode);
	fieldTooltip("ConstantPixels: one pixel per pixel. ScaleWithHeight: the reference height fills the screen. "
				 "MatchSmallerSide: the whole reference resolution fits in the screen.");
	prop::Checkbox("Wrap Focus", &ioComponent.wrapFocus);
	fieldTooltip("The keyboard and gamepad focus jumps to the opposite end of the menu when nothing lies ahead.");
}

void renderProps(SequencePlayer& ioComponent) {
	if (assetPathRow("Sequence", ioComponent.sequence, "drop a .owlseq", "Open the sequence in its editor."))
		ioComponent.sequence.clear();
	if (std::filesystem::path dropped; extensionDropTarget({".owlseq"}, dropped))
		ioComponent.sequence = dropped.generic_string();
	fieldTooltip("Cutscene played: its camera tracks drive the camera, its events call Lua functions.");
	auto camera = static_cast<uint64_t>(ioComponent.camera);
	prop::row("Camera", [&](const char*) -> bool {
		if (scriptEntityPicker(camera, ImGui::GetContentRegionAvail().x)) {
			ioComponent.camera = core::UUID{camera};
			return true;
		}
		return false;
	});
	fieldTooltip("Entity holding the Camera driven while the sequence plays; none: this entity.");
	prop::Checkbox("Play On Start", &ioComponent.playOnStart);
	fieldTooltip("Start the sequence when the scene enters Play; otherwise Lua `sequence.play`.");
	prop::Checkbox("Loop", &ioComponent.loop);
	fieldTooltip("Start again at the end instead of giving the camera back.");
	prop::DragFloat("Speed", &ioComponent.speed, 0.01f, 0.f, 10.f, "%.2f");
	fieldTooltip("Playback speed: 1 real time, 0 paused.");
	prop::InputText("On Finished", &ioComponent.onFinished);
	fieldTooltip("Lua function called when the sequence ends or is stopped, in the script of this entity, else the "
				 "scene script.");
}

}// namespace owl::gui::component
