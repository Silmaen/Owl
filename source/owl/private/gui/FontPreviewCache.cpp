/**
 * @file FontPreviewCache.cpp
 * @author Silmaen
 * @date 26/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "gui/FontPreviewCache.h"

#include "app/Application.h"
#include "math/matrices.h"
#include "math/vectors.h"
#include "renderer/CameraOrtho.h"
#include "renderer/Renderer.h"
#include "renderer/Renderer2D.h"
#include "renderer/gpu/RenderDevice.h"

namespace owl::gui {

namespace {
constexpr const char* kSample = "Aa Bb 1!? \u00E9\u00E0\u00FC\u00C7\u0153\u20AC";

constexpr math::vec2ui kPreviewSize{256u, 64u};

auto makePreviewFramebuffer() -> shared<renderer::gpu::Framebuffer> {
	const renderer::gpu::FramebufferSpecification specs{
			.size = kPreviewSize,
			.attachments = {{.format = renderer::gpu::AttachmentSpecification::Format::Surface,
							 .tiling = renderer::gpu::AttachmentSpecification::Tiling::Optimal}},
			.samples = 1,
			.swapChainTarget = false,
			.debugName = "fontPreview"};
	return renderer::gpu::Framebuffer::create(app::Application::get().getRenderer().getDevice(), specs);
}

void renderPreviewInto(renderer::gpu::Framebuffer& ioFramebuffer, const shared<data::fonts::Font>& iFont) {
	ioFramebuffer.bind();
	app::Application::get().getRenderer().getDevice().setClearColor({0.f, 0.f, 0.f, 0.f});
	app::Application::get().getRenderer().getDevice().clear();
	const auto aspect = static_cast<float>(kPreviewSize.x()) / static_cast<float>(std::max(kPreviewSize.y(), 1u));
	const renderer::CameraOrtho camera{-aspect, aspect, -1.f, 1.f};
	app::Application::get().getRenderer().get2D().beginScene(camera);
	renderer::StringData drawData;
	drawData.layout = {.fontSize = 1.8f, .boxSize = {1.8f * aspect, 1.8f}, .fit = data::fonts::TextFit::Shrink};
	drawData.text = kSample;
	drawData.font = iFont;
	drawData.color = math::vec4{1.f, 1.f, 1.f, 1.f};
	app::Application::get().getRenderer().get2D().drawString(drawData);
	app::Application::get().getRenderer().get2D().endScene();
	ioFramebuffer.unbind();
}

}// namespace

auto FontPreviewCache::get() -> FontPreviewCache& {
	static FontPreviewCache s_instance;
	return s_instance;
}

auto FontPreviewCache::request(const shared<data::fonts::Font>& iFont) -> shared<renderer::gpu::Framebuffer> {
	if (iFont == nullptr)
		return nullptr;
	const std::string& key = iFont->getName();
	auto it = m_cache.find(key);
	if (it == m_cache.end()) {
		Entry entry;
		entry.fb = makePreviewFramebuffer();
		m_cache.try_emplace(key, std::move(entry));
		m_pending.push_back(iFont);
		return nullptr;
	}
	return it->second.ready ? it->second.fb : nullptr;
}

void FontPreviewCache::pumpPending() {
	if (m_pending.empty())
		return;
	for (const auto& font: m_pending) {
		auto it = m_cache.find(font->getName());
		if (it == m_cache.end() || !it->second.fb)
			continue;
		renderPreviewInto(*it->second.fb, font);
		it->second.ready = true;
	}
	m_pending.clear();
}

void FontPreviewCache::clear() {
	m_cache.clear();
	m_pending.clear();
}

}// namespace owl::gui
