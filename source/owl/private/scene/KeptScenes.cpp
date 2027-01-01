/**
 * @file KeptScenes.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "scene/KeptScenes.h"

#include "app/EngineContext.h"
#include "network/GameSession.h"
#include "scene/LevelTransition.h"
#include "scene/Scene.h"
#include "scene/ScenePreload.h"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>

namespace owl::scene {

KeptScenes::KeptScenes() = default;

KeptScenes::~KeptScenes() = default;

auto KeptScenes::levelKey(const std::string& iLevel) -> std::string {
	constexpr std::string_view folder{"scenes/"};
	if (iLevel.empty())
		return {};
	const std::filesystem::path path{ScenePreload::levelKey(iLevel)};
	auto key = path.generic_string();
	// The level of a running scene is the file it was read from: it is brought back to its asset folder.
	if (std::error_code error; path.is_absolute() || exists(path, error)) {
		const auto file = weakly_canonical(absolute(path, error), error);
		for (const auto& root: LevelTransition::getSearchRoots()) {
			const auto inside = file.lexically_relative(weakly_canonical(absolute(root, error), error));
			if (inside.empty() || *inside.begin() == "..")
				continue;
			key = inside.generic_string();
			break;
		}
	}
	if (key.starts_with(folder))
		key.erase(0, folder.size());
	return key;
}

auto KeptScenes::isNetworked(const Scene& iScene) -> bool {
	auto* context = iScene.getEngineContext();
	return context != nullptr && context->hasNetworkSession() &&
		   context->getNetworkSession().getRole() != network::NetRole::Offline;
}

auto KeptScenes::keep(const shared<Scene>& iScene) -> bool {
	if (m_limit == 0)
		return false;
	auto key = levelKey(iScene->getLevelName());
	if (key.empty()) {
		OWL_CORE_WARN("KeptScenes: A scene read from no level cannot be kept, it ends.")
		return false;
	}
	if (iScene->status != Scene::Status::Playing) {
		OWL_CORE_WARN("KeptScenes: '{}' does not play, it cannot be kept.", key)
		return false;
	}
	if (isNetworked(*iScene)) {
		OWL_CORE_WARN("KeptScenes: '{}' plays in a network session, it cannot be kept.", key)
		return false;
	}
	std::ignore = drop(key);
	iScene->onSuspendRuntime();
	OWL_CORE_DEBUG("KeptScenes: '{}' kept in memory.", key)
	m_entries.push_back({.key = std::move(key), .scene = iScene});
	endOverLimit();
	return true;
}

auto KeptScenes::isKept(const std::string& iLevel) const -> bool {
	return !m_entries.empty() && std::ranges::contains(m_entries, levelKey(iLevel), &Entry::key);
}

auto KeptScenes::take(const std::string& iLevel) -> shared<Scene> {
	const auto found = std::ranges::find(m_entries, levelKey(iLevel), &Entry::key);
	if (found == m_entries.end())
		return nullptr;
	auto scene = std::move(found->scene);
	m_entries.erase(found);
	return scene;
}

auto KeptScenes::drop(const std::string& iLevel) -> bool {
	const auto scene = take(iLevel);
	if (scene == nullptr)
		return false;
	scene->onEndRuntime();
	return true;
}

void KeptScenes::clear() {
	// Taken out before it ends: its scripts may ask for the kept scenes.
	while (!m_entries.empty()) {
		const auto scene = std::move(m_entries.front().scene);
		m_entries.erase(m_entries.begin());
		scene->onEndRuntime();
	}
}

void KeptScenes::setLimit(const size_t iLimit) {
	m_limit = iLimit;
	endOverLimit();
}

void KeptScenes::onAssetFileChanged(const std::filesystem::path& iFile) const {
	for (const auto& entry: m_entries) std::ignore = entry.scene->onAssetFileChanged(iFile);
}

void KeptScenes::endOverLimit() {
	while (m_entries.size() > m_limit) {
		const auto oldest = std::move(m_entries.front());
		m_entries.erase(m_entries.begin());
		OWL_CORE_DEBUG("KeptScenes: '{}' ends, {} scene(s) kept at most.", oldest.key, m_limit)
		oldest.scene->onEndRuntime();
	}
}

}// namespace owl::scene
