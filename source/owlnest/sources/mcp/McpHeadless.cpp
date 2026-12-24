/**
 * @file McpHeadless.cpp
 * @author Silmaen
 * @date 24/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "McpHeadless.h"

#include "core/Log.h"

#include <core/YamlNode.h>

#include <chrono>
#include <exception>
#include <format>
#include <thread>
#include <utility>

namespace owl::nest::mcp {

namespace {

// Wait of an idle frame: the server answers within it, the processor stays free.
constexpr auto g_idleWait = std::chrono::milliseconds{5};

auto serverOptions(const std::filesystem::path& iTokenFile) -> McpServerOptions {
	McpServerOptions options;
	options.tokenFile = iTokenFile;
	return options;
}

}// namespace

auto findStartScene(const std::filesystem::path& iProject) -> std::filesystem::path {
	try {
		const auto document = core::YamlDocument::fromFile(iProject / "owl_project.yml");
		if (const auto first = document->getRoot()["OwlProject"]["firstScene"]; first)
			if (const auto scene = first.as<std::string>(std::string{}); !scene.empty())
				return iProject / scene;
	} catch (const std::exception& iEx) {
		OWL_WARN("Mcp: Cannot read '{}/owl_project.yml' ({}).", iProject.string(), iEx.what())
	}
	return {};
}

McpHeadlessLayer::McpHeadlessLayer(McpHeadlessOptions iOptions)
	: Layer("McpHeadless"), m_options{std::move(iOptions)}, m_server{m_session, serverOptions(m_options.tokenFile)} {}

McpHeadlessLayer::~McpHeadlessLayer() = default;

void McpHeadlessLayer::onAttach() {
	auto scene = m_options.scene.empty() ? findStartScene(m_options.project) : m_options.scene;
	if (scene.is_relative() && !m_options.scene.empty())
		scene = m_options.project / scene;
	if (scene.empty()) {
		m_error = std::format("{} names no first scene, give --scene", m_options.project.string());
		return;
	}
	if (const auto loaded = m_session.loadScene(scene); !loaded) {
		m_error = loaded.error().message;
		return;
	}
	m_server.applySettings(true, m_options.port);
	if (!m_server.isRunning()) {
		m_error = std::format("cannot listen on 127.0.0.1:{}", m_options.port);
		return;
	}
	OWL_INFO("Mcp: {} served on {}, token in '{}'.", m_session.getSessionScenePath().string(), m_server.getEndpoint(),
			 m_server.getTokenFile().string())
}

void McpHeadlessLayer::onDetach() { m_server.stop(); }

void McpHeadlessLayer::onUpdate(const core::Timestep& /*iTimeStep*/) {
	if (m_server.onUpdate(false) == 0)
		std::this_thread::sleep_for(g_idleWait);
}

}// namespace owl::nest::mcp
