/**
 * @file PipelineBuild.cpp
 * @author Silmaen
 * @date 31/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "PipelineBuild.h"

#include "VulkanCore.h"
#include "renderer/ClipSpace.h"
#include "utils.h"

#include <iterator>
#include <utility>

namespace owl::renderer::gpu::vulkan::internal {

namespace {
constexpr auto toVkTopology(const gpu::PrimitiveTopology iTopology) -> VkPrimitiveTopology {
	switch (iTopology) {
		case gpu::PrimitiveTopology::Triangles:
			return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
		case gpu::PrimitiveTopology::Lines:
			return VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
	}
	return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
}

constexpr auto toVkCullMode(const gpu::CullMode iMode) -> VkCullModeFlags {
	switch (iMode) {
		case gpu::CullMode::None:
			return VK_CULL_MODE_NONE;
		case gpu::CullMode::Back:
			return VK_CULL_MODE_BACK_BIT;
		case gpu::CullMode::Front:
			return VK_CULL_MODE_FRONT_BIT;
	}
	return VK_CULL_MODE_NONE;
}
}// namespace

PipelineBuild::PipelineBuild(PipelineRecipe iRecipe) : m_recipe{std::move(iRecipe)} {}

PipelineBuild::~PipelineBuild() {
	if (claim())
		end();
}

auto PipelineBuild::claim() -> bool {
	uint32_t expected = g_waiting;
	return m_step.compare_exchange_strong(expected, g_running, std::memory_order_acq_rel);
}

void PipelineBuild::run() {
	if (!claim())
		return;
	create();
	end();
}

void PipelineBuild::finish() {
	run();
	m_step.wait(g_running, std::memory_order_acquire);
}

void PipelineBuild::abandon() {
	if (claim())
		end();
	m_step.wait(g_running, std::memory_order_acquire);
}

void PipelineBuild::end() {
	auto* const device = VulkanCore::get().getLogicalDevice();
	for (const auto& stage: m_recipe.stages) vkDestroyShaderModule(device, stage.module, nullptr);
	m_recipe.stages.clear();
	m_step.store(g_done, std::memory_order_release);
	m_step.notify_all();
}

void PipelineBuild::create() {
	const auto& core = VulkanCore::get();
	const VkPipelineVertexInputStateCreateInfo vertexInput{
			.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
			.pNext = nullptr,
			.flags = {},
			.vertexBindingDescriptionCount = static_cast<uint32_t>(m_recipe.bindings.size()),
			.pVertexBindingDescriptions = m_recipe.bindings.empty() ? nullptr : m_recipe.bindings.data(),
			.vertexAttributeDescriptionCount = static_cast<uint32_t>(m_recipe.attributes.size()),
			.pVertexAttributeDescriptions = m_recipe.attributes.empty() ? nullptr : m_recipe.attributes.data()};
	const VkPipelineInputAssemblyStateCreateInfo inputAssembly{
			.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
			.pNext = nullptr,
			.flags = {},
			.topology = toVkTopology(m_recipe.state.topology),
			.primitiveRestartEnable = VK_FALSE};
	constexpr VkPipelineViewportStateCreateInfo viewportState{
			.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
			.pNext = nullptr,
			.flags = {},
			.viewportCount = 1,
			.pViewports = nullptr,
			.scissorCount = 1,
			.pScissors = nullptr};
	const VkCullModeFlags cullMode = toVkCullMode(m_recipe.state.cullMode);
	const VkPipelineRasterizationStateCreateInfo rasterizer{
			.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
			.pNext = nullptr,
			.flags = {},
			.depthClampEnable = VK_FALSE,
			.rasterizerDiscardEnable = VK_FALSE,
			.polygonMode = VK_POLYGON_MODE_FILL,
			.cullMode = cullMode,
			.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE,
			.depthBiasEnable = VK_FALSE,
			.depthBiasConstantFactor = 0.0f,
			.depthBiasClamp = 0.0,
			.depthBiasSlopeFactor = 0.0f,
			.lineWidth = 2.0f};
	const VkPipelineMultisampleStateCreateInfo multisampling{
			.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
			.pNext = nullptr,
			.flags = {},
			.rasterizationSamples = m_recipe.samples,
			.sampleShadingEnable = VK_FALSE,
			.minSampleShading = 0.0f,
			.pSampleMask = nullptr,
			.alphaToCoverageEnable = VK_FALSE,
			.alphaToOneEnable = VK_FALSE};
	const bool additive = m_recipe.state.blendMode == gpu::BlendMode::Additive;
	const bool premultiplied = m_recipe.state.blendMode == gpu::BlendMode::Premultiplied;
	const VkColorComponentFlags colorMask =
			m_recipe.state.colorWrite ? VkColorComponentFlags{VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
															  VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT}
									  : VkColorComponentFlags{0};
	std::vector<VkPipelineColorBlendAttachmentState> att = {
			{.blendEnable =
					 m_recipe.state.blendMode != gpu::BlendMode::Opaque && m_recipe.canBlend ? VK_TRUE : VK_FALSE,
			 .srcColorBlendFactor = premultiplied ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_SRC_ALPHA,
			 .dstColorBlendFactor = additive ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
			 .colorBlendOp = VK_BLEND_OP_ADD,
			 .srcAlphaBlendFactor = additive ? VK_BLEND_FACTOR_ZERO : VK_BLEND_FACTOR_ONE,
			 .dstAlphaBlendFactor = premultiplied ? VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA : VK_BLEND_FACTOR_ONE,
			 .alphaBlendOp = VK_BLEND_OP_ADD,
			 .colorWriteMask = colorMask},
			{.blendEnable = VK_FALSE,
			 .srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA,
			 .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
			 .colorBlendOp = VK_BLEND_OP_ADD,
			 .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
			 .dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO,
			 .alphaBlendOp = VK_BLEND_OP_ADD,
			 .colorWriteMask = colorMask}};
	const VkPipelineColorBlendStateCreateInfo colorBlending{
			.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
			.pNext = nullptr,
			.flags = {},
			.logicOpEnable = VK_FALSE,
			.logicOp = VK_LOGIC_OP_COPY,
			.attachmentCount = static_cast<uint32_t>(att.size()),
			.pAttachments = att.data(),
			.blendConstants = {0.f, 0.f, 0.f, 0.f}};
	constexpr VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR,
												VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE,
												VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE};
	const VkPipelineDynamicStateCreateInfo dynamicState{.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
														.pNext = nullptr,
														.flags = {},
														.dynamicStateCount =
																static_cast<uint32_t>(std::size(dynamicStates)),
														.pDynamicStates = dynamicStates};
	constexpr VkPipelineDepthStencilStateCreateInfo depthStencil{
			.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
			.pNext = nullptr,
			.flags = {},
			.depthTestEnable = VK_TRUE,
			.depthWriteEnable = VK_TRUE,
			.depthCompareOp = VK_COMPARE_OP_GREATER,
			.depthBoundsTestEnable = VK_FALSE,
			.stencilTestEnable = VK_FALSE,
			.front = {.failOp = VK_STENCIL_OP_KEEP,
					  .passOp = VK_STENCIL_OP_KEEP,
					  .depthFailOp = VK_STENCIL_OP_KEEP,
					  .compareOp = VK_COMPARE_OP_ALWAYS,
					  .compareMask = 0,
					  .writeMask = 0,
					  .reference = 0},
			.back = {.failOp = VK_STENCIL_OP_KEEP,
					 .passOp = VK_STENCIL_OP_KEEP,
					 .depthFailOp = VK_STENCIL_OP_KEEP,
					 .compareOp = VK_COMPARE_OP_ALWAYS,
					 .compareMask = 0,
					 .writeMask = 0,
					 .reference = 0},
			.minDepthBounds = 0.0f,
			.maxDepthBounds = 1.0f};
	const VkGraphicsPipelineCreateInfo pipelineInfo{.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
													.pNext = nullptr,
													.flags = {},
													.stageCount = static_cast<uint32_t>(m_recipe.stages.size()),
													.pStages = m_recipe.stages.data(),
													.pVertexInputState = &vertexInput,
													.pInputAssemblyState = &inputAssembly,
													.pTessellationState = nullptr,
													.pViewportState = &viewportState,
													.pRasterizationState = &rasterizer,
													.pMultisampleState = &multisampling,
													.pDepthStencilState = &depthStencil,
													.pColorBlendState = &colorBlending,
													.pDynamicState = &dynamicState,
													.layout = m_recipe.layout,
													.renderPass = m_recipe.renderPass,
													.subpass = 0,
													.basePipelineHandle = VK_NULL_HANDLE,
													.basePipelineIndex = 0};

	m_result = vkCreateGraphicsPipelines(core.getLogicalDevice(), core.getPipelineCache(), 1, &pipelineInfo, nullptr,
										 &m_pipeline);
	if (m_result != VK_SUCCESS) {
		m_pipeline = nullptr;
		OWL_CORE_ERROR("Vulkan: Cannot create the graphics pipeline '{}' ({}).", m_recipe.name, resultString(m_result))
	}
}

}// namespace owl::renderer::gpu::vulkan::internal
