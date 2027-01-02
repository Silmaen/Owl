/**
 * @file Framebuffer.cpp
 * @author Silmaen
 * @date 21/12/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "Framebuffer.h"
#include "core/external/opengl46.h"
#include "renderer/gpu/Texture.h"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <utility>

namespace owl::renderer::gpu::opengl {

namespace {
constexpr uint32_t g_maxFramebufferSize = 8192;

}// namespace

namespace utils {

namespace {
auto textureTarget(const bool iMultisampled) -> GLenum {
	return iMultisampled ? GL_TEXTURE_2D_MULTISAMPLE : GL_TEXTURE_2D;
}

void createTextures(const bool iMultisampled, uint32_t* oId, const uint32_t iCount) {
	glCreateTextures(textureTarget(iMultisampled), static_cast<GLsizei>(iCount), oId);
}

void bindTexture(const bool iMultisampled, const uint32_t iId) { glBindTexture(textureTarget(iMultisampled), iId); }

void attachColorTexture(const uint32_t iId, const int iSamples, const GLenum iInternalFormat, const GLenum iFormat,
						const uint32_t iWidth, const uint32_t iHeight, const int iIndex) {
	const bool multisampled = iSamples > 1;
	if (multisampled) {
		glTexImage2DMultisample(GL_TEXTURE_2D_MULTISAMPLE, iSamples, iInternalFormat, static_cast<GLsizei>(iWidth),
								static_cast<GLsizei>(iHeight), GL_FALSE);
	} else {
		glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(iInternalFormat), static_cast<GLsizei>(iWidth),
					 static_cast<GLsizei>(iHeight), 0, iFormat, GL_UNSIGNED_BYTE, nullptr);
		// An integer texture with a linear filter is incomplete: nothing could sample it.
		const GLint filter = iFormat == GL_RED_INTEGER ? GL_NEAREST : GL_LINEAR;
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	}
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0 + iIndex, textureTarget(multisampled), iId, 0);
}

void attachDepthTexture(const uint32_t iId, const int iSamples, const GLenum iFormat, const GLenum iAttachmentType,
						const uint32_t iWidth, const uint32_t iHeight) {
	const bool multisampled = iSamples > 1;
	if (multisampled) {
		glTexImage2DMultisample(GL_TEXTURE_2D_MULTISAMPLE, iSamples, iFormat, static_cast<GLsizei>(iWidth),
								static_cast<GLsizei>(iHeight), GL_FALSE);
	} else {
		glTexStorage2D(GL_TEXTURE_2D, 1, iFormat, static_cast<GLsizei>(iWidth), static_cast<GLsizei>(iHeight));
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	}
	glFramebufferTexture2D(GL_FRAMEBUFFER, iAttachmentType, textureTarget(multisampled), iId, 0);
}

auto isDepthFormat(const AttachmentSpecification::Format iFormat) -> bool {
	switch (iFormat) {
		case AttachmentSpecification::Format::Depth32F:
			return true;
		case AttachmentSpecification::Format::None:
		case AttachmentSpecification::Format::Rgba8:
		case AttachmentSpecification::Format::RedInteger:
		case AttachmentSpecification::Format::Surface:
		case AttachmentSpecification::Format::Rgba16F:
		case AttachmentSpecification::Format::RedFloat:
			return false;
	}
	return false;
}

auto fbTextureFormatToGl(const AttachmentSpecification::Format iFormat) -> GLenum {
	switch (iFormat) {
		case AttachmentSpecification::Format::Rgba8:
		case AttachmentSpecification::Format::Surface:
			return GL_RGBA8;
		case AttachmentSpecification::Format::Rgba16F:
			return GL_RGBA16F;
		case AttachmentSpecification::Format::RedFloat:
			return GL_R32F;
		case AttachmentSpecification::Format::RedInteger:
			return GL_RED_INTEGER;
		case AttachmentSpecification::Format::None:
		case AttachmentSpecification::Format::Depth32F:
			break;
	}
	OWL_CORE_ASSERT(false, "Bad Texture format")
	return 0;
}
}// namespace

}// namespace utils

Framebuffer::Framebuffer(FramebufferSpecification iSpec) : m_specs{std::move(iSpec)} {
	for (auto spec: m_specs.attachments) {
		if (!utils::isDepthFormat(spec.format))
			m_colorAttachmentSpecifications.emplace_back(spec);
		else
			m_depthAttachmentSpecification = spec;
	}
	if (m_specs.samples > 1) {
		GLint colorSamples = 1;
		GLint integerSamples = 1;
		GLint depthSamples = 1;
		glGetIntegerv(GL_MAX_COLOR_TEXTURE_SAMPLES, &colorSamples);
		glGetIntegerv(GL_MAX_INTEGER_SAMPLES, &integerSamples);
		glGetIntegerv(GL_MAX_DEPTH_TEXTURE_SAMPLES, &depthSamples);
		const auto most = static_cast<uint32_t>(std::max(1, std::min({colorSamples, integerSamples, depthSamples})));
		m_specs.samples = std::bit_floor(std::min(m_specs.samples, most));
	}

	invalidate();
}

Framebuffer::~Framebuffer() {
	for (auto& read: m_pixelReads) {
		if (read.fence != nullptr)
			glDeleteSync(static_cast<GLsync>(read.fence));
		if (read.buffer != 0)
			glDeleteBuffers(1, &read.buffer);
	}
	releaseObjects();
}

void Framebuffer::releaseObjects() {
	if (m_rendererId > 0)
		glDeleteFramebuffers(1, &m_rendererId);
	glDeleteTextures(static_cast<GLsizei>(m_colorAttachments.size()), m_colorAttachments.data());
	glDeleteTextures(1, &m_depthAttachment);
	if (m_resolveId > 0)
		glDeleteFramebuffers(1, &m_resolveId);
	if (m_resolveTexture > 0)
		glDeleteTextures(1, &m_resolveTexture);
	m_rendererId = 0;
	m_colorAttachments.clear();
	m_depthAttachment = 0;
	m_resolveId = 0;
	m_resolveTexture = 0;
}

void Framebuffer::createResolveTarget() {
	if (m_specs.samples <= 1 || m_colorAttachmentSpecifications.empty())
		return;
	const GLenum format = m_colorAttachmentSpecifications.front().format == AttachmentSpecification::Format::Rgba16F
								  ? GL_RGBA16F
								  : GL_RGBA8;
	glCreateTextures(GL_TEXTURE_2D, 1, &m_resolveTexture);
	glTextureStorage2D(m_resolveTexture, 1, format, static_cast<GLsizei>(m_specs.size.x()),
					   static_cast<GLsizei>(m_specs.size.y()));
	glTextureParameteri(m_resolveTexture, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTextureParameteri(m_resolveTexture, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTextureParameteri(m_resolveTexture, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTextureParameteri(m_resolveTexture, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glCreateFramebuffers(1, &m_resolveId);
	glNamedFramebufferTexture(m_resolveId, GL_COLOR_ATTACHMENT0, m_resolveTexture, 0);
	if (glCheckNamedFramebufferStatus(m_resolveId, GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
		OWL_CORE_WARN("OpenGL: Incomplete resolve framebuffer for '{}'.", m_specs.debugName)
}

void Framebuffer::invalidate() {
	if (m_rendererId > 0)
		releaseObjects();

	glCreateFramebuffers(1, &m_rendererId);
	glBindFramebuffer(GL_FRAMEBUFFER, m_rendererId);

	const bool multisample = m_specs.samples > 1;

	// Attachments
	if (!m_colorAttachmentSpecifications.empty()) {
		m_colorAttachments.resize(m_colorAttachmentSpecifications.size());
		utils::createTextures(multisample, m_colorAttachments.data(), static_cast<uint32_t>(m_colorAttachments.size()));

		for (size_t i = 0; i < m_colorAttachments.size(); i++) {
			utils::bindTexture(multisample, m_colorAttachments[i]);
			switch (m_colorAttachmentSpecifications[i].format) {
				case AttachmentSpecification::Format::Rgba8:
				case AttachmentSpecification::Format::Surface:
					utils::attachColorTexture(m_colorAttachments[i], static_cast<int>(m_specs.samples), GL_RGBA8,
											  GL_RGBA, m_specs.size.x(), m_specs.size.y(), static_cast<int>(i));
					break;
				case AttachmentSpecification::Format::Rgba16F:
					utils::attachColorTexture(m_colorAttachments[i], static_cast<int>(m_specs.samples), GL_RGBA16F,
											  GL_RGBA, m_specs.size.x(), m_specs.size.y(), static_cast<int>(i));
					break;
				case AttachmentSpecification::Format::RedFloat:
					utils::attachColorTexture(m_colorAttachments[i], static_cast<int>(m_specs.samples), GL_R32F, GL_RED,
											  m_specs.size.x(), m_specs.size.y(), static_cast<int>(i));
					break;
				case AttachmentSpecification::Format::RedInteger:
					utils::attachColorTexture(m_colorAttachments[i], static_cast<int>(m_specs.samples), GL_R32I,
											  GL_RED_INTEGER, m_specs.size.x(), m_specs.size.y(), static_cast<int>(i));
					break;
				case AttachmentSpecification::Format::None:
				case AttachmentSpecification::Format::Depth32F:
					break;
			}
		}
	}

	if (m_depthAttachmentSpecification.format != AttachmentSpecification::Format::None) {
		utils::createTextures(multisample, &m_depthAttachment, 1);
		utils::bindTexture(multisample, m_depthAttachment);
		switch (m_depthAttachmentSpecification.format) {
			case AttachmentSpecification::Format::Depth32F:
				utils::attachDepthTexture(m_depthAttachment, static_cast<int>(m_specs.samples), GL_DEPTH_COMPONENT32F,
										  GL_DEPTH_ATTACHMENT, m_specs.size.x(), m_specs.size.y());
				break;
			case AttachmentSpecification::Format::None:
			case AttachmentSpecification::Format::Rgba8:
			case AttachmentSpecification::Format::RedInteger:
			case AttachmentSpecification::Format::Surface:
			case AttachmentSpecification::Format::Rgba16F:
			case AttachmentSpecification::Format::RedFloat:
				break;
		}
	}

	if (m_colorAttachments.size() > 1) {
		OWL_CORE_ASSERT(m_colorAttachments.size() <= 4, "Bad color attachment size")
		constexpr GLenum buffers[4] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1, GL_COLOR_ATTACHMENT2,
									   GL_COLOR_ATTACHMENT3};
		glDrawBuffers(static_cast<GLsizei>(m_colorAttachments.size()), buffers);
	} else if (m_colorAttachments.empty()) {
		// Only depth-pass
		glDrawBuffer(GL_NONE);
	}

	const bool completeFramebuffer = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
	OWL_CORE_ASSERT(completeFramebuffer, "Framebuffer is incomplete!")
	if (!completeFramebuffer) {
		OWL_CORE_WARN("OpenGL: Incomplete framebuffer.")
	}

	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	createResolveTarget();
	for (size_t i = 0; i < m_attachmentTextures.size() && i < m_colorAttachments.size(); ++i) {
		if (m_attachmentTextures[i])
			m_attachmentTextures[i]->setBorrowed(
					i == 0 && m_resolveTexture != 0 ? m_resolveTexture : m_colorAttachments[i], m_specs.size);
	}
	if (m_depthTexture)
		m_depthTexture->setBorrowed(m_depthAttachment, m_specs.size);
}

auto Framebuffer::getAttachmentTexture(const uint32_t iIndex) -> shared<renderer::gpu::Texture2D> {
	if (iIndex < m_specs.attachments.size() && utils::isDepthFormat(m_specs.attachments[iIndex].format)) {
		if (m_specs.samples > 1 || m_depthAttachment == 0) {
			OWL_CORE_WARN_ONCE("OpenGL: Framebuffer '{}' has no single-sample depth to sample.", m_specs.debugName)
			return nullptr;
		}
		if (!m_depthTexture)
			m_depthTexture = mkShared<Texture2D>(m_depthAttachment,
												 renderer::gpu::Texture2D::Specification{.size = m_specs.size});
		return m_depthTexture;
	}
	if (iIndex >= m_colorAttachments.size() || (m_resolveTexture != 0 && iIndex != 0)) {
		OWL_CORE_WARN_ONCE("OpenGL: Framebuffer has no colour attachment {} to sample.", iIndex)
		return nullptr;
	}
	if (m_attachmentTextures.size() <= iIndex)
		m_attachmentTextures.resize(iIndex + 1);
	auto& texture = m_attachmentTextures[iIndex];
	if (!texture)
		texture = mkShared<Texture2D>(iIndex == 0 && m_resolveTexture != 0 ? m_resolveTexture
																		   : m_colorAttachments[iIndex],
									  renderer::gpu::Texture2D::Specification{.size = m_specs.size});
	return texture;
}

auto Framebuffer::getAttachmentName(const uint32_t iIndex) const -> uint32_t {
	if (iIndex >= m_specs.attachments.size())
		return 0;
	if (utils::isDepthFormat(m_specs.attachments[iIndex].format))
		return m_depthAttachment;
	uint32_t colour = 0;
	for (uint32_t i = 0; i < iIndex; ++i) {
		if (!utils::isDepthFormat(m_specs.attachments[i].format))
			++colour;
	}
	return colour < m_colorAttachments.size() ? m_colorAttachments[colour] : 0;
}

void Framebuffer::copyAttachment(const uint32_t iIndex, renderer::gpu::Framebuffer& ioTarget) {
	auto* const target = dynamic_cast<Framebuffer*>(&ioTarget);
	if (target == nullptr || target->m_specs.size != m_specs.size || iIndex >= target->m_specs.attachments.size() ||
		iIndex >= m_specs.attachments.size() ||
		target->m_specs.attachments[iIndex].format != m_specs.attachments[iIndex].format) {
		OWL_CORE_WARN_ONCE("OpenGL: Framebuffer '{}' cannot copy attachment {} to an unmatched framebuffer.",
						   m_specs.debugName, iIndex)
		return;
	}
	const uint32_t source = getAttachmentName(iIndex);
	const uint32_t destination = target->getAttachmentName(iIndex);
	if (source == 0 || destination == 0)
		return;
	glCopyImageSubData(source, GL_TEXTURE_2D, 0, 0, 0, 0, destination, GL_TEXTURE_2D, 0, 0, 0, 0,
					   static_cast<GLsizei>(m_specs.size.x()), static_cast<GLsizei>(m_specs.size.y()), 1);
}

auto Framebuffer::copyAttachmentToCube(const uint32_t iIndex, renderer::gpu::TextureCube& ioTarget,
									   const uint32_t iFace, const uint32_t iLevel) -> bool {
	if (!renderer::gpu::Framebuffer::copyAttachmentToCube(iIndex, ioTarget, iFace, iLevel))
		return false;
	const uint32_t source = getAttachmentName(iIndex);
	const auto destination = static_cast<uint32_t>(ioTarget.getRendererId());
	if (source == 0 || destination == 0) {
		OWL_CORE_WARN("OpenGL: Framebuffer '{}' has no texture to copy into the cube.", m_specs.debugName)
		return false;
	}
	const auto face = static_cast<GLsizei>(m_specs.size.x());
	glCopyImageSubData(source, GL_TEXTURE_2D, 0, 0, 0, 0, destination, GL_TEXTURE_CUBE_MAP, static_cast<GLint>(iLevel),
					   0, 0, static_cast<GLint>(iFace), face, face, 1);
	return true;
}

void Framebuffer::bind() {
	setBound(this);
	glBindFramebuffer(GL_FRAMEBUFFER, m_rendererId);
	glViewport(0, 0, static_cast<GLsizei>(m_specs.size.x()), static_cast<GLsizei>(m_specs.size.y()));
}

void Framebuffer::unbind() {
	setBound(nullptr);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	if (m_resolveId == 0)
		return;
	// The blit is clipped by the scissor box: the whole frame is resolved.
	const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
	if (scissor == GL_TRUE)
		glDisable(GL_SCISSOR_TEST);
	const auto width = static_cast<GLint>(m_specs.size.x());
	const auto height = static_cast<GLint>(m_specs.size.y());
	glNamedFramebufferReadBuffer(m_rendererId, GL_COLOR_ATTACHMENT0);
	glBlitNamedFramebuffer(m_rendererId, m_resolveId, 0, 0, width, height, 0, 0, width, height, GL_COLOR_BUFFER_BIT,
						   GL_NEAREST);
	if (scissor == GL_TRUE)
		glEnable(GL_SCISSOR_TEST);
}

void Framebuffer::resize(const math::vec2ui iSize) {
	if (iSize.x() == 0 || iSize.y() == 0 || iSize.x() > g_maxFramebufferSize || iSize.y() > g_maxFramebufferSize) {
		OWL_CORE_WARN("OpenGL: Framebuffer resize to {}x{} ignored (invalid size).", iSize.x(), iSize.y())
		return;
	}
	m_specs.size = iSize;
	invalidate();
}

auto Framebuffer::readPixel(const uint32_t iAttachmentIndex, const int iX, const int iY) -> int {
	OWL_CORE_ASSERT(iAttachmentIndex < m_colorAttachments.size(), "ReadPixel bad attachment index")

	for (auto& read: m_pixelReads) {
		if (read.fence == nullptr)
			continue;
		if (const GLenum status = glClientWaitSync(static_cast<GLsync>(read.fence), 0, 0);
			status != GL_ALREADY_SIGNALED && status != GL_CONDITION_SATISFIED)
			continue;
		glDeleteSync(static_cast<GLsync>(read.fence));
		read.fence = nullptr;
		if (read.order > m_pixelValueOrder) {
			glGetNamedBufferSubData(read.buffer, 0, sizeof(int), &m_pixelValue);
			m_pixelValueOrder = read.order;
		}
	}
	auto* const slot =
			std::ranges::find_if(m_pixelReads, [](const PixelRead& iRead) -> bool { return iRead.fence == nullptr; });
	if (slot == m_pixelReads.end())
		return m_pixelValue;
	if (slot->buffer == 0) {
		glCreateBuffers(1, &slot->buffer);
		glNamedBufferData(slot->buffer, sizeof(int), nullptr, GL_STREAM_READ);
	}
	glReadBuffer(GL_COLOR_ATTACHMENT0 + iAttachmentIndex);
	glBindBuffer(GL_PIXEL_PACK_BUFFER, slot->buffer);
	glReadPixels(iX, iY, 1, 1, GL_RED_INTEGER, GL_INT, nullptr);
	glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
	slot->fence = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
	slot->order = ++m_pixelReadCount;
	return m_pixelValue;
}

auto Framebuffer::readColorAttachment(const uint32_t iAttachmentIndex) -> std::vector<uint8_t> {
	if (iAttachmentIndex >= m_colorAttachments.size()) {
		OWL_CORE_WARN("OpenGL: Framebuffer has no colour attachment {} to read back.", iAttachmentIndex)
		return {};
	}
	if (const auto format = m_colorAttachmentSpecifications[iAttachmentIndex].format;
		format != AttachmentSpecification::Format::Surface && format != AttachmentSpecification::Format::Rgba8) {
		OWL_CORE_WARN("OpenGL: Framebuffer attachment {} is not an 8-bit colour attachment.", iAttachmentIndex)
		return {};
	}
	const auto width = static_cast<size_t>(m_specs.size.x());
	const auto height = static_cast<size_t>(m_specs.size.y());
	const size_t rowSize = width * 4;
	std::vector<uint8_t> pixels(rowSize * height);
	GLint previous = 0;
	glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previous);
	glBindFramebuffer(GL_READ_FRAMEBUFFER, m_rendererId);
	glReadBuffer(GL_COLOR_ATTACHMENT0 + iAttachmentIndex);
	glPixelStorei(GL_PACK_ALIGNMENT, 1);
	glReadPixels(0, 0, static_cast<GLsizei>(width), static_cast<GLsizei>(height), GL_RGBA, GL_UNSIGNED_BYTE,
				 pixels.data());
	glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(previous));
	// OpenGL stores the bottom row first.
	std::vector<uint8_t> flipped(pixels.size());
	for (size_t row = 0; row < height; ++row)
		std::ranges::copy_n(pixels.begin() + static_cast<std::ptrdiff_t>(row * rowSize),
							static_cast<std::ptrdiff_t>(rowSize),
							flipped.begin() + static_cast<std::ptrdiff_t>((height - 1 - row) * rowSize));
	return flipped;
}

void Framebuffer::clearAttachment(const uint32_t iAttachmentIndex, const int iValue) {
	OWL_CORE_ASSERT(iAttachmentIndex < m_colorAttachments.size(), "clearAttachment bad attachment index")
	const auto& spec = m_colorAttachmentSpecifications[iAttachmentIndex];
	glClearTexImage(m_colorAttachments[iAttachmentIndex], 0, utils::fbTextureFormatToGl(spec.format), GL_INT, &iValue);
}

}// namespace owl::renderer::gpu::opengl
