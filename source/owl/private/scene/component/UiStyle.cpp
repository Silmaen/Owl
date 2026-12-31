/**
 * @file UiStyle.cpp
 * @author Silmaen
 * @date 01/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "UiStyleYaml.h"
#include "Vec2Yaml.h"
#include "core/Macros.h"
#include "math/YamlSerializers.h"
#include "renderer/gpu/Texture.h"
#include "scene/component/UiStyle.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace owl::scene::component {

namespace {

constexpr std::array<std::string_view, g_uiStylePropertyCount> g_propertyNames{
		"Background", "Hover",   "Pressed", "Disabled",     "Accent",   "Secondary", "TextColor", "Font",
		"FontSize",   "Outline", "Padding", "CornerRadius", "Gradient", "Border",    "Shadow",    "NineSlice"};

const UiBox g_plainBox{};

struct StyledField {
	std::string_view component;
	std::string_view field;
	UiStyleProperty property;
};

// The fields `applyHudTheme` writes, by their scene keys.
constexpr std::array g_styledFields = std::to_array<StyledField>({
		{"UiPanel", "backgroundColor", UiStyleProperty::Background},
		{"UiButton", "normalColor", UiStyleProperty::Background},
		{"UiButton", "hoverColor", UiStyleProperty::Hover},
		{"UiButton", "pressedColor", UiStyleProperty::Pressed},
		{"UiButton", "disabledColor", UiStyleProperty::Disabled},
		{"UiText", "color", UiStyleProperty::TextColor},
		{"UiText", "font", UiStyleProperty::Font},
		{"UiText", "fontSize", UiStyleProperty::FontSize},
		{"UiText", "outlineColor", UiStyleProperty::Outline},
		{"UiText", "outlineWidth", UiStyleProperty::Outline},
		{"UiCheckbox", "checkedColor", UiStyleProperty::Accent},
		{"UiCheckbox", "textColor", UiStyleProperty::TextColor},
		{"UiCheckbox", "fontSize", UiStyleProperty::FontSize},
		{"UiDropdown", "backgroundColor", UiStyleProperty::Background},
		{"UiDropdown", "hoverColor", UiStyleProperty::Hover},
		{"UiDropdown", "textColor", UiStyleProperty::TextColor},
		{"UiDropdown", "fontSize", UiStyleProperty::FontSize},
		{"UiSlider", "trackColor", UiStyleProperty::Background},
		{"UiSlider", "fillColor", UiStyleProperty::Accent},
		{"UiSlider", "handleColor", UiStyleProperty::Secondary},
		{"UiProgressBar", "backgroundColor", UiStyleProperty::Background},
		{"UiProgressBar", "fillColor", UiStyleProperty::Accent},
		{"UiList", "rowColor", UiStyleProperty::Background},
		{"UiList", "rowAltColor", UiStyleProperty::Secondary},
		{"UiList", "hoverColor", UiStyleProperty::Hover},
		{"UiList", "selectedColor", UiStyleProperty::Accent},
		{"UiList", "textColor", UiStyleProperty::TextColor},
		{"UiList", "fontSize", UiStyleProperty::FontSize},
		{"UiTable", "headerColor", UiStyleProperty::Secondary},
		{"UiTable", "headerTextColor", UiStyleProperty::TextColor},
		{"UiLine", "color", UiStyleProperty::Accent},
		{"UiPlot", "backgroundColor", UiStyleProperty::Background},
		{"UiPlot", "textColor", UiStyleProperty::TextColor},
		{"UiPlot", "fontSize", UiStyleProperty::FontSize},
		{"UiWindow", "bodyColor", UiStyleProperty::Background},
		{"UiWindow", "titleColor", UiStyleProperty::Accent},
		{"UiWindow", "titleTextColor", UiStyleProperty::TextColor},
		{"UiWindow", "titleFontSize", UiStyleProperty::FontSize},
		{"Box", "cornerRadius", UiStyleProperty::CornerRadius},
		{"Box", "bottomTint", UiStyleProperty::Gradient},
		{"Box", "borderColor", UiStyleProperty::Border},
		{"Box", "borderWidth", UiStyleProperty::Border},
		{"Box", "shadowColor", UiStyleProperty::Shadow},
		{"Box", "shadowOffset", UiStyleProperty::Shadow},
		{"Box", "shadowBlur", UiStyleProperty::Shadow},
		{"Box", "texture", UiStyleProperty::NineSlice},
		{"Box", "sliceInsets", UiStyleProperty::NineSlice},
});

}// namespace

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wfloat-equal")
auto UiBox::operator==(const UiBox& iOther) const -> bool = default;

auto UiBox::getTextureReference() const -> std::string {
	return texture ? texture->getSerializeString() : textureReference;
}
OWL_DIAG_POP

auto getStylePropertyName(const UiStyleProperty iProperty) -> std::string_view {
	return g_propertyNames[static_cast<size_t>(iProperty)];
}

namespace utils {

void emitBoxFields(core::YamlEmitter& ioEmitter, const UiBox& iBox) {
	if (iBox.cornerRadius > 0.f)
		ioEmitter << core::yaml::Key << "cornerRadius" << core::yaml::Value << iBox.cornerRadius;
	if (iBox.bottomTint != g_plainBox.bottomTint)
		ioEmitter << core::yaml::Key << "bottomTint" << core::yaml::Value << iBox.bottomTint;
	if (iBox.borderWidth > 0.f) {
		ioEmitter << core::yaml::Key << "borderColor" << core::yaml::Value << iBox.borderColor;
		ioEmitter << core::yaml::Key << "borderWidth" << core::yaml::Value << iBox.borderWidth;
	}
	if (iBox.shadowColor.a() > 0.f) {
		ioEmitter << core::yaml::Key << "shadowColor" << core::yaml::Value << iBox.shadowColor;
		emitVec2(ioEmitter, "shadowOffset", iBox.shadowOffset);
		ioEmitter << core::yaml::Key << "shadowBlur" << core::yaml::Value << iBox.shadowBlur;
	}
	if (const auto reference = iBox.getTextureReference(); !reference.empty()) {
		ioEmitter << core::yaml::Key << "texture" << core::yaml::Value << reference;
		ioEmitter << core::yaml::Key << "sliceInsets" << core::yaml::Value << iBox.sliceInsets;
	}
}

void emitBox(core::YamlEmitter& ioEmitter, const UiBox& iBox) {
	if (iBox.isPlain())
		return;
	ioEmitter << core::yaml::Key << "Box" << core::yaml::Value << core::yaml::BeginMap;
	emitBoxFields(ioEmitter, iBox);
	ioEmitter << core::yaml::EndMap;
}

void readBoxFields(const core::YamlNode& iNode, UiBox& ioBox) {
	if (!iNode.isMap())
		return;
	ioBox.cornerRadius = iNode["cornerRadius"].as<float>(ioBox.cornerRadius);
	if (iNode["bottomTint"])
		ioBox.bottomTint = iNode["bottomTint"].as<math::vec4>();
	if (iNode["borderColor"])
		ioBox.borderColor = iNode["borderColor"].as<math::vec4>();
	ioBox.borderWidth = iNode["borderWidth"].as<float>(ioBox.borderWidth);
	if (iNode["shadowColor"])
		ioBox.shadowColor = iNode["shadowColor"].as<math::vec4>();
	readVec2(iNode, "shadowOffset", ioBox.shadowOffset);
	ioBox.shadowBlur = iNode["shadowBlur"].as<float>(ioBox.shadowBlur);
	if (iNode["texture"])
		ioBox.textureReference = iNode["texture"].as<std::string>();
	if (iNode["sliceInsets"])
		ioBox.sliceInsets = iNode["sliceInsets"].as<math::vec4>();
}

void readBox(const core::YamlNode& iNode, UiBox& ioBox) { readBoxFields(iNode["Box"], ioBox); }

void emitStyleMask(core::YamlEmitter& ioEmitter, const char* iKey, const uint32_t iMask) {
	ioEmitter << core::yaml::Key << iKey << core::yaml::Value << core::yaml::Flow << core::yaml::BeginSeq;
	for (uint8_t index = 0; index < g_uiStylePropertyCount; ++index) {
		const auto property = static_cast<UiStyleProperty>(index);
		if ((iMask & styleBit(property)) != 0)
			ioEmitter << std::string{getStylePropertyName(property)};
	}
	ioEmitter << core::yaml::EndSeq;
}

auto readStyleMask(const core::YamlNode& iNode) -> uint32_t {
	uint32_t mask = 0;
	if (!iNode.isSequence())
		return mask;
	for (const auto item: iNode) {
		const auto name = item.as<std::string>(std::string{});
		for (uint8_t index = 0; index < g_uiStylePropertyCount; ++index)
			if (g_propertyNames[index] == name)
				mask |= 1u << index;
	}
	return mask;
}

auto findStyleProperty(const std::string_view iComponent, const std::string_view iField)
		-> std::optional<UiStyleProperty> {
	const auto* const found = std::ranges::find_if(g_styledFields, [&](const StyledField& iStyled) -> bool {
		return iStyled.component == iComponent && iStyled.field == iField;
	});
	return found != g_styledFields.end() ? std::optional{found->property} : std::nullopt;
}

void emitStyleRef(core::YamlEmitter& ioEmitter, const UiStyleRef& iStyle) {
	if (iStyle.name.empty() && iStyle.overrides == 0)
		return;
	ioEmitter << core::yaml::Key << "style" << core::yaml::Value << iStyle.name;
	if (iStyle.overrides != 0)
		emitStyleMask(ioEmitter, "styleOverrides", iStyle.overrides);
}

void readStyleRef(const core::YamlNode& iNode, UiStyleRef& ioStyle) {
	ioStyle.name = iNode["style"].as<std::string>(ioStyle.name);
	// The file leaves an empty mask out.
	ioStyle.overrides = readStyleMask(iNode["styleOverrides"]);
}

}// namespace utils

}// namespace owl::scene::component
