/**
 * @file UiRendererTagMigration.cpp
 * @author Silmaen
 * @date 16/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "UiRendererTagMigration.h"

#include "core/SerializerImpl.h"

#include <algorithm>
#include <string>
#include <string_view>

namespace owl::scene {

namespace {

constexpr auto g_uiLayer = "ui";

auto isHudKey(const std::string_view iKey) -> bool { return iKey == "Canvas" || iKey.starts_with("Ui"); }

auto isUiEntity(const core::YamlNode& iEntity) -> bool {
	return std::ranges::any_of(iEntity, [](const core::YamlNode& iItem) -> bool { return isHudKey(iItem.getKey()); });
}

auto isUiTag(const core::YamlNode& iTag) -> bool {
	return iTag.isMap() && iTag["Name"] && iTag["Name"].as<std::string>("") == g_uiLayer;
}

}// namespace

auto dropUiRendererTag(const core::Serializer& ioDocument) -> bool {
	const auto entities = ioDocument.getImpl()->document["Entities"];
	if (!entities.isSequence())
		return true;
	for (const auto& entity: entities.children()) {
		if (entity.isMap() && isUiTag(entity["RendererTag"]) && isUiEntity(entity))
			entity.remove("RendererTag");
	}
	return true;
}

auto hasUiRendererTag(const core::YamlNode& iEntity) -> bool {
	if (!iEntity.isMap() || !iEntity["RendererTag"].isMap() || iEntity["RendererTag"]["Name"].getScalar() != g_uiLayer)
		return false;
	return std::ranges::any_of(iEntity, [](const core::YamlNode& iField) -> bool { return isHudKey(iField.getKey()); });
}

}// namespace owl::scene
