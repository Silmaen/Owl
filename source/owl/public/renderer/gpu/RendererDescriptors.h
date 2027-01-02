/**
 * @file RendererDescriptors.h
 * @author Silmaen
 * @date 20/05/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"

#include <cstdint>
#include <span>
#include <string>

namespace owl::renderer::gpu {
class RenderDevice;

/**
 * @brief
 *  Descriptor binding kind used in a `BindingDecl`.
 */
enum struct BindingType : uint8_t {
	/// Uniform buffer (small read-only host-mapped block).
	UniformBuffer,
	/// Combined image+sampler (array allowed via `count`).
	CombinedImageSampler,
	/// Shader storage buffer (read-write, larger than UBO).
	StorageBuffer,
	/// Array of cube image+samplers (`SamplerCube` in Slang), filled by `RenderCommand::bindTextures(..., cubes)`.
	CombinedImageSamplerCube,
	/**
	 * @brief
	 *  Array of integer image+samplers (`Sampler2D<int>` in Slang), after a `CombinedImageSampler` array: it takes the
	 *  textures `RenderCommand::bindTextures` gives past the count of that one, each slot bound to an integer texture.
	 */
	CombinedImageSamplerInteger,
};

/**
 * @brief
 *  Shader stage flags. Bit-field so a binding can be visible to multiple
 *  stages at once (e.g. a UBO read by both vertex and fragment shaders).
 */
struct ShaderStage {
	/// Visible in the vertex stage.
	static constexpr uint32_t Vertex = 1U << 0U;
	/// Visible in the fragment stage.
	static constexpr uint32_t Fragment = 1U << 1U;
	/// Visible in the compute stage.
	static constexpr uint32_t Compute = 1U << 2U;
	/// Convenience: vertex + fragment.
	static constexpr uint32_t VertexFragment = Vertex | Fragment;
};

/**
 * @brief
 *  Declaration of a single shader binding inside a renderer's descriptor set.
 *  Backend-neutral; the implementation translates it to `VkDescriptorSetLayoutBinding`
 *  (or equivalent) at `RendererDescriptors::declare` time.
 */
struct BindingDecl {
	/// Shader binding slot (matches `[[vk::binding(N)]]` in Slang).
	uint32_t binding = 0;
	/// Descriptor type.
	BindingType type = BindingType::UniformBuffer;
	/// Number of descriptors at this slot (1 for UBO, N for sampler arrays).
	uint32_t count = 1;
	/// Bit-field of `ShaderStage` values.
	uint32_t stages = ShaderStage::Vertex;
};

/**
 * @brief
 *  Identifier of a renderer block, from `RendererDescriptors::getId`: stable for the whole process, so a renderer
 *  computes it once and activates its block without building or hashing a name.
 */
using RendererId = uint32_t;

/**
 * @brief
 *  Renderer blocks: the explicit bindings of the Owl RHI. Each high-level renderer (`Renderer2D`,
 *  `RendererTilemap`, `Renderer3D`, `RendererRaycast`) calls `declare()` once at init with the union of the bindings
 *  of its shaders, then wraps its init and its draws in a `ScopedActive`. Uniform buffers, textures
 *  (`RenderCommand::bindTextures`, `Texture2D::bind`) and storage buffers bound while a block is active belong to it,
 *  and every draw uses the bindings of its block, whatever another renderer bound in between.
 *
 *  Vulkan writes the block into a descriptor set at draw time; OpenGL records the uniform buffers and textures of the
 *  block and binds them again before a draw when another block changed the global GL bindings; Null ignores it.
 */
class OWL_API RendererDescriptors {
public:
	/**
	 * @brief
	 *  Allocate the per-renderer descriptor block (layout + pool + per-frame
	 *  sets) for the named renderer. Must be called before any
	 *  `UniformBuffer::create`, `Texture2D` allocation, or draw routed
	 *  through `iRenderer`. Idempotent — calling twice for the same name
	 *  releases the previous block first.
	 * @param[in] iDevice The device the block is declared on.
	 * @param[in] iRenderer Renderer namespace key.
	 * @param[in] iBindings Binding declarations covering every slot the
	 *  renderer's shaders may sample.
	 */
	static void declare(const RenderDevice& iDevice, const std::string& iRenderer,
						std::span<const BindingDecl> iBindings);

	/**
	 * @brief
	 *  Release the per-renderer descriptor block. Safe to call when nothing
	 *  is registered. Called by each renderer's `shutdown()`.
	 * @param[in] iRenderer Renderer namespace key.
	 */
	static void release(const std::string& iRenderer);

	/**
	 * @brief
	 *  Release every per-renderer descriptor block at once.
	 *
	 * A last-resort teardown hook: the blocks otherwise live in a process-static
	 * map that would be destroyed only at program exit — after the Vulkan device
	 * is gone — leaking their layouts / pools. Called at device teardown (while
	 * the device is still valid) so no block can outlive it, regardless of
	 * per-renderer `shutdown()` ordering. Safe to call when nothing is registered.
	 */
	static void releaseAll();

	/**
	 * @brief
	 *  Get the identifier of a renderer block, given to `ScopedActive`. The same name always gives the same
	 *  identifier, before `declare`, after `release` and across a new `declare`.
	 * @param[in] iRenderer Renderer namespace key.
	 * @return The identifier of the block.
	 */
	[[nodiscard]] static auto getId(const std::string& iRenderer) -> RendererId;

	/**
	 * @brief
	 *  RAII guard that makes `iRenderer`'s block the active one. While alive, buffer and texture binds,
	 *  pipeline-layout creation and the bindings of every draw route through this renderer's block. The previous
	 *  active is restored on destruction so guards nest cleanly.
	 */
	class OWL_API ScopedActive final {
	public:
		/**
		 * @brief
		 *  Push the renderer's block onto the active slot (no-op for an unknown identifier).
		 * @param[in] iDevice The device drawing.
		 * @param[in] iRenderer Identifier of the block, from `getId`.
		 */
		ScopedActive(const RenderDevice& iDevice, RendererId iRenderer);

		/**
		 * @brief
		 *  Restore the previously active block.
		 */
		~ScopedActive();

		ScopedActive(const ScopedActive&) = delete;

		ScopedActive(ScopedActive&&) = delete;

		auto operator=(const ScopedActive&) -> ScopedActive& = delete;

		auto operator=(ScopedActive&&) -> ScopedActive& = delete;

	private:
		/// Opaque PIMPL pointer to backend-specific state (previous active).
		void* mp_state = nullptr;
		/// True when this scope actually installed itself as active.
		bool m_engaged = false;
		/// True when the installed block is an OpenGL binding table (never on Android, which has no OpenGL backend).
		[[maybe_unused]] bool m_openGl = false;
	};
};

}// namespace owl::renderer::gpu
