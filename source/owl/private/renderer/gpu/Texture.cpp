/**
 * @file Texture.cpp
 * @author Silmaen
 * @date 12/12/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "renderer/gpu/Texture.h"

#include "app/Application.h"
#include "app/EngineContext.h"
#include "core/Serializer.h"
#include "core/task/Scheduler.h"
#include "data/assets/AssetReference.h"
#include "data/assets/AssetSearchPaths.h"
#include "null/Texture.h"
#include "renderer/AtlasMips.h"
#include "renderer/Renderer.h"
#include "renderer/TextureDecoder.h"
#if OWL_WITH_NATIVE_GPU
#if OWL_WITH_DESKTOP
#include "opengl/Texture.h"
#endif
#include "vulkan/Texture.h"
#endif
#if OWL_WITH_WEBGPU
#include "webgpu/Texture.h"
#endif

#include <algorithm>
#include <bit>
#include <charconv>
#include <cstdint>
#include <format>
#include <fstream>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <system_error>

namespace owl::renderer::gpu {

namespace {

// A cooked texture: its Basis Universal levels transcoded for the active API, uploaded whole.
auto createFromKtx2(const RenderDevice& iDevice, const std::span<const uint8_t> iBytes, const std::string& iName)
		-> shared<Texture2D> {
	auto levels = transcodeKtx2(iBytes, pickKtx2Target(iDevice));
	if (!levels) {
		OWL_CORE_WARN("Texture2D: Cannot read the cooked texture '{}'.", iName)
		return nullptr;
	}
	auto texture =
			Texture2D::create(iDevice, Texture::Specification{.size = levels->size, .format = ImageFormat::Rgba8});
	if (texture == nullptr || !texture->setLevels(*levels))
		return nullptr;
	return texture;
}

// An image file read in memory (pack entry), decoded as `Texture2D(path)` decodes a file.
auto createFromImageBytes(const RenderDevice& iDevice, const std::span<const uint8_t> iBytes, const std::string& iName)
		-> shared<Texture2D> {
	auto decoded = decodeImageBytes(iBytes);
	if (!decoded.valid) {
		OWL_CORE_WARN("Texture2D: Cannot decode the packed image '{}'.", iName)
		return nullptr;
	}
	auto texture = Texture2D::create(iDevice, Texture::Specification{.size = decoded.size, .format = decoded.format});
	if (texture == nullptr)
		return nullptr;
	texture->setData(decoded.pixels.data(), static_cast<uint32_t>(decoded.pixels.size()));
	return texture;
}

void applyImportSettings(Texture2D& ioTexture, const std::string& iName) {
	if (!app::Application::instanced())
		return;
	const auto& registry = app::Application::get().getAssetRegistry();
	if (const auto guid = registry.findGuid(iName); guid) {
		if (const auto entry = registry.find(*guid); entry && entry->meta.texture.nearest)
			ioTexture.setFilterMode(FilterMode::Nearest);
	}
}

}// namespace

Texture::Texture(std::filesystem::path iPath) : m_path{std::move(iPath)} {}

Texture::Texture(const Specification& iSpecs) : m_specification{iSpecs} {}

[[nodiscard]] auto Texture::getSerializeString() const -> std::string {
	if (!m_runtimeReference.empty())
		return m_runtimeReference;
	if (!isLoaded()) {
		return "emp:";
	}
	if (!m_name.empty()) {
		return data::assets::toTextureReference("nam:" + m_name);
	}
	if (!m_path.empty()) {
		// A file inside an asset directory is saved by name so the scene stays portable (packs, other machines).
		if (app::Application::instanced() && m_path.is_absolute()) {
			const auto normalized = m_path.lexically_normal();
			for (const auto& [title, assetsPath]: app::Application::get().getAssetDirectories()) {
				if (const auto rel = normalized.lexically_relative(assetsPath.lexically_normal());
					!rel.empty() && *rel.begin() != "..")
					return data::assets::toTextureReference("nam:" + rel.generic_string());
			}
		}
		return "pat:" + m_path.string();
	}
	return std::format("spec:{}", m_specification.toString());
}

auto Texture::Specification::toString() const -> std::string {
	return std::format("{}:{}:{}:{}", size.x(), size.y(), magic_enum::enum_name(format), generateMips);
}

auto Texture::Specification::fromString(const std::string& iString) -> bool {
	std::stringstream ss(iString);
	std::string token;
	math::vec2ui decodedSize;
	for (uint8_t axis = 0; axis < 2; ++axis) {
		if (!std::getline(ss, token, ':'))
			return false;
		const char* last = token.data() + token.size();
		if (const auto [end, error] = std::from_chars(token.data(), last, decodedSize[axis]);
			error != std::errc{} || end != last)
			return false;
	}
	size = decodedSize;
	std::getline(ss, token, ':');
	format = magic_enum::enum_cast<ImageFormat>(token).value_or(ImageFormat::Rgb8);
	std::getline(ss, token, ':');
	generateMips = token == "true";
	return true;
}

auto Texture::Specification::getMipLevelCount() const -> uint32_t {
	if (levelCount > 0)
		return levelCount;
	if (!generateMips || filterMode != FilterMode::Linear)
		return 1;
	return static_cast<uint32_t>(std::bit_width(std::max({size.x(), size.y(), 1u})));
}

auto Texture::Specification::getPixelSize() const -> uint8_t {
	switch (format) {
		case ImageFormat::Rgb8:
			return 3;
		case ImageFormat::Rgba8:
			return 4;
		case ImageFormat::R8:
			return 1;
		case ImageFormat::Rgba32F:
			return 16;
		case ImageFormat::R32F:
			return 4;
		case ImageFormat::Rgba16F:
			return 8;
		case ImageFormat::Bc7:
		case ImageFormat::Astc4x4:
			return 1;
		case ImageFormat::None:
			return 0;
	}
	return 0;
}

Texture2D::Texture2D(std::filesystem::path iPath) : Texture{std::move(iPath)} {}

Texture2D::Texture2D(const Specification& iSpecs) : Texture{iSpecs} {}

auto Texture2D::create(const RenderDevice& iDevice, const std::filesystem::path& iFile) -> shared<Texture2D> {
	const auto bindDevice = [&iDevice](shared<Texture2D> iTexture) -> shared<Texture2D> {
		if (iTexture)
			iTexture->mp_device = &iDevice;
		return iTexture;
	};
	if (std::error_code error; iFile.is_relative() && !std::filesystem::exists(iFile, error)) {
		// A pack entry (`AssetLibrary::find` in a game) is decoded in memory.
		if (const auto bytes = data::assets::readAssetBytes(iFile); bytes) {
			const auto name = iFile.generic_string();
			auto texture = isKtx2(*bytes) ? createFromKtx2(iDevice, *bytes, name)
										  : createFromImageBytes(iDevice, *bytes, name);
			if (texture != nullptr) {
				texture->m_name = name;
				applyImportSettings(*texture, name);
			}
			return bindDevice(texture);
		}
	}
	const auto api = iDevice.getApi();
	switch (api) {
#if OWL_WITH_WEBGPU
		case RenderAPI::Type::WebGpu:
			{
				if (auto texture = mkShared<webgpu::Texture2D>(iFile); texture->isLoaded())
					return bindDevice(texture);
				OWL_CORE_WARN("Texture: Cannot load '{}' (WebGPU backend).", iFile.string())
				return nullptr;
			}
#else
		case RenderAPI::Type::WebGpu:
#endif
		case RenderAPI::Type::Null:
			{
				if (auto texture = mkShared<null::Texture2D>(iFile); texture->isLoaded())
					return bindDevice(texture);
				OWL_CORE_WARN("Texture: Cannot load '{}' (Null backend).", iFile.string())
				return nullptr;
			}
#if OWL_WITH_NATIVE_GPU
#if OWL_WITH_DESKTOP
		case RenderAPI::Type::OpenGL:
			{
				if (auto texture = mkShared<opengl::Texture2D>(iFile); texture->isLoaded())
					return bindDevice(texture);
				OWL_CORE_WARN("Texture: Cannot load '{}' (OpenGL backend).", iFile.string())
				return nullptr;
			}
#else
		case RenderAPI::Type::OpenGL:
			break;// No OpenGL backend on Android
#endif
		case RenderAPI::Type::Vulkan:
			{
				if (auto texture = mkShared<vulkan::Texture2D>(iFile); texture->isLoaded())
					return bindDevice(texture);
				OWL_CORE_WARN("Texture: Cannot load '{}' (Vulkan backend).", iFile.string())
				return nullptr;
			}
#else
		case RenderAPI::Type::OpenGL:
		case RenderAPI::Type::Vulkan:
			break;// GPU backends not built (no Vulkan nor OpenGL in this build)
#endif
	}

	OWL_CORE_ERROR("Texture: Unknown render API ({}).", static_cast<int>(api))
	return nullptr;
}

auto Texture2D::create(const RenderDevice& iDevice, const Specification& iSpecs) -> shared<Texture2D> {
	const auto bindDevice = [&iDevice](shared<Texture2D> iTexture) -> shared<Texture2D> {
		if (iTexture)
			iTexture->mp_device = &iDevice;
		return iTexture;
	};
	const shared<Texture2D> tex;
	const auto api = iDevice.getApi();
	switch (api) {
#if OWL_WITH_WEBGPU
		case RenderAPI::Type::WebGpu:
			return bindDevice(mkShared<webgpu::Texture2D>(iSpecs));
#else
		case RenderAPI::Type::WebGpu:
#endif
		case RenderAPI::Type::Null:
			return bindDevice(mkShared<null::Texture2D>(iSpecs));
#if OWL_WITH_NATIVE_GPU
#if OWL_WITH_DESKTOP
		case RenderAPI::Type::OpenGL:
			return bindDevice(mkShared<opengl::Texture2D>(iSpecs));
#else
		case RenderAPI::Type::OpenGL:
			break;// No OpenGL backend on Android
#endif
		case RenderAPI::Type::Vulkan:
			return bindDevice(mkShared<vulkan::Texture2D>(iSpecs));
#else
		case RenderAPI::Type::OpenGL:
		case RenderAPI::Type::Vulkan:
			break;// GPU backends not built (no Vulkan nor OpenGL in this build)
#endif
	}

	OWL_CORE_ERROR("Texture: Unknown render API ({}).", static_cast<int>(api))
	return nullptr;
}

namespace {
auto readFileBytes(const std::filesystem::path& iPath) -> std::vector<uint8_t> {
	std::ifstream in(iPath, std::ios::binary | std::ios::ate);
	if (!in) {
		return {};
	}
	const auto size = static_cast<std::streamsize>(in.tellg());
	if (size <= 0) {
		return {};
	}
	in.seekg(0);
	std::vector<uint8_t> bytes(static_cast<size_t>(size));
	in.read(reinterpret_cast<char*>(bytes.data()), size);
	return bytes;
}

struct ResolvedSource {
	std::vector<uint8_t> bytes;///< File contents (already in memory).
	std::filesystem::path path;///< Resolved disk path, empty when the bytes came from a pack.
	std::string name;///< Value of the `nam:` prefix, empty for `pat:`.
};

auto resolveTextureSource(std::string_view iKey, const std::string& iValue) -> ResolvedSource {
	ResolvedSource out;
	if (iKey == "nam:") {
		out.name = iValue;
		if (app::Application::instanced() && app::Application::get().hasPackedAssets()) {
			if (auto data = app::Application::get().loadFromPack(iValue); data) {
				out.bytes = std::move(*data);
				return out;
			}
		}
		if (app::Application::instanced()) {
			const std::filesystem::path name(iValue);
			std::error_code error;
			for (const auto& [title, assetsPath]: app::Application::get().getAssetDirectories()) {
				if (const std::filesystem::path filePath = assetsPath / name;
					std::filesystem::exists(filePath, error)) {
					out.path = filePath;
					out.bytes = readFileBytes(filePath);
					return out;
				}
			}
		}
		out.path = std::filesystem::path(iValue);
		out.bytes = readFileBytes(out.path);
		return out;
	}
	// "pat:"
	out.path = std::filesystem::path(iValue);
	out.bytes = readFileBytes(out.path);
	return out;
}

}// namespace

auto Texture2D::createFromSerialized(const RenderDevice& iDevice, const std::string& iTextureSerializedName)
		-> shared<Texture2D> {
	const auto serialized = data::assets::fromTextureReference(iTextureSerializedName);
	if (serialized.size() < 4)
		return nullptr;
	const auto key = serialized.substr(0, 4);
	const auto val = serialized.substr(4);
	if (key == "emp:")
		return create(iDevice, Specification{.size = {0, 0}, .format = ImageFormat::Rgb8});
	if (key == "nam:") {
		// Check pack first.
		if (app::Application::instanced() && app::Application::get().hasPackedAssets()) {
			if (auto data = app::Application::get().loadFromPack(val); data) {
				if (isKtx2(*data)) {
					auto texture = createFromKtx2(iDevice, *data, val);
					if (texture != nullptr) {
						texture->m_name = val;
						applyImportSettings(*texture, val);
					}
					return texture;
				}
				if (auto texture = createFromImageBytes(iDevice, *data, val); texture != nullptr) {
					texture->m_name = val;
					applyImportSettings(*texture, val);
					return texture;
				}
			}
		}
		// Resolve the asset name through registered asset directories.
		if (app::Application::instanced()) {
			const std::filesystem::path name(val);
			std::error_code error;
			for (const auto& [title, assetsPath]: app::Application::get().getAssetDirectories()) {
				if (const std::filesystem::path filePath = assetsPath / name;
					std::filesystem::exists(filePath, error)) {
					auto texture = create(iDevice, filePath);
					if (texture != nullptr) {
						texture->m_name = val;
						applyImportSettings(*texture, val);
					}
					return texture;
				}
			}
		}
		return create(iDevice, std::filesystem::path(val));
	}
	if (key == "pat:")
		return create(iDevice, std::filesystem::path(val));
	if (key == "siz:") {
		Specification specs;
		if (!specs.fromString(val))
			return nullptr;
		return create(iDevice, specs);
	}
	return nullptr;
}

auto Texture2D::createFromSerializedAsync(const RenderDevice& iDevice, const std::string& iTextureSerializedName,
										  core::task::Scheduler& ioScheduler) -> shared<Texture2D> {
	const auto serialized = data::assets::fromTextureReference(iTextureSerializedName);
	if (serialized.size() < 4) {
		return nullptr;
	}
	const auto key = serialized.substr(0, 4);
	// "emp:" and "siz:" do not carry a decodable image; use the sync factory.
	if (key == "emp:" || key == "siz:") {
		return createFromSerialized(iDevice, serialized);
	}
	if (key != "nam:" && key != "pat:") {
		return nullptr;
	}
	const auto val = serialized.substr(4);

	auto source = resolveTextureSource(key, val);
	if (source.bytes.empty()) {
		// Could not get bytes; fall back to sync path which handles the warning + failure cleanly.
		return createFromSerialized(iDevice, serialized);
	}

	const auto peeked = peekImageSize(source.bytes);
	if (!peeked) {
		return createFromSerialized(iDevice, serialized);
	}

	auto texture = create(iDevice, Specification{.size = *peeked, .format = ImageFormat::Rgba8, .generateMips = false});
	if (!texture) {
		return nullptr;
	}
	if (!source.name.empty()) {
		texture->m_name = source.name;
		applyImportSettings(*texture, source.name);
	}
	if (!source.path.empty()) {
		texture->m_path = source.path;
	}
	texture->m_loadState = LoadState::Pending;

	// Fill the GPU placeholder with opaque white (W * H * 4 bytes = 0xFF).
	const auto byteCount = static_cast<size_t>(peeked->x()) * static_cast<size_t>(peeked->y()) * 4u;
	std::vector<uint8_t> whiteBuffer(byteCount, 0xFFu);
	texture->setData(whiteBuffer.data(), static_cast<uint32_t>(whiteBuffer.size()));

	// Hand off decode work to a worker; termination callback uploads the real pixels on the main thread.
	auto sharedBytes = mkShared<std::vector<uint8_t>>(std::move(source.bytes));
	const weak<Texture2D> weakTex = texture;
	if (isKtx2(*sharedBytes)) {
		auto sharedLevels = mkShared<std::optional<TextureLevels>>();
		ioScheduler.pushTask(core::task::Task{
				[sharedBytes, sharedLevels, target = pickKtx2Target(iDevice)]() -> void {
					*sharedLevels = transcodeKtx2(std::span<const uint8_t>(*sharedBytes), target);
				},
				[weakTex, sharedLevels]() -> void {
					const auto tex = weakTex.lock();
					if (!tex)
						return;
					const bool uploaded = sharedLevels->has_value() && tex->uploadLevels(std::move(**sharedLevels));
					tex->m_loadState = uploaded ? LoadState::Ready : LoadState::Failed;
				},
		});
		return texture;
	}
	auto sharedDecoded = mkShared<DecodedImage>();

	ioScheduler.pushTask(core::task::Task{
			[sharedBytes, sharedDecoded]() -> void {
				*sharedDecoded = decodeImageBytes(std::span<const uint8_t>(*sharedBytes), 4);
			},
			[weakTex, sharedDecoded]() -> void {
				const auto tex = weakTex.lock();
				if (!tex) {
					return;// texture handle was released while the worker ran
				}
				if (!sharedDecoded->valid) {
					tex->m_loadState = LoadState::Failed;
					return;
				}
				tex->m_loadState = tex->uploadPixels(sharedDecoded->pixels, sharedDecoded->size) ? LoadState::Ready
																								 : LoadState::Failed;
			},
	});

	return texture;
}

auto Texture2D::createFromSerializedForDeserialize(const core::Serializer& iNode,
												   const std::string& iTextureSerializedName) -> shared<Texture2D> {
	auto* context = iNode.getEngineContext();
	if (context == nullptr) {
		OWL_CORE_DEBUG("Texture: '{}' not loaded, the component is read outside a scene.", iTextureSerializedName)
		return nullptr;
	}
	return createFromSerializedForDeserialize(context->getRenderer(), iTextureSerializedName);
}

auto Texture2D::createFromSerializedForDeserialize(Renderer& ioRenderer, const std::string& iTextureSerializedName)
		-> shared<Texture2D> {
	auto& renderer = ioRenderer;
	const auto& iDevice = renderer.getDevice();
	const auto serialized = data::assets::fromTextureReference(iTextureSerializedName);
	auto& library = renderer.getTextureLibrary();
	if (library.exists(serialized))
		return library.get(serialized);
	if (!app::Application::instanced())
		return createFromSerialized(iDevice, serialized);
	auto texture = createFromSerializedAsync(iDevice, serialized, app::Application::get().getTaskScheduler());
	if (texture)
		library.add(serialized, texture);
	return texture;
}

auto Texture2D::reloadFromFile() -> bool {
	OWL_PROFILE_FUNCTION()

	if (m_path.empty()) {
		OWL_CORE_WARN("Texture: Cannot reload '{}', it has no file.", getName())
		return false;
	}
	if (m_loadState == LoadState::Pending) {
		OWL_CORE_WARN("Texture: Reload of '{}' skipped, the first load is still running.", m_path.string())
		return false;
	}
	const int channels = m_specification.format == ImageFormat::Rgb8 ? 3 : 4;
	const auto decoded = decodeImageFile(m_path, channels);
	if (!decoded.valid) {
		OWL_CORE_ERROR("Texture: Reload of '{}' failed (unreadable image), the previous pixels stay in use.",
					   m_path.string())
		return false;
	}
	if (!applyDecoded(decoded))
		return false;
	OWL_CORE_DEBUG("Texture: '{}' reloaded ({}x{}).", m_path.string(), m_specification.size.x(),
				   m_specification.size.y())
	return true;
}

auto Texture2D::reloadFromAssets() -> bool {
	OWL_PROFILE_FUNCTION()

	if (m_name.empty()) {
		OWL_CORE_WARN("Texture: Cannot reload a texture without a name from the assets.")
		return false;
	}
	if (m_loadState == LoadState::Pending) {
		OWL_CORE_WARN("Texture: Reload of '{}' skipped, the first load is still running.", m_name)
		return false;
	}
	const auto bytes = data::assets::readAssetBytes(m_name);
	if (!bytes) {
		OWL_CORE_WARN("Texture: Cannot reload '{}', no asset source holds it.", m_name)
		return false;
	}
	const int channels = m_specification.format == ImageFormat::Rgb8 ? 3 : 4;
	const auto decoded = decodeImageBytes(*bytes, channels);
	if (!decoded.valid) {
		OWL_CORE_ERROR("Texture: Reload of '{}' failed (unreadable image), the previous pixels stay in use.", m_name)
		return false;
	}
	if (!applyDecoded(decoded))
		return false;
	OWL_CORE_DEBUG("Texture: '{}' reloaded from the assets ({}x{}).", m_name, m_specification.size.x(),
				   m_specification.size.y())
	return true;
}

auto Texture2D::applyDecoded(const DecodedImage& iDecoded) -> bool {
	if (m_specification.atlasCell.surface() > 0 && iDecoded.format == ImageFormat::Rgba8) {
		if (!uploadPixels(iDecoded.pixels, iDecoded.size))
			return false;
	} else {
		auto specs = m_specification;
		specs.size = iDecoded.size;
		specs.format = iDecoded.format;
		reallocate(specs);
		setData(const_cast<uint8_t*>(iDecoded.pixels.data()), static_cast<uint32_t>(iDecoded.pixels.size()));
	}
	m_loadState = LoadState::Ready;
	return true;
}

auto Texture2D::setPixelArtCells(const math::vec2ui& iCell) -> bool {
	OWL_PROFILE_FUNCTION()

	if (iCell.surface() == 0) {
		OWL_CORE_WARN("Texture: Empty atlas cell given to '{}'.", getName())
		return false;
	}
	m_specification.atlasCell = iCell;
	setFilterMode(FilterMode::PixelArt);
	if (m_loadState == LoadState::Pending)
		return true;
	ResolvedSource source;
	if (!m_path.empty()) {
		source.path = m_path;
		source.bytes = readFileBytes(m_path);
	} else if (!getName().empty()) {
		source = resolveTextureSource("nam:", getName());
	}
	if (source.bytes.empty()) {
		OWL_CORE_WARN("Texture: No source to build the atlas mipmaps of '{}'.", getName())
		return false;
	}
	if (isKtx2(source.bytes)) {
		auto levels =
				transcodeKtx2(source.bytes, mp_device != nullptr ? pickKtx2Target(*mp_device) : ImageFormat::Rgba8);
		if (!levels) {
			OWL_CORE_WARN("Texture: Cannot read the cooked atlas '{}'.", getName())
			return false;
		}
		return uploadLevels(std::move(*levels));
	}
	const auto decoded = decodeImageBytes(source.bytes, 4);
	if (!decoded.valid) {
		OWL_CORE_WARN("Texture: Cannot decode the atlas '{}'.", getName())
		return false;
	}
	return uploadPixels(decoded.pixels, decoded.size);
}

auto Texture2D::uploadPixels(const std::span<const uint8_t> iPixels, const math::vec2ui& iSize) -> bool {
	if (m_specification.atlasCell.surface() == 0) {
		if (iSize != m_specification.size) {
			auto specs = m_specification;
			specs.size = iSize;
			reallocate(specs);
		}
		setData(const_cast<uint8_t*>(iPixels.data()), static_cast<uint32_t>(iPixels.size()));
		return true;
	}
	return setLevels(buildCellMips(iPixels, iSize, m_specification.atlasCell));
}

auto Texture2D::uploadLevels(TextureLevels iLevels) -> bool {
	if (m_specification.atlasCell.surface() > 0) {
		if (iLevels.format == ImageFormat::Rgba8 && !iLevels.levels.empty())
			return setLevels(buildCellMips(iLevels.levels.front(), iLevels.size, m_specification.atlasCell));
		iLevels.levels.resize(std::min<size_t>(iLevels.levels.size(), cellMipLevelCount(m_specification.atlasCell)));
	}
	return setLevels(iLevels);
}

Texture::~Texture() = default;

TextureCube::TextureCube(const Specification& iSpecs) : Texture{iSpecs} {}

TextureCube::~TextureCube() = default;

auto TextureCube::isValidSpecification(const Specification& iSpecs) -> bool {
	if (iSpecs.size.x() == 0 || iSpecs.size.x() != iSpecs.size.y())
		return false;
	switch (iSpecs.format) {
		case ImageFormat::R32F:
		case ImageFormat::Rgba16F:
		case ImageFormat::Rgba32F:
		case ImageFormat::Rgba8:
			return true;
		case ImageFormat::None:
		case ImageFormat::R8:
		case ImageFormat::Rgb8:
		case ImageFormat::Bc7:
		case ImageFormat::Astc4x4:
			return false;
	}
	return false;
}

auto TextureCube::getLevelCount() const -> uint32_t { return std::max(1u, m_specification.levelCount); }

auto TextureCube::getFaceSize(const uint32_t iLevel) const -> uint32_t {
	return std::max(1u, m_specification.size.x() >> iLevel);
}

auto TextureCube::create(const RenderDevice& iDevice, const Specification& iSpecs) -> shared<TextureCube> {
	if (!isValidSpecification(iSpecs)) {
		OWL_CORE_WARN("TextureCube: Cannot create a cube of {}x{} in {}.", iSpecs.size.x(), iSpecs.size.y(),
					  magic_enum::enum_name(iSpecs.format))
		return nullptr;
	}
	const auto api = iDevice.getApi();
	switch (api) {
#if OWL_WITH_WEBGPU
		case RenderAPI::Type::WebGpu:
			return mkShared<webgpu::TextureCube>(iSpecs);
#else
		case RenderAPI::Type::WebGpu:
#endif
		case RenderAPI::Type::Null:
			return mkShared<null::TextureCube>(iSpecs);
#if OWL_WITH_NATIVE_GPU
#if OWL_WITH_DESKTOP
		case RenderAPI::Type::OpenGL:
			return mkShared<opengl::TextureCube>(iSpecs);
#else
		case RenderAPI::Type::OpenGL:
			break;// No OpenGL backend on Android
#endif
		case RenderAPI::Type::Vulkan:
			return mkShared<vulkan::TextureCube>(iSpecs);
#else
		case RenderAPI::Type::OpenGL:
		case RenderAPI::Type::Vulkan:
			break;// GPU backends not built (no Vulkan nor OpenGL in this build)
#endif
	}
	OWL_CORE_ERROR("TextureCube: Unknown render API ({}).", static_cast<int>(api))
	return nullptr;
}

}// namespace owl::renderer::gpu
