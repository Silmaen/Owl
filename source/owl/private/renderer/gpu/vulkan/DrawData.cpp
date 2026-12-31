/**
 * @file DrawData.cpp
 * @author Silmaen
 * @date 07/01/2024
 * Copyright (c) 2024 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "DrawData.h"

#include "internal/VulkanHandler.h"
#include "renderer/Renderer.h"

#include <format>
#include <unordered_set>

#include <algorithm>

namespace owl::renderer::gpu::vulkan {

namespace {
// Every initialised Vulkan draw, so that a shader reload rebuilds the pipelines built from it.
auto liveDrawData() -> std::unordered_set<DrawData*>& {
	static std::unordered_set<DrawData*> s_live;
	return s_live;
}
}// namespace

DrawData::~DrawData() { liveDrawData().erase(this); }

void DrawData::init(const BufferLayout& iLayout, const std::string& iRenderer, std::vector<uint32_t>& iIndices,
					const std::string& iShaderName, const PipelineState& iState) {
	m_pipelineState = iState;
	m_shaderName = iShaderName;
	m_renderer = iRenderer;
	setShader(iShaderName, iRenderer);
	if (iLayout.getStride() != 0) {
		mp_vertexBuffer = mkShared<VertexBuffer>(iLayout.getStride() * iIndices.size());
		mp_vertexBuffer->setLayout(iLayout);
		mp_indexBuffer = mkShared<IndexBuffer>(iIndices.data(), iIndices.size());
	}
	buildPipeline(nullptr);
}

void DrawData::initInstanced(const BufferLayout& iVertexLayout, const BufferLayout& iInstanceLayout,
							 const uint32_t iVertexCapacity, const uint32_t iInstanceCapacity,
							 const std::string& iRenderer, std::vector<uint32_t>& iIndices,
							 const std::string& iShaderName, const PipelineState& iState) {
	m_pipelineState = iState;
	if (iVertexLayout.getStride() == 0 || iInstanceLayout.getStride() == 0)
		return;
	m_shaderName = iShaderName;
	m_renderer = iRenderer;
	setShader(iShaderName, iRenderer);

	mp_vertexBuffer = mkShared<VertexBuffer>(iVertexLayout.getStride() * iVertexCapacity);
	mp_vertexBuffer->setLayout(iVertexLayout);
	mp_instanceBuffer = mkShared<VertexBuffer>(iInstanceLayout.getStride() * iInstanceCapacity);
	mp_instanceBuffer->setLayout(iInstanceLayout);
	mp_indexBuffer = mkShared<IndexBuffer>(iIndices.data(), iIndices.size());
	buildPipeline(nullptr);
}

void DrawData::buildPipeline(VkDescriptorSetLayout iSetLayout) {
	auto& vkh = internal::VulkanHandler::get();
	if (m_pipelineId >= 0)
		vkh.popPipeline(m_pipelineId);
	for (const auto& variant: m_variants) vkh.popPipeline(variant.pipelineId);
	m_variants.clear();
	m_pipelineId = mp_shader ? createPipeline(iSetLayout, *mp_shader) : -1;
	if (m_pipelineId < 0)
		return;
	m_pipelineFamily = vkh.getCurrentFramebuffer()->getPipelineFamily();
	liveDrawData().insert(this);
}

// NOLINTNEXTLINE(misc-no-recursion): one retry at most, after the rejected SPIR-V is compiled again.
auto DrawData::createPipeline(VkDescriptorSetLayout iSetLayout, Shader& iShader) const -> int32_t {
	auto& vkh = internal::VulkanHandler::get();
	std::vector<VkPipelineShaderStageCreateInfo> shaderStages = iShader.getStagesInfo();
	if (shaderStages.empty())
		return -1;

	std::vector<VkVertexInputBindingDescription> bindings;
	std::vector<VkVertexInputAttributeDescription> attributes;
	if (mp_vertexBuffer && mp_instanceBuffer) {
		bindings = {mp_vertexBuffer->getBindingDescription(/*iBinding=*/0, /*iPerInstance=*/false),
					mp_instanceBuffer->getBindingDescription(/*iBinding=*/1, /*iPerInstance=*/true)};
		attributes = mp_vertexBuffer->getAttributeDescriptions(/*iBinding=*/0, /*iStartLocation=*/0);
		const auto instanceAttribs = mp_instanceBuffer->getAttributeDescriptions(
				/*iBinding=*/1, /*iStartLocation=*/static_cast<uint32_t>(attributes.size()));
		attributes.insert(attributes.end(), instanceAttribs.begin(), instanceAttribs.end());
	} else if (mp_vertexBuffer) {
		bindings = {mp_vertexBuffer->getBindingDescription()};
		attributes = mp_vertexBuffer->getAttributeDescriptions();
	}
	const VkPipelineVertexInputStateCreateInfo vertexInputInfo{
			.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
			.pNext = nullptr,
			.flags = {},
			.vertexBindingDescriptionCount = static_cast<uint32_t>(bindings.size()),
			.pVertexBindingDescriptions = bindings.empty() ? nullptr : bindings.data(),
			.vertexAttributeDescriptionCount = static_cast<uint32_t>(attributes.size()),
			.pVertexAttributeDescriptions = attributes.empty() ? nullptr : attributes.data(),
	};
	// The generation keeps a reloaded shader out of the deduplication of the pipelines built from its old binaries.
	const auto pipelineName = iShader.getGeneration() == 0
									  ? iShader.getName()
									  : std::format("{}@{}", iShader.getName(), iShader.getGeneration());
	const int32_t pipelineId =
			vkh.pushPipeline(pipelineName, shaderStages, vertexInputInfo, m_pipelineState, iSetLayout);
	const auto& vkc = internal::VulkanCore::get();
	for (const auto& stage: shaderStages) vkDestroyShaderModule(vkc.getLogicalDevice(), stage.module, nullptr);
	if (pipelineId < 0) {
		// Stored SPIR-V the driver refuses at pipeline creation: compile it again once, and retry.
		if (vkh.getState() == internal::VulkanHandler::State::ErrorCreatingPipeline &&
			iShader.recoverRejectedSpirv("vkCreateGraphicsPipelines failed")) {
			vkh.setState(internal::VulkanHandler::State::Running);
			return createPipeline(iSetLayout, iShader);
		}
		OWL_CORE_ERROR("Vulkan: Cannot register the pipeline of shader '{}'.", iShader.getName())
		return -1;
	}
	return pipelineId;
}

