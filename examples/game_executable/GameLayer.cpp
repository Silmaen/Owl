/**
 * @file GameLayer.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "GameLayer.h"

#include <renderer/RenderStack.h>
#include <scene/SceneSerializer.h>

#include <filesystem>
#include <utility>

namespace example {

namespace {

// The file of an asset in the asset folders of the application (development, without a pack), empty when none has it.
auto findInAssetDirectories(const std::string& iName) -> std::filesystem::path {
	for (const auto& [title, path]: owl::app::Application::get().getAssetDirectories())
		if (const auto candidate = path / iName; std::filesystem::exists(candidate))
			return candidate;
	return {};
}

}// namespace

GameLayer::GameLayer(std::string iFirstScene, const uint32_t iMaxFrames)
	: Layer("GameLayer"), m_firstScene{std::move(iFirstScene)}, m_maxFrames{iMaxFrames} {}

void GameLayer::onAttach() {
	auto& app = owl::app::Application::get();
	auto scene = owl::mkShared<owl::scene::Scene>();
	const owl::scene::SceneSerializer serializer(scene);
	bool loaded = false;
	if (const auto data = app.loadFromPack(m_firstScene); data)
		loaded = serializer.deserializeFromBuffer(*data, m_firstScene).has_value();
	else if (const auto file = findInAssetDirectories(m_firstScene); !file.empty())
		loaded = serializer.deserialize(file).has_value();
	if (!loaded) {
		OWL_ERROR("Game: Cannot load the scene '{}'.", m_firstScene)
		app.setExitCode(1);
		app.close();
		return;
	}
	m_scene = std::move(scene);
	app.getRenderer().setRenderStack(owl::renderer::RenderStack::buildFromConfig(
			owl::renderer::RendererStackConfig::makeDefault(), m_scene->getEnabledRenderers()));
}

void GameLayer::onUpdate(const owl::core::Timestep& iTimeStep) {
	auto& app = owl::app::Application::get();
	if (m_scene == nullptr)
		return;
	app.getRenderer().getDevice().clear();
	m_scene->onViewportResize(app.getWindow().getSize());
	if (m_scene->status == owl::scene::Scene::Status::Editing) {
		m_scene->onStartRuntime();
		return;
	}
	m_scene->onUpdateRuntime(iTimeStep);
	++m_frames;
	const bool timedOut = !m_scene->quitRequested && m_maxFrames > 0 && m_frames >= m_maxFrames;
	if (timedOut)
		OWL_ERROR("Game: The scene did not quit within {} frames.", m_maxFrames)
	if (m_scene->quitRequested || timedOut) {
		m_scene->onEndRuntime();
		app.setExitCode(timedOut ? 1 : 0);
		app.close();
	}
}

}// namespace example
