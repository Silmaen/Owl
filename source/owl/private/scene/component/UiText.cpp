/**
 * @file UiText.cpp
 * @author Silmaen
 * @date 10/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "UiStyleYaml.h"
#include "app/Application.h"
#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"
#include "scene/component/UiText.h"

#include <magic_enum/magic_enum.hpp>

namespace owl::scene::component {

namespace {

template<typename Enum>
void readEnum(const core::YamlNode& iNode, const char* iKey, Enum& oValue) {
	if (iNode[iKey])
		oValue = magic_enum::enum_cast<Enum>(iNode[iKey].as<std::string>()).value_or(oValue);
}

template<typename Value>
void readValue(const core::YamlNode& iNode, const char* iKey, Value& oValue) {
	if (iNode[iKey])
		oValue = iNode[iKey].as<Value>();
}

}// namespace

auto UiText::getLayout(const math::vec2& iRectSize) const -> data::fonts::TextLayout {
	return {.fontSize = fontSize,
			.boxSize = iRectSize,
			.horizontal = horizontalAlignment,
			.vertical = verticalAlignment,
			.wrap = wrap,
			.fit = fit,
			.minFontSize = minFontSize,
			.kerning = kerning,
			.lineSpacing = lineSpacing};
}

void UiText::serialize(const core::Serializer& iOut) const {
	auto& emitter = iOut.getImpl()->emitter;
	emitter << core::yaml::Key << key();
	emitter << core::yaml::BeginMap;
	emitter << core::yaml::Key << "text" << core::yaml::Value << text;
	if (!textKey.empty())
		emitter << core::yaml::Key << "textKey" << core::yaml::Value << textKey;
	emitter << core::yaml::Key << "color" << core::yaml::Value << color;
	emitter << core::yaml::Key << "fontSize" << core::yaml::Value << fontSize;
	emitter << core::yaml::Key << "horizontalAlignment" << core::yaml::Value
			<< std::string(magic_enum::enum_name(horizontalAlignment));
	emitter << core::yaml::Key << "verticalAlignment" << core::yaml::Value
			<< std::string(magic_enum::enum_name(verticalAlignment));
	emitter << core::yaml::Key << "wrap" << core::yaml::Value << wrap;
	if (markup)
		emitter << core::yaml::Key << "markup" << core::yaml::Value << markup;
	emitter << core::yaml::Key << "fit" << core::yaml::Value << std::string(magic_enum::enum_name(fit));
	emitter << core::yaml::Key << "minFontSize" << core::yaml::Value << minFontSize;
	emitter << core::yaml::Key << "kerning" << core::yaml::Value << kerning;
	emitter << core::yaml::Key << "lineSpacing" << core::yaml::Value << lineSpacing;
	if (outlineWidth > 0.f) {
		emitter << core::yaml::Key << "outlineColor" << core::yaml::Value << outlineColor;
		emitter << core::yaml::Key << "outlineWidth" << core::yaml::Value << outlineWidth;
	}
	if (backgroundColor.a() > 0.f) {
		emitter << core::yaml::Key << "backgroundColor" << core::yaml::Value << backgroundColor;
		emitter << core::yaml::Key << "backgroundPadding" << core::yaml::Value << backgroundPadding;
	}
	if (font && !font->isDefault())
		emitter << core::yaml::Key << "font" << core::yaml::Value << font->getName();
	utils::emitStyleRef(iOut.getImpl()->emitter, style);
	emitter << core::yaml::EndMap;
}

void UiText::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	readValue(node, "text", text);
	readValue(node, "textKey", textKey);
	readValue(node, "color", color);
	readValue(node, "fontSize", fontSize);
	// A text with the unapplied `alignment` key and no `horizontalAlignment` is centred, as the scene migration does.
	if (node["alignment"] && !node["horizontalAlignment"]) {
		horizontalAlignment = data::fonts::HorizontalAlignment::Center;
		verticalAlignment = data::fonts::VerticalAlignment::Middle;
	}
	readEnum(node, "horizontalAlignment", horizontalAlignment);
	readEnum(node, "verticalAlignment", verticalAlignment);
	readValue(node, "wrap", wrap);
	readValue(node, "markup", markup);
	readEnum(node, "fit", fit);
	readValue(node, "minFontSize", minFontSize);
	readValue(node, "kerning", kerning);
	readValue(node, "lineSpacing", lineSpacing);
	readValue(node, "outlineColor", outlineColor);
	readValue(node, "outlineWidth", outlineWidth);
	readValue(node, "backgroundColor", backgroundColor);
	readValue(node, "backgroundPadding", backgroundPadding);
	if (app::Application::instanced()) {
		auto& lib = app::Application::get().getFontLibrary();
		if (node["font"])
			font = lib.getFont(node["font"].as<std::string>());
		else
			font = lib.getDefaultFont();
	}
	utils::readStyleRef(iNode.getImpl()->node, style);
}

}// namespace owl::scene::component
