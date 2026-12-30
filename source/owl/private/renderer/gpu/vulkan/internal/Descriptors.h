/**
 * @file Descriptors.h
 * @author Silmaen
 * @date 13/03/2024
 * Copyright (c) 2024 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "MemoryAllocator.h"
#include "math/vectors.h"
#include "renderer/gpu/Texture.h"
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>
#include <vulkan/vulkan.h>

namespace owl::renderer::gpu::vulkan::internal {
/**
 * @brief
 *  Data for Texture description.
 */
struct TextureData {
	VkImage textureImage = nullptr;
	VmaAllocation textureImageMemory = nullptr;
	VkImageView textureImageView = nullptr;
	VkSampler textureSampler = nullptr;
	VkDescriptorSet textureDescriptorSet = nullptr;
	VkDescriptorSetLayout textureDescriptorSetLayout = nullptr;
	/// Mipmap levels of the image, set before `createImage` (1 without mipmaps).
	uint32_t mipLevels = 1;
	/// Sampler filtering: nearest (no mipmap), pixel art (nearest up close, trilinear far away) or linear.
	gpu::FilterMode filter = gpu::FilterMode::Linear;
	/// Cube image: six layers, a cube view and a sampler clamped to the edges.
	bool cube = false;
	/// Format of the image (8-bit RGBA, or 32-bit float RGBA for HDR images and tables).
	VkFormat format = VK_FORMAT_R8G8B8A8_UNORM;
	/// View and sampler owned elsewhere (a framebuffer attachment): `freeTexture` forgets them without destroying.
	bool borrowed = false;
	/// Layout the image is in when a draw samples it (a sampled depth attachment is in the depth read-only layout).
	VkImageLayout sampledLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
	/// Debug label propagated to the Vulkan objects so validation-layer leak reports name the owning texture.
	std::string debugName;

	/**
	 * @brief
	 *  Free texture.
	 */
	void freeTexture();

	/**
	 * @brief
	 *  Create descriptor set.
	 */
	void createDescriptorSet();

	/**
	 * @brief
	 *  Create view.
	 */
	void createView();

	/**
	 * @brief
	 *  Create sampler.
	 */
	void createSampler();

	void createImage(const math::vec2ui& iDimensions);
};

/**
 * @brief
 *  Class handling vulkan descriptors.
 */
class Descriptors {
public:
	Descriptors(const Descriptors&) = delete;

	Descriptors(Descriptors&&) = delete;

	auto operator=(const Descriptors&) -> Descriptors& = delete;

	auto operator=(Descriptors&&) -> Descriptors& = delete;

	~Descriptors();

	/**
	 * @brief
	 *  Singleton's accessor.
	 * @return The instance of this object.
	 */
	static auto get() -> Descriptors&;

	/**
	 * @brief
	 *  Create the descriptor sets.
	 */
	void createDescriptors();

	/**
	 * @brief
	 *  Update the descriptor sets.
	 */
	void updateDescriptors();

	/**
	 * @brief
	 *  Destroy everything.
	 */
	void release();

	/**
	 * @brief
	 *  Allocate the per-frame VkBuffers for a uniform-block binding.
	 *  Idempotent — calling twice with the same binding releases the
	 *  previous buffers and recreates them at the new size.
	 * @param[in] iBinding Shader binding slot.
	 * @param[in] iSize Buffer size in bytes.
	 */
	void registerUniform(uint32_t iBinding, uint32_t iSize);

	/**
	 * @brief
	 *  Register new texture data in the.
	 * @return Id of the created texture.
	 */
	auto registerNewTexture() -> uint32_t;

	/**
	 * @brief
	 *  Get the texture data for a given slot.
	 * @param[in] iIndex Texture slot id.
	 * @return Reference to the texture data.
	 */
	auto getTextureData(uint32_t iIndex) -> TextureData&;

	void unregisterTexture(uint32_t iIndex);

	/**
	 * @brief
	 *  Make the sampler of every owned texture again, after a change of the anisotropic filtering; the old samplers
	 *  are released once the frames using them are done.
	 */
	void recreateSamplers();

	/**
	 * @brief
	 *  Check whether the given texture slot is currently registered.
	 * @param[in] iIndex Texture slot id.
	 * @return True when the slot is registered.
	 */
	[[nodiscard]] auto isTextureRegistered(uint32_t iIndex) const -> bool;

	/**
	 * @brief
	 *  Upload data into a specific uniform-block binding.
	 * @param[in] iBinding Shader binding slot (must have been registered).
	 * @param[in] iData The data buffer.
	 * @param[in] iSize Byte count.
	 */
	void setUniformData(uint32_t iBinding, const void* iData, size_t iSize) const;

	/**
	 * @brief
	 *  Replace the sampled textures of the global set (slot `i` = `iTextureIds[i]`) and rewrite it.
	 * @param[in] iTextureIds Registry ids in slot order; 0 is the default texture.
	 * @param[in] iCurrentFrame Current in-flight frame index.
	 */
	void setTextures(std::span<const uint32_t> iTextureIds, size_t iCurrentFrame);

	/**
	 * @brief
	 *  Put one texture in one sampler slot of the global set, keeping the other slots.
	 * @param[in] iSlot Sampler slot.
	 * @param[in] iTextureId Registry id of the texture.
	 */
	void textureBind(uint32_t iSlot, uint32_t iTextureId);

