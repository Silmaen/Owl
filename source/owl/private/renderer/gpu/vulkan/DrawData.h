/**
 * @file DrawData.h
 * @author Silmaen
 * @date 07/01/2024
 * Copyright (c) 2024 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include "Buffer.h"
#include "Shader.h"
#include "renderer/gpu/DrawData.h"

#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <vector>

namespace owl::renderer::gpu::vulkan {
/**
 * @brief
 *  Class representing what is required for a draw.
 */
class OWL_API DrawData final : public owl::renderer::gpu::DrawData {
public:
	DrawData(const DrawData&) = delete;

	DrawData(DrawData&&) = delete;

	auto operator=(const DrawData&) -> DrawData& = delete;

	auto operator=(DrawData&&) -> DrawData& = delete;

	DrawData() = default;

	~DrawData() override;

	/**
	 * @brief
	 *  Initialize the draw data.
	 * @param[in] iLayout Layout of the vertex attributes.
	 * @param[in] iRenderer Name of the shader's related renderer.
	 * @param[in] iIndices List of vertex indices.
	 * @param[in] iShaderName The shader name.
	 * @param[in] iState Fixed-function state of every draw of this data.
	 */
	void init(const BufferLayout& iLayout, const std::string& iRenderer, std::vector<uint32_t>& iIndices,
			  const std::string& iShaderName, const PipelineState& iState) override;

	/**
	 * @brief
	 *  Initialise an instanced draw — creates two `VertexBuffer`s (one per-vertex,
	 *  one per-instance) and a pipeline with two `VkVertexInputBindingDescription`s
	 *  (binding 0 per-vertex, binding 1 per-instance).
	 * @param[in] iVertexLayout Per-vertex layout.
	 * @param[in] iInstanceLayout Per-instance layout.
	 * @param[in] iVertexCapacity Number of vertices the per-vertex VBO must hold.
	 * @param[in] iInstanceCapacity Number of instances the per-instance VBO must hold.
	 * @param[in] iRenderer Shader renderer name.
	 * @param[in] iIndices Index list.
	 * @param[in] iShaderName Shader file name.
	 * @param[in] iState Fixed-function state of every draw of this data.
	 */
	void initInstanced(const BufferLayout& iVertexLayout, const BufferLayout& iInstanceLayout, uint32_t iVertexCapacity,
					   uint32_t iInstanceCapacity, const std::string& iRenderer, std::vector<uint32_t>& iIndices,
					   const std::string& iShaderName, const PipelineState& iState) override;

	/**
	 * @brief
	 *  Bind this draw data.
	 */
	void bind() const override;

	/**
	 * @brief
	 *  Unbind the draw data.
	 */
	void unbind() const override;

	/**
	 * @brief
	 *  Push Vertices data  to the draw buffer.
	 * @param[in] iData The raw vertices data.
	 * @param[in] iSize The size of the raw data.
	 */
	void setVertexData(const void* iData, uint32_t iSize) override;

	/**
	 * @brief
	 *  Replace the vertices and the indices of the draw (new buffers, the old ones released once unused).
	 * @param[in] iData The raw vertices data.
	 * @param[in] iSize The size of the raw data, in bytes.
	 * @param[in] iIndices Triangle indices into the vertices.
	 * @return True when the geometry was replaced.
	 */
	auto setGeometry(const void* iData, uint32_t iSize, std::span<const uint32_t> iIndices) -> bool override;

	/**
	 * @brief
	 *  Push per-instance data to the per-instance VBO. No-op for
	 *  non-instanced draws.
	 * @param[in] iData Raw per-instance bytes.
	 * @param[in] iSize Size in bytes.
	 */
	void setInstanceData(const void* iData, uint32_t iSize) override;

	/**
	 * @brief
	 *  Get the number of vertex to draw.
	 * @return Number of vertex to draw.
	 */
	[[nodiscard]] auto getIndexCount() const -> uint32_t override;