auto DrawData::getPipelineForCurrentFramebuffer() const -> int32_t {
	auto& vkh = internal::VulkanHandler::get();
	const uint64_t family = vkh.getCurrentFramebuffer()->getPipelineFamily();
	const Shader* shader = mp_variant.get();
	if (family == m_pipelineFamily && shader == nullptr)
		return m_pipelineId;
	for (const auto& variant: m_variants) {
		if (variant.family == family && variant.shader == shader)
			return variant.pipelineId;
	}
	const int32_t pipelineId =
			createPipeline(vkh.getPipeline(m_pipelineId).setLayout, mp_variant ? *mp_variant : *mp_shader);
	if (pipelineId >= 0)
		m_variants.push_back({.family = family, .shader = shader, .pipelineId = pipelineId});
	return pipelineId;
}

auto DrawData::replaceRefusedPipeline(const int32_t iId) const -> int32_t {
	auto& vkh = internal::VulkanHandler::get();
	auto& shader = mp_variant ? *mp_variant : *mp_shader;
	auto* const setLayout = vkh.getPipeline(iId).setLayout;
	int32_t replaced = -1;
	if (shader.recoverRejectedSpirv("vkCreateGraphicsPipelines failed on a worker"))
		replaced = createPipeline(setLayout, shader);
	for (auto& variant: m_variants)
		if (variant.pipelineId == iId)
			variant.pipelineId = replaced;
	if (m_pipelineId == iId)
		m_pipelineId = replaced;
	vkh.popPipeline(iId);
	return replaced;
}