	/**
	 * @brief
	 *  Get the descriptor pool.
	 * @return The descriptor pool.
	 */
	[[nodiscard]] auto getDescriptorPool() const -> VkDescriptorPool { return m_descriptorPool; }

	/**
	 * @brief
	 *  Get the descriptor set layout.
	 * @return The descriptor set layout.
	 */
	auto getDescriptorSetLayout() -> VkDescriptorSetLayout* { return &m_descriptorSetLayout; }

	/**
	 * @brief
	 *  Get a pointer to the descriptor set for the given in-flight frame.
	 * @param[in] iFrame The frame index.
	 * @return Pointer to the descriptor set.
	 */
	auto getDescriptorSet(const uint32_t iFrame) -> VkDescriptorSet* { return &m_descriptorSets[iFrame]; }

	/**
	 * @brief
	 *  Create imgui descriptor pool.
	 */
	void createImguiDescriptorPool();

	/**
	 * @brief
	 *  Get the imgui descriptor pool.
	 * @return The imgui descriptor pool.
	 */
	[[nodiscard]] auto getImguiDescriptorPool() const -> VkDescriptorPool { return m_imguiDescriptorPool; }

	/**
	 * @brief
	 *  Create single image descriptor pool.
	 */
	void createSingleImageDescriptorPool();

	/**
	 * @brief
	 *  Get the single image descriptor pool.
	 * @return The single image descriptor pool.
	 */
	[[nodiscard]] auto getSingleImageDescriptorPool() -> VkDescriptorPool {
		if (m_singleImageDescriptorPool == nullptr)
			createSingleImageDescriptorPool();
		return m_singleImageDescriptorPool;
	}

private:
	/**
	 * @brief
	 *  Default Constructor.
	 */
	Descriptors();

	/**
	 * @brief
	 *  Vulkan management of the texture list.
	 */
	struct TextureList {
		using tex = shared<TextureData>;
		using elem = std::pair<uint32_t, tex>;
		using list = std::vector<elem>;
		list textures;
		uint32_t nextId = 0;

		/**
		 * @brief
		 *  Whether the texture list is empty.
		 * @return True when no texture is registered.
		 */
		[[nodiscard]] auto empty() const -> bool { return textures.empty(); }

		/**
		 * @brief
		 *  Drop every registered texture and shrink the backing storage.
		 */
		void clear() {
			textures.clear();
			textures.shrink_to_fit();
		}

		/**
		 * @brief
		 *  Iterator to the first component.
		 * @return Iterator pointing to the beginning.
		 */
		auto begin() -> list::iterator { return textures.begin(); }

		/**
		 * @brief
		 *  Iterator past the last component.
		 * @return Iterator pointing to the end.
		 */
		auto end() -> list::iterator { return textures.begin(); }

		/**
		 * @brief
		 *  Iterator to the first component.
		 * @return Iterator pointing to the beginning.
		 */
		[[nodiscard]] auto begin() const -> list::const_iterator { return textures.begin(); }

		/**
		 * @brief
		 *  Iterator past the last component.
		 * @return Iterator pointing to the end.
		 */
		[[nodiscard]] auto end() const -> list::const_iterator { return textures.begin(); }

		/**
		 * @brief
		 *  Whether the given texture slot id is in the list.
		 * @param[in] iIndex Texture slot id.
		 * @return True when the slot is present.
		 */
		[[nodiscard]] auto contains(uint32_t iIndex) const -> bool;

		/**
		 * @brief
		 *  Allocate a fresh texture slot.
		 * @return The newly allocated slot id.
		 */
		auto registerNewTexture() -> uint32_t;

		void unregisterTexture(uint32_t iIndex);

		/**
		 * @brief
		 *  Look up the texture data for a given slot id.
		 * @param[in] iIndex Texture slot id.
		 * @return Shared pointer to the texture data (null when the slot does not exist).
		 */
		auto getTextureData(uint32_t iIndex) -> tex;
	};

	/// The list of texture bindings.
	TextureList m_textures;
	/// The descriptor set layout.
	VkDescriptorSetLayout m_descriptorSetLayout{nullptr};
	/// The main descriptor pool.
	VkDescriptorPool m_descriptorPool{nullptr};
	/// The descriptor pool for Imgui.
	VkDescriptorPool m_imguiDescriptorPool{nullptr};
	/// The descriptor pool for the single images.
	VkDescriptorPool m_singleImageDescriptorPool{nullptr};
	/// List of descriptors
	std::vector<VkDescriptorSet> m_descriptorSets;
	/**
	 * @brief
	 *  Per-binding UBO storage: one persistently mapped buffer per in-flight frame.
	 */
	struct UboBinding {
		std::vector<AllocatedBuffer> buffers;///< Per in-flight frame.
		uint32_t size = 0;///< Buffer size in bytes.
	};
	/// All currently registered UBO bindings keyed by binding slot.
	std::unordered_map<uint32_t, UboBinding> m_uniformBindings;
	std::vector<uint32_t> m_textureBind;

	/**
	 * @brief
	 *  Update descriptor.
	 * @param[in] iFrame The frame index.
	 */
	void updateDescriptor(size_t iFrame);
};

}// namespace owl::renderer::gpu::vulkan::internal