	/**
	 * @brief
	 *  Define the shader for this object.
	 * @param[in] iShaderName The shader name.
	 * @param[in] iRenderer Name of the shader's related renderer.
	 */
	void setShader(const std::string& iShaderName, const std::string& iRenderer) override;

	/**
	 * @brief
	 *  Draw with another shader until reset; its pipelines are built on their first bind.
	 * @param[in] iShader The shader, null for the shader of `init`.
	 */
	void setShaderVariant(const shared<gpu::Shader>& iShader) override;

	/**
	 * @brief
	 *  Get the name.
	 * @return The name.
	 */
	[[nodiscard]] auto getName() const -> std::string { return std::format("{}_{}", m_renderer, m_shaderName); }

	/**
	 * @brief
	 *  Rebuild the pipeline of every live draw using a shader, after the shader was recompiled (hot reload).
	 *  Each pipeline keeps its fixed-function state, vertex input and descriptor set layout; the old one is
	 *  released once the frames recorded with it are done.
	 * @param[in] iShader The recompiled shader.
	 */
	static void rebuildPipelines(const Shader& iShader);

private:
	/**
	 * @brief
	 *  Build (or rebuild) the pipeline from the shader, the buffers' vertex input and the pipeline state.
	 * @param[in] iSetLayout Descriptor set layout to build with; null takes the active renderer block's.
	 */
	void buildPipeline(VkDescriptorSetLayout iSetLayout);

	/**
	 * @brief
	 *  Create a pipeline for the render pass of the bound framebuffer.
	 * @param[in] iSetLayout Descriptor set layout to build with; null takes the active renderer block's.
	 * @param[in] iShader The shader of the pipeline.
	 * @return The pipeline id, -1 on failure.
	 */
	[[nodiscard]] auto createPipeline(VkDescriptorSetLayout iSetLayout, Shader& iShader) const -> int32_t;

	/**
	 * @brief
	 *  The pipeline compatible with the bound framebuffer, created on its first use with that attachment layout.
	 * @return The pipeline id, -1 on failure.
	 */
	[[nodiscard]] auto getPipelineForCurrentFramebuffer() const -> int32_t;

	/**
	 * @brief
	 *  Replace a pipeline a worker could not create by one from the shader compiled again.
	 * @param[in] iId The refused pipeline.
	 * @return The new pipeline id, -1 when the shader cannot be recovered.
	 */
	auto replaceRefusedPipeline(int32_t iId) const -> int32_t;

	/// A pipeline built for another attachment layout (`Framebuffer::getPipelineFamily`) or another shader.
	struct PipelineVariant {
		/// Attachment layout of the render pass the pipeline is compatible with.
		uint64_t family = 0;
		/// Shader of the pipeline, null for `mp_shader`.
		const Shader* shader = nullptr;
		/// The pipeline id.
		int32_t pipelineId = -1;
	};

	/// index of the pipeline.
	mutable int32_t m_pipelineId = -1;
	/// Attachment layout `m_pipelineId` was built for.
	uint64_t m_pipelineFamily = 0;
	/// Pipelines of the other attachment layouts the draw was bound with.
	mutable std::vector<PipelineVariant> m_variants;
	/// Pointer to the shader/pipeline.
	shared<Shader> mp_shader;
	/// Shader drawn with instead of `mp_shader`, null for none.
	shared<Shader> mp_variant;
	/// Pointer to the vertex buffer.
	shared<VertexBuffer> mp_vertexBuffer;
	/// Pointer to the per-instance vertex buffer (`initInstanced` path only).
	shared<VertexBuffer> mp_instanceBuffer;
	/// Pointer to the index buffer.
	shared<IndexBuffer> mp_indexBuffer;
	/// Name of the shader
	std::string m_shaderName;
	/// Name of the renderer
	std::string m_renderer;
};
}// namespace owl::renderer::gpu::vulkan
