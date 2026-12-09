/**
 * @file HudLayoutMigration.cpp
 * @author Silmaen
 * @date 15/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "HudLayoutMigration.h"

#include "core/SerializerImpl.h"
#include "scene/component/Canvas.h"
#include "scene/component/UiRect.h"

#include <magic_enum/magic_enum.hpp>

#include <string>

namespace owl::scene {

namespace {

auto readFloat(const core::YamlNode& iNode, const char* iKey, const float iDefault) -> float {
	return iNode[iKey] ? iNode[iKey].as<float>() : iDefault;
}

void setPair(const core::YamlRef& ioMap, const char* iKey, const float iX, const float iY) {
	const auto pair = ioMap.getOrAdd(iKey);
	pair.setSequence();
	pair.append().set(iX);
	pair.append().set(iY);
	pair.setFlow();
}

void convertRect(const core::YamlRef& ioRect) {
	using component::UiRect;
	const auto anchor = ioRect["anchor"] ? magic_enum::enum_cast<UiRect::Anchor>(ioRect["anchor"].as<std::string>())
												   .value_or(UiRect::Anchor::Center)
										 : UiRect::Anchor::Center;
	const auto point = UiRect::getAnchorPoint(anchor);
	const float pivotX = readFloat(ioRect, "pivotX", 0.5f);
	const float pivotY = readFloat(ioRect, "pivotY", 0.5f);
	const float sizeX = readFloat(ioRect, "sizeX", 100.f);
	const float sizeY = readFloat(ioRect, "sizeY", 100.f);
	const float offsetX = readFloat(ioRect, "offsetX", 0.f);
	const float offsetY = readFloat(ioRect, "offsetY", 0.f);
	for (const char* key: {"anchor", "pivotX", "pivotY", "sizeX", "sizeY", "offsetX", "offsetY"}) ioRect.remove(key);
	setPair(ioRect, "anchorMin", point.x(), point.y());
	setPair(ioRect, "anchorMax", point.x(), point.y());
	setPair(ioRect, "pivot", pivotX, 1.f - pivotY);
	setPair(ioRect, "size", sizeX, sizeY);
	setPair(ioRect, "offset", offsetX, -offsetY);
}

auto isLegacyRect(const core::YamlNode& iRect) -> bool { return iRect.isMap() && !iRect["anchorMin"]; }

auto isLegacyCanvas(const core::YamlNode& iCanvas) -> bool { return iCanvas.isMap() && !iCanvas["scaleMode"]; }

}// namespace

auto convertLegacyHudLayout(const core::Serializer& ioDocument) -> bool {
	const auto entities = ioDocument.getImpl()->document["Entities"];
	if (!entities.isSequence())
		return true;
	for (const auto& entity: entities.children()) {
		if (!entity.isMap())
			continue;
		if (const auto rect = entity["UiRect"]; isLegacyRect(rect))
			convertRect(rect);
		if (const auto canvas = entity["Canvas"]; isLegacyCanvas(canvas)) {
			setPair(canvas, "referenceResolution", 1280.f, 720.f);
			canvas.getOrAdd("scaleMode").set(magic_enum::enum_name(component::Canvas::ScaleMode::ConstantPixels));
		}
	}
	return true;
}

auto hasLegacyHudLayout(const core::YamlNode& iEntity) -> bool {
	if (!iEntity.isMap())
		return false;
	const auto rect = iEntity["UiRect"];
	const auto canvas = iEntity["Canvas"];
	return (rect.isMap() && !rect["anchorMin"]) || (canvas.isMap() && !canvas["scaleMode"]);
}

}// namespace owl::scene
