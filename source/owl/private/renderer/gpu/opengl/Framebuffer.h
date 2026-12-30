/**
 * @file Framebuffer.h
 * @author Silmaen
 * @date 21/12/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "Texture.h"
#include "renderer/gpu/Framebuffer.h"

#include <array>
#include <cstdint>
#include <vector>

namespace owl::renderer::gpu::opengl {
/**
 * @brief
 *  Specialized class for manipulating OpenGL frame buffer.
 */
class Framebuffer final : public renderer::gpu::Framebuffer {
public:
	Framebuffer(const Framebuffer&) = default;

	Framebuffer(Framebuffer&&) = default;

	auto operator=(const Framebuffer&) -> Framebuffer& = default;

	auto operator=(Framebuffer&&) -> Framebuffer& = default;

	/**
	 * @brief
	 *  Default constructor.
	 * @param[in] iSpec The buffer specifications.
	 */
	explicit Framebuffer(FramebufferSpecification iSpec);

	~Framebuffer() override;

	/**
	 * @brief
	 *  Invalidate this framebuffer.
	 */
	void invalidate();

	/**
	 * @brief
	 *  Activate the shader on the GPU.
	 */
	void bind() override;

	/**
	 * @brief
	 *  Deactivate the shader on the GPU.
	 */
	void unbind() override;

	/**
	 * @brief
	 *  Change the size of the frame buffer.
	 * @param[in] iSize New size.
	 */
	void resize(math::vec2ui iSize) override;

	/**
	 * @brief
	 *  Get the value of given pixel, without stalling the pipeline.
	 * The read goes to a pixel pack buffer guarded by a fence; the call returns the latest read the GPU completed,
	 * so the value lags the request by one or two frames (-1 before the first one lands).
	 * @param[in] iAttachmentIndex Attachment's index.
	 * @param[in] iX X coordinate.
	 * @param[in] iY Y coordinate.
	 * @return Pixel value of the latest completed read.
	 */
	auto readPixel(uint32_t iAttachmentIndex, int iX, int iY) -> int override;

	/**
	 * @brief
	 *  Read back a whole 8-bit colour attachment (see the base class).
	 * @param[in] iAttachmentIndex Index of the attachment.
	 * @return RGBA bytes, top row first; empty on failure.
	 */
	[[nodiscard]] auto readColorAttachment(uint32_t iAttachmentIndex) -> std::vector<uint8_t> override;

	/**
	 * @brief
	 *  Clear Attachment.
	 * @param[in] iAttachmentIndex Attachment's index.
	 * @param[in] iValue Clearing value.
	 */
	void clearAttachment(uint32_t iAttachmentIndex, int iValue) override;

	/**
	 * @brief
	 *  Get renderer id.
	 * @param[in] iIndex The colour index.
	 * @return The renderer ID.
	 */
	[[nodiscard]] auto getColorAttachmentRendererId(const uint32_t iIndex) const -> uint64_t override {
		OWL_CORE_ASSERT(iIndex < m_colorAttachments.size(), "ColorAttachment out of bounds")
		if (m_resolveTexture != 0 && iIndex == 0)
			return m_resolveTexture;
		return m_colorAttachments[iIndex];
	}

	/**
	 * @brief
	 *  Returns true if the first byte is the lowest corner.
	 * @return True if the data starts by the bottom.
	 */
	[[nodiscard]] auto isUpsideDown() const -> bool override { return true; }

	/**
	 * @brief
	 *  Get the lower point of the data.
	 * @return The lower point of the data.
	 */
	[[nodiscard]] auto getLowerData() const -> math::vec2 override { return {0, 1}; }

	/**
	 * @brief
	 *  Get the upper point of the data.
	 * @return The upper point of the data.
	 */
	[[nodiscard]] auto getUpperData() const -> math::vec2 override { return {1, 0}; }

