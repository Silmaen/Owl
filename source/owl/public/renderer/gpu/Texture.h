/**
 * @file Texture.h
 * @author Silmaen
 * @date 12/12/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "core/Macros.h"
#include "math/vectors.h"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace owl::core::task {

class Scheduler;
}// namespace owl::core::task

namespace owl::renderer {

struct DecodedImage;
}// namespace owl::renderer

namespace owl::core {
class Serializer;
}// namespace owl::core

namespace owl::renderer {
class Renderer;
}// namespace owl::renderer

namespace owl::renderer::gpu {
class RenderDevice;
/**
 * @brief
 *  Async load progress of a texture created via `Texture2D::createFromSerializedAsync`.
 *
 * Textures created synchronously keep the default value `Ready`.
 */
enum struct LoadState : uint8_t {
	Pending,///< Decoder still running on a worker; GPU currently holds the placeholder pixels.
	Ready,///< Real pixels uploaded.
	Failed,///< Worker failed (bytes missing, decode error); placeholder stays visible.
};

/**
 * @brief
 *  Pixel format of images.
 */
enum struct ImageFormat : uint8_t {
	None,///< Nothing.
	R8,///< One 8bits channel
	Rgb8,///< Three 8bits-channels.
	Rgba8,///< Four 8bits-channels.
	Rgba32F,///< Four float channels.
	Bc7,///< BC7 blocks (4x4 texels in 16 bytes), RGBA unorm: desktop GPUs.
	Astc4x4,///< ASTC 4x4 blocks (16 bytes), RGBA unorm LDR: mobile and ARM GPUs.
	R32F,///< One 32-bit float channel (shadow-map distances).
	Rgba16F,///< Four half-float channels (HDR radiance).
};

/**
 * @brief
 *  Tell whether a pixel format stores 4x4 compressed blocks.
 * @param[in] iFormat The format.
 * @return True for `Bc7` and `Astc4x4`.
 */
[[nodiscard]] constexpr auto isBlockCompressed(const ImageFormat iFormat) -> bool {
	return iFormat == ImageFormat::Bc7 || iFormat == ImageFormat::Astc4x4;
}

/**
 * @brief
 *  The levels of a texture ready for upload, finest first: raw pixels or compressed blocks.
 */
struct OWL_API TextureLevels {
	/// Size of the finest level in texels.
	math::vec2ui size{0, 0};
	/// Format of every level.
	ImageFormat format{ImageFormat::Rgba8};
	/**
	 * @brief
	 *  Data of each level, finest first: a level of `w x h` texels holds `ceil(w/4) * ceil(h/4)` blocks when
	 *  compressed, `w * h` pixels otherwise.
	 */
	std::vector<std::vector<uint8_t>> levels;
};

/**
 * @brief
 *  Sampler filtering policy.
 *
 * `Linear` (the default) gives smooth interpolation when the texture is shrunk
 * or stretched — appropriate for most sprite / UI / world rendering.
 * `Nearest` snaps to the closest texel and disables mipmaps; pick it when
 * pixel-perfect output matters (raycaster wall stripes, pixel art tilemaps).
 * `PixelArt` keeps the texels sharp up close and filters the mipmaps far away, for tile atlases whose mipmaps are
 * built cell by cell (`Texture2D::setPixelArtCells`).
 */
enum struct FilterMode : uint8_t {
	Linear,///< Smooth bilinear filtering, mipmaps generated when requested.
	Nearest,///< Hard nearest-texel filtering, no mipmaps. Pixel-art friendly.
	PixelArt,///< Nearest magnification, trilinear minification over the mipmaps the texture holds.
};

/**
 * @brief
 *  Abstract class managing texture.
 */
class OWL_API Texture {
public:
	Texture() = default;

	Texture(const Texture&) = default;

	Texture(Texture&&) = default;

	auto operator=(const Texture&) -> Texture& = default;

	auto operator=(Texture&&) -> Texture& = default;

	virtual ~Texture();

	/**
	 * @brief
	 *  Default constructor.
	 * @param[in] iPath path to the texture image file.
	 */
	explicit Texture(std::filesystem::path iPath);