void DrawData::rebuildPipelines(const Shader& iShader) {
	auto& vkh = internal::VulkanHandler::get();
	for (auto* draw: liveDrawData()) {
		if (draw->m_pipelineId < 0)
			continue;
		if (draw->mp_shader.get() == &iShader) {
			draw->buildPipeline(vkh.getPipeline(draw->m_pipelineId).setLayout);
			continue;
		}
		std::erase_if(draw->m_variants, [&vkh, &iShader](const PipelineVariant& iVariant) -> bool {
			if (iVariant.shader != &iShader)
				return false;
			vkh.popPipeline(iVariant.pipelineId);
			return true;
		});
	}
}

void DrawData::setShader(const std::string& iShaderName, const std::string& iRenderer) {
	m_shaderBaseName = iShaderName;
	auto& shLib = mp_device->getShaderLibrary();
	const auto baseName = Shader::composeName({.name = iShaderName, .renderer = iRenderer});
	if (!shLib.exists(baseName))
		shLib.load(baseName);
	mp_shader = static_pointer_cast<Shader>(shLib.get(baseName));
}

void DrawData::bind() const {
	auto& vkh = internal::VulkanHandler::get();
	vkh.unbindPipeline();
	if (m_pipelineId < 0)
		return;
	int32_t pipelineId = getPipelineForCurrentFramebuffer();
	if (vkh.isPipelineRefused(pipelineId))
		pipelineId = replaceRefusedPipeline(pipelineId);
	if (pipelineId < 0)
		return;
	vkh.bindPipeline(pipelineId, m_pipelineState);
	if (mp_vertexBuffer)
		mp_vertexBuffer->bind();
	if (mp_instanceBuffer)
		mp_instanceBuffer->bindAtBinding(1);
	if (mp_indexBuffer)
		mp_indexBuffer->bind();
}

void DrawData::unbind() const {}

void DrawData::setVertexData(const void* iData, const uint32_t iSize) {
	if (m_pipelineId < 0)
		return;
	if (mp_vertexBuffer)
		mp_vertexBuffer->setData(iData, iSize);
}

auto DrawData::setGeometry(const void* iData, const uint32_t iSize, const std::span<const uint32_t> iIndices) -> bool {
	if (m_pipelineId < 0 || !mp_vertexBuffer || mp_instanceBuffer) {
		OWL_CORE_WARN("Vulkan: Geometry update of a draw without a plain vertex buffer.")
		return false;
	}
	const auto& layout = mp_vertexBuffer->getLayout();
	const auto bytes = std::max<uint32_t>(iSize, static_cast<uint32_t>(layout.getStride() * iIndices.size()));
	auto vertexBuffer = mkShared<VertexBuffer>(bytes);
	vertexBuffer->setLayout(layout);
	vertexBuffer->setData(iData, iSize);
	auto indexBuffer = mkShared<IndexBuffer>(iIndices.data(), static_cast<uint32_t>(iIndices.size()));
	// The buffers the frames in flight read are released through VulkanHandler::deferRelease by their destructors.
	mp_vertexBuffer = std::move(vertexBuffer);
	mp_indexBuffer = std::move(indexBuffer);
	return true;
}

void DrawData::setInstanceData(const void* iData, const uint32_t iSize) {
	if (m_pipelineId < 0)
		return;
	if (mp_instanceBuffer)
		mp_instanceBuffer->setData(iData, iSize);
}

auto DrawData::getIndexCount() const -> uint32_t {
	if (m_pipelineId < 0)
		return 0;
	if (mp_indexBuffer)
		return mp_indexBuffer->getCount();
	return 0;
}

void DrawData::setShaderVariant(const shared<gpu::Shader>& iShader) {
	mp_variant = static_pointer_cast<Shader>(iShader);
}

}// namespace owl::renderer::gpu::vulkan
