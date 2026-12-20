/**
 * @file Autosave.cpp
 * @author Silmaen
 * @date 20/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "scene/Autosave.h"

namespace owl::scene {

auto Autosaver::onUpdate(const AutosaveSettings& iSettings, const double iSeconds) -> bool {
	if (iSettings.intervalSeconds <= 0.f) {
		m_elapsed = 0.0;
		return false;
	}
	m_elapsed += iSeconds;
	if (m_elapsed < static_cast<double>(iSettings.intervalSeconds))
		return false;
	m_elapsed = 0.0;
	return true;
}

auto Autosaver::onFrame(const AutosaveSettings& iSettings, const double iSeconds, const void* iSceneKey) -> bool {
	if (iSceneKey != mp_scene) {
		mp_scene = iSceneKey;
		return onSceneChange(iSettings);
	}
	return onUpdate(iSettings, iSeconds);
}

auto Autosaver::onSceneChange(const AutosaveSettings& iSettings) -> bool {
	m_elapsed = 0.0;
	return iSettings.onSceneChange;
}

}// namespace owl::scene