	/// Texture specifications.
	struct OWL_API Specification {
		/// Texture size.
		math::vec2ui size;
		/// Pixel format.
		ImageFormat format = ImageFormat::Rgba8;
		/// Generate the full mipmap chain on upload (off by default: atlases would bleed between tiles when minified).
		bool generateMips = false;
		/// Sampler filtering — `Nearest` disables mipmaps and snaps to texels.
		FilterMode filterMode = FilterMode::Linear;
		/// Number of levels given by the data (`setLevels`); 0 lets `generateMips` decide.
		uint32_t levelCount = 0;
		/// Cell size of a pixel-art atlas whose mipmaps are built cell by cell (`{0, 0}`: not an atlas).
		math::vec2ui atlasCell{0, 0};

		/**
		 * @brief
		 *  Number of mipmap levels the backends allocate for this specification.
		 * @return `levelCount` when set, else the full chain (down to 1×1) when `generateMips` is set with `Linear`
		 * filtering, 1 otherwise.
		 */
		[[nodiscard]] auto getMipLevelCount() const -> uint32_t;

		/**
		 * @brief
		 *  Express specifications as strings.
		 * @return Specs as string.
		 */
		[[nodiscard]] auto toString() const -> std::string;

		/**
		 * @brief
		 *  Decode a string to set specifications.
		 * @param iString String to decode, as written by toString().
		 * @return False, the specifications left unchanged, when the width or the height is not a number.
		 */
		[[nodiscard]] auto fromString(const std::string& iString) -> bool;

		/**
		 * @brief
		 *  Compute size of data per pixel.
		 * @return Pixel's data size..
		 */
		[[nodiscard]] auto getPixelSize() const -> uint8_t;
	};

	/**
	 * @brief
	 *  Constructor by specifications.
	 * @param[in] iSpecs The texture's specification.
	 */
	explicit Texture(const Specification& iSpecs);

	/**
	 * @brief
	 *  Comparison operator.
	 * @param[in] iOther Other texture to compare.
	 * @return True if same.
	 */
	virtual auto operator==(const Texture& iOther) const -> bool = 0;

	/**
	 * @brief
	 *  Access to texture's size.
	 * @return Texture's size.
	 */
	[[nodiscard]] auto getSize() const -> math::vec2ui { return m_specification.size; }

	/**
	 * @brief
	 *  Tells if the data effectively loaded.
	 * @return True if texture contains data.
	 */
	[[nodiscard]] auto isLoaded() const -> bool { return m_specification.size.surface() > 0; }

	/**
	 * @brief
	 *  Get renderer id.
	 * @return The renderer ID.
	 */
	[[nodiscard]] virtual auto getRendererId() const -> uint64_t = 0;

	/**
	 * @brief
	 *  Identity of the GPU texture in its backend: two objects wrapping one GPU texture give the same value, the
	 *  value `operator==` compares. Cheap and side-effect free, unlike `getRendererId` on Vulkan.
	 * @return The backend identity of the texture.
	 */
	[[nodiscard]] virtual auto getBackendId() const -> uint64_t = 0;

	/**
	 * @brief
	 *  Activate the texture in the GPU.
	 * @param[in] iSlot Slot into put the texture.
	 */
	virtual void bind(uint32_t iSlot) const = 0;

	/**
	 * @brief
	 *  Get Path to texture file.
	 * @return Path to texture file.
	 */
	[[nodiscard]] auto getPath() const -> const std::filesystem::path& { return m_path; }

	/**
	 * @brief
	 *  Define the texture data.
	 * @param[in] iData Raw data.
	 * @param[in] iSize Size of the data.
	 */
	virtual void setData(void* iData, uint32_t iSize) = 0;

	/**
	 * @brief
	 *  Replace the texture by levels given in full (mipmaps included, no mipmap generated): size and format follow.
	 * @param[in] iLevels The levels, finest first, in a format the backend supports (`RenderAPI::supportsFormat`).
	 * @return True when the levels were uploaded.
	 */
	virtual auto setLevels(const TextureLevels& iLevels) -> bool = 0;

