/**
 * @file PipelineBuild.h
 * @author Silmaen
 * @date 31/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include "renderer/gpu/PipelineState.h"

#include <vulkan/vulkan.h>

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace owl::renderer::gpu::vulkan::internal {

/**
 * @brief
 *  Everything a graphics pipeline is made from, copied so that any thread can create it.
 */
struct PipelineRecipe {
	/// Name in the logs.
	std::string name;
	/// Shader stages; their modules belong to the build.
	std::vector<VkPipelineShaderStageCreateInfo> stages;
	/// Vertex buffer bindings.
	std::vector<VkVertexInputBindingDescription> bindings;
	/// Vertex attributes.
	std::vector<VkVertexInputAttributeDescription> attributes;
	/// Fixed-function state (the depth state is dynamic).
	gpu::PipelineState state;
	/// Samples of the render pass.
	VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
	/// Whether the first colour attachment has a format that blends.
	bool canBlend = true;
	/// Pipeline layout.
	VkPipelineLayout layout = nullptr;
	/// Render pass the pipeline is compatible with.
	VkRenderPass renderPass = nullptr;
};

/**
 * @brief
 *  Creation of one graphics pipeline, by the first thread that claims it: a worker, or the one that needs it now.
 */
class PipelineBuild final {
public:
	/**
	 * @brief
	 *  Constructor.
	 * @param[in] iRecipe What the pipeline is made from; its shader modules are destroyed by the build.
	 */
	explicit PipelineBuild(PipelineRecipe iRecipe);

	PipelineBuild(const PipelineBuild&) = delete;

	PipelineBuild(PipelineBuild&&) = delete;

	auto operator=(const PipelineBuild&) -> PipelineBuild& = delete;

	auto operator=(PipelineBuild&&) -> PipelineBuild& = delete;

	~PipelineBuild();

	/**
	 * @brief
	 *  Create the pipeline, unless another thread claimed it.
	 */
	void run();

	/**
	 * @brief
	 *  Create the pipeline, or wait for the thread that claimed it.
	 */
	void finish();

	/**
	 * @brief
	 *  Give the pipeline up when no thread claimed it yet, else wait for the one that did.
	 */
	void abandon();

	/**
	 * @brief
	 *  Whether the creation ended, well or not.
	 * @return True when `getPipeline` and `getResult` can be read.
	 */
	[[nodiscard]] auto isDone() const -> bool { return m_step.load(std::memory_order_acquire) == g_done; }

	/**
	 * @brief
	 *  Get the pipeline of a creation that ended.
	 * @return The pipeline, null after a failure.
	 */
	[[nodiscard]] auto getPipeline() const -> VkPipeline { return m_pipeline; }

	/**
	 * @brief
	 *  Get the result of a creation that ended.
	 * @return The result of the driver.
	 */
	[[nodiscard]] auto getResult() const -> VkResult { return m_result; }

	/**
	 * @brief
	 *  Get the render pass the pipeline is created with, which must live until the creation ends.
	 * @return The render pass.
	 */
	[[nodiscard]] auto getRenderPass() const -> VkRenderPass { return m_recipe.renderPass; }

private:
	/// Value of `m_step` before a thread claims the creation.
	static constexpr uint32_t g_waiting = 0;
	/// Value of `m_step` while a thread creates the pipeline.
	static constexpr uint32_t g_running = 1;
	/// Value of `m_step` once the creation ended.
	static constexpr uint32_t g_done = 2;

	/**
	 * @brief
	 *  Take the creation, once.
	 * @return True for the only caller that has to do it.
	 */
	auto claim() -> bool;

	/**
	 * @brief
	 *  Create the pipeline from the recipe.
	 */
	void create();

	/**
	 * @brief
	 *  Destroy the shader modules and tell the waiting thread.
	 */
	void end();

	/// What the pipeline is made from.
	PipelineRecipe m_recipe;
	/// The pipeline, null until created.
	VkPipeline m_pipeline = nullptr;
	/// Result of the driver.
	VkResult m_result = VK_NOT_READY;
	/// Progress of the creation.
	std::atomic<uint32_t> m_step{g_waiting};
};

}// namespace owl::renderer::gpu::vulkan::internal
