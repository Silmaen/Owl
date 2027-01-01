/**
 * @file PlanetReliefShare.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "PlanetReliefShare.h"

#include "renderer/PlanetTerrain.h"
#include "renderer/gpu/Texture.h"

#include <map>

namespace owl::renderer {

auto PlanetReliefShare::get() -> PlanetReliefShare& {
	static PlanetReliefShare s_share;
	return s_share;
}

auto PlanetReliefShare::find(const Key& iKey) const -> shared<gpu::Texture2D> {
	const auto* const entry = findEntry(iKey);
	return entry != nullptr ? entry->texture.lock() : nullptr;
}

auto PlanetReliefShare::isBaking(const Key& iKey) const -> bool {
	const auto* const entry = findEntry(iKey);
	return entry != nullptr && !entry->bake.expired();
}

auto PlanetReliefShare::startBake(const Key& iKey) -> shared<void> {
	shared<void> token = mkShared<char>();
	makeEntry(iKey).bake = token;
	return token;
}

void PlanetReliefShare::publish(const Key& iKey, const shared<gpu::Texture2D>& iTexture) {
	makeEntry(iKey).texture = iTexture;
}

auto PlanetReliefShare::findEntry(const Key& iKey) const -> const Entry* {
	const auto found = m_entries.find({iKey.device, iKey.surface.get(), iKey.side});
	return found != m_entries.end() && found->second.surface.lock() == iKey.surface ? &found->second : nullptr;
}

auto PlanetReliefShare::makeEntry(const Key& iKey) -> Entry& {
	std::erase_if(m_entries, [](const auto& iItem) -> bool {
		const auto& entry = iItem.second;
		return entry.surface.expired() || (entry.texture.expired() && entry.bake.expired());
	});
	auto& entry = m_entries[{iKey.device, iKey.surface.get(), iKey.side}];
	entry.surface = iKey.surface;
	return entry;
}

}// namespace owl::renderer