	/**
	 * @brief
	 *  Switch the sampler filter mode at runtime.
	 *
	 * Useful when the texture is loaded by an asset path (which uses the default
	 * `Linear` filter) but the consumer wants pixel-perfect output (e.g. the
	 * raycaster wall atlas). Updates the GPU sampler in place (Vulkan waits for
	 * the device to be idle first). The mipmap levels stay those allocated at
	 * creation: switching to `Linear` does not add any.
	 * @param[in] iMode The new filter mode.
	 */
	virtual void setFilterMode([[maybe_unused]] FilterMode iMode) { m_specification.filterMode = iMode; }

	/**
	 * @brief
	 *  Read the active filter mode.
	 * @return The active filter mode.
	 */
	[[nodiscard]] auto getFilterMode() const -> FilterMode { return m_specification.filterMode; }

	/**
	 * @brief
	 *  Get access to the texture's name.
	 * @return The texture's name.
	 */
	[[nodiscard]] auto getName() const -> const std::string& { return m_name; }

	/**
	 * @brief
	 *  Get a string that can be serialized.
	 * @return A serialized String, the reference of a runtime texture when it has one.
	 */
	[[nodiscard]] auto getSerializeString() const -> std::string;

	/**
	 * @brief
	 *  Give the texture the reference it is known by at runtime (`Renderer::setRuntimeTexture`).
	 * @param[in] iReference The reference (`runtime://<name>`).
	 */
	void setRuntimeReference(std::string iReference) { m_runtimeReference = std::move(iReference); }

	/**
	 * @brief
	 *  Access to the texture's specifications.
	 * @return Specifications.
	 */
	[[nodiscard]] auto getSpecification() const -> const Specification& { return m_specification; }

	/**
	 * @brief
	 *  Current async-load state.
	 * @return `Ready` for synchronously loaded textures; `Pending`/`Failed` for textures created via `Texture2D::createFromSerializedAsync`.
	 */
	[[nodiscard]] auto getLoadState() const -> LoadState { return m_loadState; }

	/**
	 * @brief
	 *  Whether the texture holds its own pixels, not the white placeholder of a load still running or failed: what adds
	 *  light to the frame waits for it.
	 * @return True when the texture can be drawn as authored.
	 */
	[[nodiscard]] auto isReady() const -> bool { return isLoaded() && m_loadState == LoadState::Ready; }

protected:
	/// Eventually the specifications.
	Specification m_specification;
	/// Path to the texture file.
	std::filesystem::path m_path;
	/// Current async-load state (only written from the main thread).
	LoadState m_loadState{LoadState::Ready};

private:
	/// The texture's name.
	std::string m_name;
	/// Reference of a runtime texture, empty for the others.
	std::string m_runtimeReference;
	/// Texture2D needs access to set name during deserialization.
	friend class Texture2D;
};
/**
 * @brief
 *  Class texture 2D.
 */

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wweak-vtables")
class OWL_API Texture2D : public Texture {
public:
	/**
	 * @brief
	 *  Default constructor.
	 * @param[in] iPath path to the texture image file.
	 */
	explicit Texture2D(std::filesystem::path iPath);
	/**
	 * @brief
	 *  Constructor by specifications.
	 * @param[in] iSpecs The texture's specification.
	 */
	explicit Texture2D(const Specification& iSpecs);
	/**
	 * @brief
	 *  Creates the texture with the given filename.
	 * @param[in] iDevice The device the resource is created for.
	 * @param[in] iFile The path to the file to load.
	 * @return Resulting texture.
	 */
	static auto create(const RenderDevice& iDevice, const std::filesystem::path& iFile) -> shared<Texture2D>;

	/**
	 * @brief
	 *  Create a new texture.
	 * @param[in] iDevice The device the resource is created for.
	 * @param[in] iTextureSerializedName Name of the files in the standard path.
	 * @return Pointer to the texture.
	 */
	static auto createFromSerialized(const RenderDevice& iDevice, const std::string& iTextureSerializedName)
			-> shared<Texture2D>;

