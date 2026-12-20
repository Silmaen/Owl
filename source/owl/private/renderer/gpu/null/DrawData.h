/**
 * @file DrawData.h
 * @author Silmaen
 * @date 05/09/2023
 * Copyright (c) 2023 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include "renderer/gpu/DrawData.h"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace owl::renderer::gpu::null {
/**
 * @brief
 *  Class representing what is required for a draw.
 */
class OWL_API DrawData final : public renderer::gpu::DrawData {
public:
	DrawData(const DrawData&) = default;

	DrawData(DrawData&&) = default;

	auto operator=(const DrawData&) -> DrawData& = default;

	auto operator=(DrawData&&) -> DrawData& = default;

	DrawData() = default;

	~DrawData() override;

	/**
	 * @brief
	 *  Initialize the draw data.
	 * @param[in] iLayout Layout of the vertex attributes.
	 * @param[in] iRenderer Name of the shader's related renderer.
	 * @param[in] iIndices List of vertex indices.
	 * @param[in] iShaderName The shader name.
	 * @param[in] iState Fixed-function state of every draw of this data (kept for `getPipelineState`).
	 */
	void init([[maybe_unused]] const BufferLayout& iLayout, [[maybe_unused]] const std::string& iRenderer,
			  [[maybe_unused]] std::vector<uint32_t>& iIndices, const std::string& iShaderName,
			  const PipelineState& iState) override {
		m_pipelineState = iState;
		m_shaderBaseName = iShaderName;
	}

	/**
	 * @brief
	 *  Bind this draw data.
	 */
	void bind() const override {}

	/**
	 * @brief
	 *  Unbind the draw data.
	 */
	void unbind() const override {}

	/**
	 * @brief
	 *  Push Vertices data  to the draw buffer.
	 * @param[in] iData The raw vertices data.
	 * @param[in] iSize The size of the raw data.
	 */
	void setVertexData([[maybe_unused]] const void* iData, [[maybe_unused]] uint32_t iSize) override {}

	/**
	 * @brief
	 *  Get the number of vertex to draw.
	 * @return Number of vertex to draw.
	 */
	[[nodiscard]] auto getIndexCount() const -> uint32_t override { return m_indexCount; }

	/**
	 * @brief
	 *  Replace the vertices and the indices of the draw (new buffers, the old ones released once unused).
	 * @param[in] iData The raw vertices data.
	 * @param[in] iSize The size of the raw data, in bytes.
	 * @param[in] iIndices Triangle indices into the vertices.
	 * @return True when the geometry was replaced.
	 */
	auto setGeometry([[maybe_unused]] const void* iData, [[maybe_unused]] uint32_t iSize,
					 const std::span<const uint32_t> iIndices) -> bool override {
		m_indexCount = static_cast<uint32_t>(iIndices.size());
		return true;
	}

	/**
	 * @brief
	 *  Define the shader for this object.
	 * @param[in] iShaderName The shader name.
	 * @param[in] iRenderer Name of the shader's related renderer.
	 */
	void setShader(const std::string& iShaderName, [[maybe_unused]] const std::string& iRenderer) override {
		m_shaderBaseName = iShaderName;
	}

private:
	/// Number of indices given by `setGeometry` (the Null backend draws nothing).
	uint32_t m_indexCount = 0;
};
}// namespace owl::renderer::gpu::null
