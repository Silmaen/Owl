/**
 * @file UiTextMigration.cpp
 * @author Silmaen
 * @date 14/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "UiTextMigration.h"

#include "core/SerializerImpl.h"

namespace owl::scene {

auto centreLegacyUiText(const core::Serializer& ioDocument) -> bool {
	const auto entities = ioDocument.getImpl()->document["Entities"];
	if (!entities.isSequence())
		return true;
	for (const auto& entity: entities.children()) {
		if (!entity.isMap() || !entity["UiText"])
			continue;
		const auto text = entity["UiText"];
		if (!text.isMap() || text["horizontalAlignment"])
			continue;
		text.remove("alignment");
		text.getOrAdd("horizontalAlignment").set("Center");
		text.getOrAdd("verticalAlignment").set("Middle");
	}
	return true;
}

auto hasLegacyUiText(const core::YamlNode& iEntity) -> bool {
	if (!iEntity.isMap())
		return false;
	const auto text = iEntity["UiText"];
	return text.isMap() && !text["horizontalAlignment"];
}

}// namespace owl::scene
