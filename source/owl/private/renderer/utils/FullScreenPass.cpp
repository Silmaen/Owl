/**
 * @file FullScreenPass.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "FullScreenPass.h"

#include "renderer/gpu/DrawData.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace owl::renderer::utils {

auto createFullScreenDraw(const gpu::RenderDevice& iDevice, const std::string& iRenderer, const std::string& iShader,
						  const gpu::PipelineState& iState) -> shared<gpu::DrawData> {
	std::vector<uint32_t> indices{0, 1, 2, 2, 3, 0};
	auto draw = gpu::DrawData::create(iDevice);
	draw->init({{"i_Position", gpu::ShaderDataType::Float2}}, iRenderer, indices, iShader, iState);
	constexpr std::array<float, 8> corners{-1.f, -1.f, 1.f, -1.f, 1.f, 1.f, -1.f, 1.f};
	draw->setVertexData(corners.data(), static_cast<uint32_t>(corners.size() * sizeof(float)));
	return draw;
}

}// namespace owl::renderer::utils
