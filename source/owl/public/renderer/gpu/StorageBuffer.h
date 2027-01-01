/**
 * @file StorageBuffer.h
 * @author Silmaen
 * @date 16/05/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"

#include <cstdint>
#include <string>

namespace owl::renderer::gpu {
class RenderDevice;
/**
 * @brief
 *  Shader Storage Buffer Object (SSBO). Larger than UBOs and writable from
 *  compute shaders — the foundation for the GPU-offload items (per-column
 *  raycast DDA, world-transform pre-pass, sprite Z-sort, compute culling).
 *
 * Backed by `VK_BUFFER_USAGE_STORAGE_BUFFER_BIT` on Vulkan and
 * `GL_SHADER_STORAGE_BUFFER` on OpenGL. Bound to a specific binding slot
 * the compute / graphics pipeline expects.
 */
class OWL_API StorageBuffer {
public:
	StorageBuffer() = default;

	StorageBuffer(const StorageBuffer&) = default;

	StorageBuffer(StorageBuffer&&) = default;

	auto operator=(const StorageBuffer&) -> StorageBuffer& = default;

	auto operator=(StorageBuffer&&) -> StorageBuffer& = default;

	virtual ~StorageBuffer();

	/**
	 * @brief
	 *  Push data from the CPU into the storage buffer.
	 * @param[in] iData Source bytes.
	 * @param[in] iSize Byte count.
	 * @param[in] iOffset Destination offset in bytes.
	 */
	virtual void setData(const void* iData, uint32_t iSize, uint32_t iOffset) = 0;

	/**
	 * @brief
	 *  Read data back from the SSBO into a host buffer. Synchronises with the
	 *  GPU — callers must have emitted `RenderCommand::storageBufferMemoryBarrier()`
	 *  before this call to ensure prior compute writes are visible. On Vulkan the
	 *  current command buffer is submitted and waited on before mapping; on OpenGL
	 *  the call is implicitly synchronised by the driver. Intended primarily for
	 *  test-time correctness checks and editor diagnostics — not for per-frame
	 *  readback in the hot path.
	 * @param[out] oData Destination host buffer (must be at least `iSize` bytes).
	 * @param[in] iSize Byte count to read.
	 * @param[in] iOffset Source offset in bytes inside the SSBO.
	 */
	virtual void getData(void* oData, uint32_t iSize, uint32_t iOffset) = 0;

	/**
	 * @brief
	 *  Bind the SSBO to the shader binding slot it was created with.
	 */
	virtual void bind() = 0;

	/**
	 * @brief
	 *  Bind the SSBO to an explicit shader binding slot, overriding the slot
	 *  recorded at creation. Useful when the same GPU buffer participates in
	 *  several renderers at different slot indices — typically a compute pass
	 *  output written at one slot of the compute descriptor and consumed by a
	 *  graphics renderer at another. Default `bind()` defers to this overload
	 *  with the creation-time slot.
	 * @param[in] iBinding Shader binding slot to bind at.
	 */
	virtual void bind(uint32_t iBinding) = 0;

	/**
	 * @brief
	 *  Create a backend-specific SSBO bound to a binding slot.
	 * @param[in] iDevice The device the resource is created for.
	 * @param[in] iSize Buffer size in bytes.
	 * @param[in] iBinding Shader binding slot.
	 * @param[in] iRenderer Owning renderer name (for descriptor namespacing).
	 * @return New StorageBuffer instance.
	 */
	static auto create(const RenderDevice& iDevice, uint32_t iSize, uint32_t iBinding, const std::string& iRenderer)
			-> shared<StorageBuffer>;

	/**
	 * @brief
	 *  Create an SSBO kept in the memory of the device over the frames: one the GPU writes, or one the CPU writes a part
	 *  at a time and the GPU reads for many frames. `setData` then uploads the bytes given and nothing else, in the order
	 *  of the commands of the frame; `getData` reads nothing back on Vulkan.
	 * @param[in] iDevice The device the resource is created for.
	 * @param[in] iSize Buffer size in bytes.
	 * @param[in] iBinding Shader binding slot.
	 * @param[in] iRenderer Owning renderer name (for descriptor namespacing).
	 * @return New StorageBuffer instance.
	 */
	static auto createPersistent(const RenderDevice& iDevice, uint32_t iSize, uint32_t iBinding,
								 const std::string& iRenderer) -> shared<StorageBuffer>;
};

}// namespace owl::renderer::gpu