	/**
	 * @brief
	 *  Create a texture from a serialized name without blocking on decode.
	 * @param[in] iDevice The device the resource is created for.
	 * @param[in] iTextureSerializedName Serialized reference (`nam:`, `pat:`, `siz:`, `emp:`).
	 * @param[in] ioScheduler Scheduler used to run the decode on a worker thread.
	 * @return A valid texture with `LoadState::Pending` whose GPU contents currently hold a 1-channel
	 *         white placeholder sized to the peeked image dimensions. Contents are swapped on the
	 *         main thread when the decode termination callback fires, moving the state to
	 *         `Ready` (on success) or `Failed` (placeholder kept).
	 *
	 * Falls back to the synchronous `createFromSerialized` when the name does not designate a
	 * decodable image (`emp:`, `siz:`) or when dimensions cannot be peeked cheaply.
	 */
	static auto createFromSerializedAsync(const RenderDevice& iDevice, const std::string& iTextureSerializedName,
										  core::task::Scheduler& ioScheduler) -> shared<Texture2D>;

	/**
	 * @brief
	 *  Convenience wrapper used by scene component deserializers.
	 * @param[in] iNode The serializer of the component being read: its engine context gives the renderer.
	 * @param[in] iTextureSerializedName Serialized reference.
	 * @return Async texture when an `Application` with a scheduler is alive; otherwise the
	 *         synchronous `createFromSerialized` result.
	 *
	 * Lets deserialization code stay a single call regardless of whether the host process has
	 * booted an `Application` (runner, editor) or not (unit tests, offline tools such as `PackWriter`).
	 */
	static auto createFromSerializedForDeserialize(const core::Serializer& iNode,
												   const std::string& iTextureSerializedName) -> shared<Texture2D>;

	/**
	 * @brief
	 *  Create a texture from its serialized name through the texture library of an engine renderer.
	 * @param[in,out] ioRenderer The engine renderer: its device and its texture library.
	 * @param[in] iTextureSerializedName The serialized name.
	 * @return The texture, shared through the library.
	 */
	static auto createFromSerializedForDeserialize(Renderer& ioRenderer, const std::string& iTextureSerializedName)
			-> shared<Texture2D>;

	/**
	 * @brief
	 *  Creates the texture with the given size.
	 * @param[in] iDevice The device the resource is created for.
	 * @param[in] iSpecs The texture's specification.
	 * @return Resulting texture.
	 */
	static auto create(const RenderDevice& iDevice, const Specification& iSpecs) -> shared<Texture2D>;

	/**
	 * @brief
	 *  Get the possible file extension for this dataset.
	 * @return The datasets possible extension.
	 */
	static auto extension() -> std::vector<std::string> { return {".jpg", ".png"}; }

	/**
	 * @brief
	 *  Decode the texture's file again and swap its pixels (hot reload). The image gets fresh GPU storage, so the
	 *  size may change; the pixel format and the filter mode are kept. On a decode error the previous pixels stay.
	 * @return True when the new pixels are in use.
	 */
	auto reloadFromFile() -> bool;

	/**
	 * @brief
	 *  Read the texture's asset again by its name (`data::assets::readAssetBytes`: the mounted extension packs, the
	 *  pack, then the asset folders) and swap its pixels as `reloadFromFile` does, so mounting or unmounting an
	 *  extension pack shows on the textures already loaded.
	 * @return True when the new pixels are in use.
	 */
	auto reloadFromAssets() -> bool;

