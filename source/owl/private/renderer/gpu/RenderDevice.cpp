/**
 * @file RenderDevice.cpp
 * @author Silmaen
 * @date 09/12/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "renderer/gpu/RenderDevice.h"

#include <cstdint>

namespace owl::renderer::gpu {

namespace {
RenderAPI::Type g_processApi = RenderAPI::Type::Null;
}// namespace

auto getProcessApi() -> RenderAPI::Type { return g_processApi; }

void RenderDevice::init() {
	if (!m_renderAPI)
		return;
	m_renderAPI->init();
	if (m_renderAPI->getState() == RenderAPI::State::Ready)
		g_processApi = m_renderAPI->getApi();
}

RenderDevice::RenderDevice(const RenderAPI::Type iType)
	: m_renderAPI{RenderAPI::create(iType)},
	  mp_shaderLibrary{mkUniq<ShaderLibrary>(
			  [this](const std::filesystem::path& iFile) -> shared<Shader> { return Shader::create(*this, iFile); },
			  [this](const Shader::Specification& iSpec) -> shared<Shader> { return Shader::create(*this, iSpec); })} {}

RenderDevice::~RenderDevice() {
	// The shaders go before the back-end that compiled them.
	mp_shaderLibrary.reset();
}

auto RenderDevice::getState() const -> RenderAPI::State {
	if (m_renderAPI)
		return m_renderAPI->getState();
	return RenderAPI::State::Error;
}

}// namespace owl::renderer::gpu