	/**
	 * @brief
	 *  Get the specs.
	 * @return The specs.
	 */
	[[nodiscard]] auto getSpecification() const -> const FramebufferSpecification& override { return m_specs; }

	/**
	 * @brief
	 *  An attachment as a texture (see the base class), the depth included.
	 * @param[in] iIndex Index of the attachment.
	 * @return The texture, null for a bad index or a multisampled depth.
	 */
	[[nodiscard]] auto getAttachmentTexture(uint32_t iIndex) -> shared<renderer::gpu::Texture2D> override;

	/**
	 * @brief
	 *  Copy an attachment into another framebuffer (see the base class).
	 * @param[in] iIndex Index of the attachment.
	 * @param[in,out] ioTarget Framebuffer receiving the copy.
	 */
	void copyAttachment(uint32_t iIndex, renderer::gpu::Framebuffer& ioTarget) override;

	/**
	 * @brief
	 *  Copy a colour attachment into a face of a cube (see the base class).
	 * @param[in] iIndex Index of the colour attachment.
	 * @param[in,out] ioTarget The cube.
	 * @param[in] iFace The face.
	 * @param[in] iLevel The mipmap level.
	 * @return True when the copy is made.
	 */
	auto copyAttachmentToCube(uint32_t iIndex, renderer::gpu::TextureCube& ioTarget, uint32_t iFace, uint32_t iLevel)
			-> bool override;

private:
	/**
	 * @brief
	 *  OpenGL name of an attachment, by its index in the specification.
	 * @param[in] iIndex Index of the attachment.
	 * @return The texture name, 0 for a bad index.
	 */
	[[nodiscard]] auto getAttachmentName(uint32_t iIndex) const -> uint32_t;

	/**
	 * @brief
	 *  Create the single-sample framebuffer the first colour attachment of a multisampled one is resolved into.
	 */
	void createResolveTarget();

	/**
	 * @brief
	 *  Delete the attachments, the framebuffer and the resolve target.
	 */
	void releaseObjects();

	/// Single-sample framebuffer the first colour attachment is resolved into (0 when not multisampled).
	uint32_t m_resolveId = 0;
	/// Its colour texture, the one sampled in place of the multisampled attachment.
	uint32_t m_resolveTexture = 0;

	/// Wrappers of the colour attachments handed to `getAttachmentTexture`, repointed by `invalidate`.
	std::vector<shared<Texture2D>> m_attachmentTextures;
	/// Wrapper of the depth attachment handed to `getAttachmentTexture`, repointed by `invalidate`.
	shared<Texture2D> m_depthTexture;
	/// The renderer ID.
	uint32_t m_rendererId = 0;
	/// The colour attachment.
	std::vector<uint32_t> m_colorAttachments;
	/// The depth attachment.
	uint32_t m_depthAttachment = 0;
	/// The specs.
	FramebufferSpecification m_specs;
	/// Per-attachment formats / sample counts for each colour attachment.
	std::vector<AttachmentSpecification> m_colorAttachmentSpecifications;
	/// Format / sample count for the depth attachment (None = no depth).
	AttachmentSpecification m_depthAttachmentSpecification = {};

	/// One asynchronous pixel read: its pack buffer and the fence of the glReadPixels writing it.
	struct PixelRead {
		/// Pixel pack buffer holding one int.
		uint32_t buffer = 0;
		/// GLsync of the pending read, null when the slot is free.
		void* fence = nullptr;
		/// Issue order, so the newest completed read wins.
		uint64_t order = 0;
	};
	/// Pixel reads in flight (picking).
	std::array<PixelRead, 2> m_pixelReads{};
	/// Issue counter of the pixel reads.
	uint64_t m_pixelReadCount = 0;
	/// Issue order of the read `m_pixelValue` comes from.
	uint64_t m_pixelValueOrder = 0;
	/// Value of the latest completed pixel read.
	int m_pixelValue = -1;
};
}// namespace owl::renderer::gpu::opengl
