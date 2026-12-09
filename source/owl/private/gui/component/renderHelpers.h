/**
 * @file renderHelpers.h
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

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
#include <magic_enum/magic_enum.hpp>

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
#include <vector>

namespace owl::gui::component::detail {

using namespace owl::scene;
using namespace owl::scene::component;

namespace prop {

// Inspector rows, same signatures as the ImGui calls they replace: the label on the left (38 %), the widget after it.
template<typename Draw>
inline auto row(const char* iLabel, Draw&& iDraw) -> bool {
	const char* hidden = std::strstr(iLabel, "##");
	const size_t visible = hidden != nullptr ? static_cast<size_t>(hidden - iLabel) : std::strlen(iLabel);
	if (visible == 0)
		return std::forward<Draw>(iDraw)(iLabel);
	const float startX = ImGui::GetCursorPosX();
	const float labelWidth = std::floor(ImGui::GetContentRegionAvail().x * 0.38f);
	ImGui::AlignTextToFramePadding();
	ImGui::PushStyleColor(ImGuiCol_Text, vec(UiLayer::getTheme().textMuted));
	ImGui::TextUnformatted(iLabel, iLabel + visible);
	ImGui::PopStyleColor();
	// SetCursorPosX, not SameLine(x): inside a group SameLine adds the group offset to a position that holds it already.
	ImGui::SameLine();
	ImGui::SetCursorPosX(startX + labelWidth);
	ImGui::SetNextItemWidth(-FLT_MIN);
	const std::string id = std::string{"##"} + iLabel;
	return std::forward<Draw>(iDraw)(id.c_str());
}

inline auto DragFloat(const char* iLabel, float* ioValue, const float iSpeed = 1.f, const float iMin = 0.f,
					  const float iMax = 0.f, const char* iFormat = "%.3f", const ImGuiSliderFlags iFlags = 0) -> bool {
	return row(iLabel, [&](const char* iId) -> bool {
		return ImGui::DragFloat(iId, ioValue, iSpeed, iMin, iMax, iFormat, iFlags);
	});
}

inline auto DragFloat2(const char* iLabel, float* ioValues, const float iSpeed = 1.f, const float iMin = 0.f,
					   const float iMax = 0.f, const char* iFormat = "%.3f", const ImGuiSliderFlags iFlags = 0)
		-> bool {
	return row(iLabel, [&](const char* iId) -> bool {
		return ImGui::DragFloat2(iId, ioValues, iSpeed, iMin, iMax, iFormat, iFlags);
	});
}

inline auto DragFloat3(const char* iLabel, float* ioValues, const float iSpeed = 1.f, const float iMin = 0.f,
					   const float iMax = 0.f, const char* iFormat = "%.3f", const ImGuiSliderFlags iFlags = 0)
		-> bool {
	return row(iLabel, [&](const char* iId) -> bool {
		return ImGui::DragFloat3(iId, ioValues, iSpeed, iMin, iMax, iFormat, iFlags);
	});
}

inline auto InputDouble3(const char* iLabel, double* ioValues, const char* iFormat = "%.4f") -> bool {
	return row(iLabel, [&](const char* iId) -> bool {
		return ImGui::InputScalarN(iId, ImGuiDataType_Double, ioValues, 3, nullptr, nullptr, iFormat);
	});
}

inline auto DragInt(const char* iLabel, int* ioValue, const float iSpeed = 1.f, const int iMin = 0, const int iMax = 0,
					const char* iFormat = "%d", const ImGuiSliderFlags iFlags = 0) -> bool {
	return row(iLabel, [&](const char* iId) -> bool {
		return ImGui::DragInt(iId, ioValue, iSpeed, iMin, iMax, iFormat, iFlags);
	});
}

inline auto DragFloat4(const char* iLabel, float* ioValues, const float iSpeed = 1.f, const float iMin = 0.f,
					   const float iMax = 0.f, const char* iFormat = "%.3f") -> bool {
	return row(iLabel,
			   [&](const char* iId) -> bool { return ImGui::DragFloat4(iId, ioValues, iSpeed, iMin, iMax, iFormat); });
}

template<typename... Args>
inline auto ColorEdit4(const char* iLabel, Args&&... iArgs) -> bool {
	return row(iLabel, [&](const char* iId) -> bool { return ImGui::ColorEdit4(iId, std::forward<Args>(iArgs)...); });
}

template<typename... Args>
inline auto ColorEdit3(const char* iLabel, Args&&... iArgs) -> bool {
	return row(iLabel, [&](const char* iId) -> bool { return ImGui::ColorEdit3(iId, std::forward<Args>(iArgs)...); });
}

template<typename... Args>
inline auto Checkbox(const char* iLabel, Args&&... iArgs) -> bool {
	return row(iLabel, [&](const char* iId) -> bool { return widgets::toggle(iId, std::forward<Args>(iArgs)...); });
}

template<typename... Args>
inline auto InputText(const char* iLabel, Args&&... iArgs) -> bool {
	return row(iLabel, [&](const char* iId) -> bool { return ImGui::InputText(iId, std::forward<Args>(iArgs)...); });
}

inline auto InputTextMultiline(const char* iLabel, std::string* ioText, const ImVec2& iSize = {0.f, 0.f},
							   const ImGuiInputTextFlags iFlags = 0) -> bool {
	return row(iLabel, [&](const char* iId) -> bool { return ImGui::InputTextMultiline(iId, ioText, iSize, iFlags); });
}

template<typename... Args>
inline auto BeginCombo(const char* iLabel, Args&&... iArgs) -> bool {
	return row(iLabel, [&](const char* iId) -> bool { return widgets::beginCombo(iId, std::forward<Args>(iArgs)...); });
}

template<typename... Args>
inline auto Combo(const char* iLabel, Args&&... iArgs) -> bool {
	return row(iLabel, [&](const char* iId) -> bool { return widgets::combo(iId, std::forward<Args>(iArgs)...); });
}

}// namespace prop

auto openAssetHandler() -> std::function<void(const std::filesystem::path&)>&;

// Asset path field: its atlas swatch, the path (read only), then Open in its editor and Clear.
inline auto assetPathRow(const char* iLabel, const std::string& iPath, const char* iHint, const char* iOpenTip,
						 const shared<renderer::gpu::Texture2D>& iPreview = nullptr, const bool iCanOpen = true)
		-> bool {
	bool cleared = false;
	std::ignore = prop::row(iLabel, [&](const char* iId) -> bool {
		const float side = ImGui::GetFrameHeight();
		const float spacing = ImGui::GetStyle().ItemSpacing.x;
		if (iPreview && iPreview->isLoaded()) {
			ImGui::PushID(iId);
			std::ignore = widgets::imageTile("##preview", {.textureId = iPreview->getRendererId(),
														   .uv0 = {0.f, 1.f},
														   .uv1 = {1.f, 0.f},
														   .size = side,
														   .outline = {}});
			ImGui::PopID();
			ImGui::SameLine();
		}
		std::string shown = iPath;
		ImGui::SetNextItemWidth(std::max(side, ImGui::GetContentRegionAvail().x - (side + spacing) * 2.f));
		ImGui::InputTextWithHint(iId, iHint, &shown, ImGuiInputTextFlags_ReadOnly);
		ImGui::SameLine();
		ImGui::PushID(iId);
		if (widgets::iconButton("##open", {.glyph = icon::externalLink,
										   .tooltip = "Open",
										   .description = iOpenTip,
										   .disabled = iPath.empty() || !iCanOpen || !openAssetHandler()}))
			std::ignore = component::openAsset(iPath);
		ImGui::SameLine();
		cleared = widgets::iconButton("##clear", {.glyph = icon::x, .tooltip = "Clear", .disabled = iPath.empty()});
		ImGui::PopID();
		return cleared;
	});
	return cleared;
}

// Read the properties a script declares again when its path or its file changes, keeping the values already set.
void syncScriptProperties(LuaScript& ioComponent);

inline void fieldTooltip(const char* iText) {
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_NoSharedDelay))
		ImGui::SetTooltip("%s", iText);
}

// Functions a script defines, read again when its file changes (at most once a second).
auto scriptFunctionsOf(const std::string& iScriptPath) -> const std::vector<script::ScriptFunction>&;

inline auto findFunction(const std::vector<script::ScriptFunction>& iFunctions, const std::string_view iName)
		-> const script::ScriptFunction* {
	const auto found = std::ranges::find(iFunctions, iName, &script::ScriptFunction::name);
	return found == iFunctions.end() ? nullptr : &*found;
}

auto inspectedScene() -> const Scene*&;

// Small Open button that reveals a function of a script in the code editor.
void openFunctionButton(const char* iId, const std::string& iScriptPath, const uint32_t iLine);

// Inspector row naming a Lua function the engine calls: the name, then the script of the scene that defines it.
void handlerRow(const char* iLabel, std::string& ioName, const char* iDefaultName, const char* iTooltip);

// The hooks the engine calls on a script: defined or not, with the line and an Open button.
void renderHooks(const LuaScript& iComponent);

// Accept a Content Browser item whose extension is one of the given ones (lower case, with the dot).
auto extensionDropTarget(const std::initializer_list<std::string_view> iExtensions, std::filesystem::path& oPath)
		-> bool;

// State of a material fields edit: the override mask and whether the fields carry override boxes.
struct MaterialEdit {
	renderer::MaterialParameters& values;
	uint32_t& fields;
	const renderer::MaterialParameters* inherited;
	bool boxes;
	bool changed = false;
	// Fields a reset button was pressed on this frame.
	uint32_t reset = 0;
};

auto defaultMaterial() -> const renderer::MaterialParameters&;

// The reset slot left of a field: a button when there is something to reset, else the same blank width.
void resetSlot(MaterialEdit& ioEdit, const uint32_t iBit, const bool iResettable);

inline auto drawUnitFloat(const char* iLabel, float& ioValue, const float iMin = 0.f, const float iMax = 1.f) -> bool {
	return prop::DragFloat(iLabel, &ioValue, 0.005f, iMin, iMax);
}

// A field of a component with the reset slot left of it: a button bringing back the default while the value differs.
template<typename T, typename Draw>
inline auto resettable(const char* iLabel, T& ioValue, const T& iDefault, Draw&& iDraw) -> bool {
	const float size = ImGui::GetFrameHeight();
	bool changed = false;
	ImGui::PushID(iLabel);
	if (std::equal_to<T>{}(ioValue, iDefault)) {
		ImGui::Dummy({size, size});
	} else {
		if (ImGui::Button(icon::rotateCcw, {size, size})) {
			ioValue = iDefault;
			changed = true;
		}
		fieldTooltip("Reset to the default value.");
	}
	ImGui::PopID();
	ImGui::SameLine();
	changed |= std::forward<Draw>(iDraw)(iLabel, ioValue);
	return changed;
}

// A float field with its reset slot.
inline auto resetFloat(const char* iLabel, float& ioValue, const float iDefault, const float iSpeed, const float iMin,
					   const float iMax, const char* iFormat = "%.3f", const ImGuiSliderFlags iFlags = 0) -> bool {
	return resettable(iLabel, ioValue, iDefault, [&](const char* iId, float& ioField) -> bool {
		return prop::DragFloat(iId, &ioField, iSpeed, iMin, iMax, iFormat, iFlags);
	});
}

// An unsigned integer field with its reset slot, clamped to a range.
auto resetUint(const char* iLabel, uint32_t& ioValue, const uint32_t iDefault, const float iSpeed, const uint32_t iMin,
			   const uint32_t iMax) -> bool;

// A boolean field with its reset slot.
inline auto resetCheckbox(const char* iLabel, bool& ioValue, const bool iDefault) -> bool {
	return resettable(iLabel, ioValue, iDefault,
					  [](const char* iId, bool& ioField) -> bool { return prop::Checkbox(iId, &ioField); });
}

// An sRGB colour field with its reset slot.
inline auto resetColor(const char* iLabel, math::vec3& ioValue, const math::vec3& iDefault) -> bool {
	return resettable(iLabel, ioValue, iDefault, [](const char* iId, math::vec3& ioField) -> bool {
		return prop::ColorEdit3(iId, ioField.data());
	});
}

// An angle stored in radians, edited in degrees, with its reset slot.
auto resetDegrees(const char* iLabel, float& ioRadians, const float iDefault, const float iMin, const float iMax)
		-> bool;

auto drawDegrees(const char* iLabel, float& ioRadians) -> bool;

template<typename Enum>
inline auto drawEnum(const char* iLabel, Enum& ioValue) -> bool {
	bool changed = false;
	const std::string current{magic_enum::enum_name(ioValue)};
	if (!prop::BeginCombo(iLabel, current.c_str()))
		return false;
	for (const auto value: magic_enum::enum_values<Enum>()) {
		const std::string name{magic_enum::enum_name(value)};
		if (ImGui::Selectable(name.c_str(), value == ioValue)) {
			ioValue = value;
			changed = true;
		}
	}
	ImGui::EndCombo();
	return changed;
}

// Texture map of a material, stored as a serialized texture name (`nam:` relative to the assets, `pat:` absolute).
auto drawMapField(const char* iLabel, std::string& ioName) -> bool;

inline void drawVec3Control(const std::string& iLabel, math::vec3& iValues, const float iResetValue = 0.0f) {
	std::ignore = prop::row(iLabel.c_str(), [&](const char* iId) -> bool {
		const float resetWidth = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.x;
		std::array values{iValues.x(), iValues.y(), iValues.z()};
		const bool changed =
				widgets::vectorField(iId, values, 0.1f, "%.2f", ImGui::GetContentRegionAvail().x - resetWidth);
		if (changed)
			iValues = {values[0], values[1], values[2]};
		const bool modified = std::abs(iValues.x() - iResetValue) > 1e-6f ||
							  std::abs(iValues.y() - iResetValue) > 1e-6f ||
							  std::abs(iValues.z() - iResetValue) > 1e-6f;
		if (!modified)
			return changed;
		ImGui::SameLine();
		// One reset per row: its ID must carry the row, or Translation, Rotation and Scale would share it.
		ImGui::PushID(iId);
		const bool reset = widgets::iconButton("##reset", {.glyph = icon::rotateCcw, .tooltip = "Reset to default"});
		ImGui::PopID();
		if (reset) {
			iValues = {iResetValue, iResetValue, iResetValue};
			return true;
		}
		return changed;
	});
}

auto tilePickField(const char* iLabel, const shared<scene::Tileset>& iTileset, uint32_t& ioTileIndex) -> bool;

// Font combo (every font found), a drop target for a font file and a preview of the chosen font; a null font is the default.
void fontPicker(shared<data::fonts::Font>& ioFont);

// Combo over the entities of the inspected scene by name, with a filter and a "none" entry.
auto scriptEntityPicker(uint64_t& ioTarget, const float iWidth) -> bool;

// Combo over every value of an enum, named by magic_enum.
template<typename Enum>
inline void enumCombo(const char* iLabel, Enum& ioValue) {
	const std::string current{magic_enum::enum_name(ioValue)};
	if (!prop::BeginCombo(iLabel, current.c_str()))
		return;
	for (const auto value: magic_enum::enum_values<Enum>()) {
		const std::string name{magic_enum::enum_name(value)};
		if (ImGui::Selectable(name.c_str(), value == ioValue))
			ioValue = value;
	}
	ImGui::EndCombo();
}

inline auto removeButton(const char* iTooltip) -> bool {
	return widgets::iconButton("##remove", {.glyph = icon::x, .tooltip = iTooltip});
}

template<typename T>
inline void eraseAt(std::vector<T>& ioItems, const std::optional<size_t> iIndex) {
	if (iIndex && *iIndex < ioItems.size())
		ioItems.erase(ioItems.begin() + static_cast<std::ptrdiff_t>(*iIndex));
}

}// namespace owl::gui::component::detail
