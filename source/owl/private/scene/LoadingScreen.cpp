/**
 * @file LoadingScreen.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "scene/LoadingScreen.h"

#include "core/Log.h"
#include "data/assets/AssetSearchPaths.h"
#include "scene/Entity.h"
#include "scene/Scene.h"
#include "scene/SceneSerializer.h"
#include "scene/ScreenTransition.h"
#include "scene/ui/HudPass.h"

#include <filesystem>
#include <string>

namespace owl::scene {

LoadingScreen::LoadingScreen() = default;

LoadingScreen::~LoadingScreen() { stop(); }

auto LoadingScreen::load(const std::string& iPath) -> shared<Scene> {
	const auto kind = std::filesystem::path{iPath}.extension() == ".owlhud" ? DocumentKind::Hud : DocumentKind::Scene;
	const auto bytes = data::assets::readAssetBytes(iPath);
	if (!bytes) {
		OWL_CORE_ERROR("LoadingScreen: '{}' not found, the plain cover is drawn. Fix: check the path.", iPath)
		return nullptr;
	}
	const auto parsed = SceneSerializer::parseBuffer(*bytes, iPath, kind);
	auto screen = mkShared<Scene>();
	if (const auto loaded = SceneSerializer(screen, kind).applyParsed(parsed); !loaded) {
		OWL_CORE_ERROR("LoadingScreen: '{}' cannot be loaded, the plain cover is drawn.", iPath)
		return nullptr;
	}
	screen->setDrawsTransition(false);
	return screen;
}

void LoadingScreen::update(ScreenTransition& ioTransition, const core::Timestep& iTimeStep,
						   const math::vec2ui& iViewport) {
	if (ioTransition.getPhase() != ScreenTransition::Phase::Loading || ioTransition.getLoadingScreen().empty()) {
		stop();
		m_tried = false;
		ioTransition.setLoadingScreenActive(false);
		return;
	}
	if (!mp_scene && !m_tried) {
		m_tried = true;
		mp_scene = load(ioTransition.getLoadingScreen());
		if (mp_scene) {
			OWL_CORE_DEBUG("LoadingScreen: '{}' shown while the next scene loads.", ioTransition.getLoadingScreen())
			// The sounds and the mix belong to the scene to keep until it is suspended.
			mp_scene->setSilent(ioTransition.isKeepingScene());
			mp_scene->onViewportResize(iViewport);
			mp_scene->onStartRuntime();
		}
	}
	ioTransition.setLoadingScreenActive(mp_scene != nullptr);
	if (!mp_scene)
		return;
	mp_scene->onViewportResize(iViewport);
	mp_scene->onUpdateRuntime(iTimeStep);
	// A screen without camera (a HUD) is not drawn by its runtime frame: the HUD pass draws its canvases.
	if (!mp_scene->getPrimaryCamera())
		ui::HudPass::render(*mp_scene, iViewport, false);
}

void LoadingScreen::stop() {
	if (!mp_scene)
		return;
	mp_scene->onEndRuntime();
	mp_scene.reset();
}

}// namespace owl::scene
