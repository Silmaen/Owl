/**
 * @file PluginRenderLayer.cpp
 * @author Silmaen
 * @date 23/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "PluginRenderLayer.h"

#include "renderer/Renderer.h"
#include "renderer/Renderer2D.h"

#include <algorithm>
#include <string>
#include <utility>

namespace owl::app::plugin {

void PluginLayerFamily::release() {
	const auto living = std::move(layers);
	layers.clear();
	for (auto* layer: living) layer->release();
	alive = false;
}

namespace {

// The instance of a layer: made by the plugin, or its user data when it makes none (or is unloaded).
auto createInstance(const PluginLayerFamily& iFamily, const std::string& iName) -> void* {
	if (iFamily.alive && iFamily.desc.create != nullptr)
		return iFamily.desc.create(iFamily.desc.userData, iName.c_str());
	return iFamily.desc.userData;
}

}// namespace

PluginRenderLayer::PluginRenderLayer(const shared<PluginLayerFamily>& iFamily, std::string iName)
	: mp_family{iFamily}, m_name{std::move(iName)}, mp_instance{createInstance(*mp_family, m_name)} {
	mp_family->layers.push_back(this);
}

PluginRenderLayer::~PluginRenderLayer() {
	std::erase(mp_family->layers, this);
	release();
}

void PluginRenderLayer::release() {
	if (mp_family->alive && mp_family->desc.destroy != nullptr && mp_instance != nullptr &&
		mp_instance != mp_family->desc.userData)
		mp_family->desc.destroy(mp_family->desc.userData, mp_instance);
	mp_instance = nullptr;
}

void PluginRenderLayer::onBeginFrame(renderer::Renderer& ioRenderer, const renderer::Camera& iCamera) {
	ioRenderer.get2D().beginScene(iCamera);
}

void PluginRenderLayer::onRender(renderer::Renderer& ioRenderer, scene::Scene& ioScene) {
	OWL_PROFILE_FUNCTION()

	if (!mp_family->alive || mp_instance == nullptr || mp_family->desc.render == nullptr)
		return;
	OwlDrawContext context{.renderer = &ioRenderer, .layerName = &m_name};
	// The C interface names the scene by an opaque type: the engine reads it back as the scene it is.
	mp_family->desc.render(mp_instance, &context, reinterpret_cast<OwlScene*>(&ioScene));
	++m_renderCount;
}

void PluginRenderLayer::onEndFrame(renderer::Renderer& ioRenderer) { ioRenderer.get2D().endScene(); }

void PluginRenderLayer::applyConfig(const std::string& iConfig) {
	if (mp_family->alive && mp_instance != nullptr && mp_family->desc.configure != nullptr)
		mp_family->desc.configure(mp_instance, iConfig.c_str());
}

}// namespace owl::app::plugin