	/**
	 * @brief
	 *  Turn the texture into a pixel-art atlas: `FilterMode::PixelArt` and mipmaps built cell by cell
	 *  (`buildCellMips`), so no level mixes two tiles. A texture still loading gets them when its pixels arrive; a
	 *  compressed texture keeps the levels of its cook that hold whole cells.
	 * @param[in] iCell Size of one atlas cell in texels.
	 * @return True when the mipmaps are in use or will be at the end of the load.
	 */
	auto setPixelArtCells(const math::vec2ui& iCell) -> bool;

protected:
	/// The device the texture was created for (null for a texture made outside `create`).
	const RenderDevice* mp_device = nullptr;
	/**
	 * @brief
	 *  Replace the GPU storage by a new one of the given specification; the old one is released once no frame
	 *  uses it any more. The pixels are undefined until the next `setData`.
	 * @param[in] iSpecs Specification of the new storage.
	 */
	virtual void reallocate(const Specification& iSpecs) { m_specification = iSpecs; }

private:
	/**
	 * @brief
	 *  Upload decoded RGBA8 pixels, as cell mipmaps when the texture is a pixel-art atlas.
	 * @param[in] iPixels The pixels.
	 * @param[in] iSize Their size.
	 * @return True when the pixels are in use.
	 */
	auto uploadPixels(std::span<const uint8_t> iPixels, const math::vec2ui& iSize) -> bool;

	/**
	 * @brief
	 *  Swap the pixels for decoded ones (hot reload): fresh GPU storage, the pixel format and the filter mode kept.
	 * @param[in] iDecoded The decoded image (valid).
	 * @return True when the new pixels are in use.
	 */
	auto applyDecoded(const DecodedImage& iDecoded) -> bool;

	/**
	 * @brief
	 *  Upload transcoded levels, cut to those holding whole cells when the texture is a pixel-art atlas.
	 * @param[in] iLevels The levels.
	 * @return True when the levels are in use.
	 */
	auto uploadLevels(TextureLevels iLevels) -> bool;
};

/**
 * @brief
 *  Cube texture: six square faces sampled by a direction (point-light shadows, reflection probes).
 *
 * The specification size is the size of one face. The faces follow the order of the graphics APIs: +X, -X, +Y, -Y,
 * +Z, -Z. `setData` takes the six faces of level 0 one after the other, each level given to `setLevels` holds its six
 * faces the same way; `Framebuffer::copyAttachmentToCube` fills one face of one level from a render target. Sampling
 * clamps to the edges and filters across the faces (nearest for `FilterMode::Nearest`).
 */
class OWL_API TextureCube : public Texture {
public:
	/// Number of faces of a cube.
	static constexpr uint32_t g_faceCount = 6;

	TextureCube(const TextureCube&) = default;

	TextureCube(TextureCube&&) = default;

	/**
	 * @brief
	 *  Default copy assignation.
	 * @return This texture.
	 */
	auto operator=(const TextureCube&) -> TextureCube& = default;

	/**
	 * @brief
	 *  Default move assignation.
	 * @return This texture.
	 */
	auto operator=(TextureCube&&) -> TextureCube& = default;

	~TextureCube() override;

	/**
	 * @brief
	 *  Constructor from specifications.
	 * @param[in] iSpecs The specifications, `size` being the size of one face.
	 */
	explicit TextureCube(const Specification& iSpecs);

	/**
	 * @brief
	 *  Create a cube texture for the active API.
	 * @param[in] iDevice The device the resource is created for.
	 * @param[in] iSpecs The specifications: square face size, `R32F`, `Rgba16F`, `Rgba32F` or `Rgba8`, `levelCount`
	 *  mipmap levels (0 or 1 for a single level).
	 * @return The texture, null for an unsupported specification.
	 */
	static auto create(const RenderDevice& iDevice, const Specification& iSpecs) -> shared<TextureCube>;

	/**
	 * @brief
	 *  Get the size of one face at a mipmap level.
	 * @param[in] iLevel The level.
	 * @return The face size in texels, at least 1.
	 */
	[[nodiscard]] auto getFaceSize(uint32_t iLevel) const -> uint32_t;

	/**
	 * @brief
	 *  Get the number of mipmap levels of the cube.
	 * @return The level count, at least 1.
	 */
	[[nodiscard]] auto getLevelCount() const -> uint32_t;

	/**
	 * @brief
	 *  Check a specification for a cube: square, non-empty, of a format a cube can hold.
	 * @param[in] iSpecs The specifications.
	 * @return True when a cube can be created from it.
	 */
	[[nodiscard]] static auto isValidSpecification(const Specification& iSpecs) -> bool;
};
OWL_DIAG_POP
}// namespace owl::renderer::gpu
