/**
 * @file RendererIsometric.cpp
 * @author Silmaen
 * @date 27/06/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "renderer/RendererIsometric.h"

#include "renderer/IsometricObjects.h"
#include "renderer/Renderer.h"
#include "renderer/gpu/DrawData.h"
#include "renderer/gpu/Framebuffer.h"
#include "renderer/gpu/RenderDevice.h"
#include "renderer/gpu/RenderPass.h"
#include "renderer/gpu/RendererDescriptors.h"
#include "renderer/gpu/StorageBuffer.h"
#include "renderer/gpu/UniformBuffer.h"
#include "renderer/utils/Lighting2DState.h"
#include "scene/TilemapAsset.h"
#include "scene/TilemapTerrain.h"
#include "scene/Tileset.h"
#include "scene/component/Tilemap.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace owl::renderer {

auto worldToScreen(const math::vec3& iWorld, const IsometricConfig& iConfig) -> math::vec2 {
	const auto halfW = static_cast<float>(iConfig.tileSize.x()) * 0.5f;
	const auto halfH = static_cast<float>(iConfig.tileSize.y()) * 0.5f;
	return math::vec2{iConfig.origin.x() + (iWorld.x() - iWorld.y()) * halfW,
					  iConfig.origin.y() + (iWorld.x() + iWorld.y()) * halfH - iWorld.z() * iConfig.zStep};
}

auto screenToWorld(const math::vec2& iScreen, const float iWorldZ, const IsometricConfig& iConfig) -> math::vec3 {
	const auto halfW = static_cast<float>(iConfig.tileSize.x()) * 0.5f;
	const auto halfH = static_cast<float>(iConfig.tileSize.y()) * 0.5f;
	const float diff = (iScreen.x() - iConfig.origin.x()) / halfW;
	const float sum = (iScreen.y() - iConfig.origin.y() + iWorldZ * iConfig.zStep) / halfH;
	return math::vec3{(diff + sum) * 0.5f, (sum - diff) * 0.5f, iWorldZ};
}

auto getIsometricPitch(const IsometricConfig& iConfig) -> float {
	const auto width = static_cast<float>(std::max(1u, iConfig.tileSize.x()));
	const float ratio = std::clamp(static_cast<float>(iConfig.tileSize.y()) / width, 0.01f, 0.99f);
	return std::asin(ratio);
}

// ---------------------------------------------------------------- IsometricCamera

IsometricCamera::IsometricCamera() { recalculate(); }

IsometricCamera::IsometricCamera(const IsometricConfig& iConfig) : m_config{iConfig} { recalculate(); }

IsometricCamera::~IsometricCamera() = default;

void IsometricCamera::setConfig(const IsometricConfig& iConfig) {
	m_config = iConfig;
	recalculate();
}

void IsometricCamera::setTarget(const math::vec3& iTarget) {
	m_target = iTarget;
	recalculate();
}

void IsometricCamera::setZoomLevel(const int32_t iLevel) {
	m_zoomLevel = std::clamp(iLevel, minZoomLevel, maxZoomLevel);
	recalculate();
}

auto IsometricCamera::getZoom() const -> float { return std::ldexp(1.f, m_zoomLevel); }

void IsometricCamera::setViewportSize(const math::vec2ui& iSize) {
	if (iSize.x() == 0 || iSize.y() == 0)
		return;
	m_viewportSize = iSize;
	recalculate();
}

void IsometricCamera::pan(const math::vec2& iPixelDelta) {
	const math::vec2 centre{static_cast<float>(m_viewportSize.x()) * 0.5f,
							static_cast<float>(m_viewportSize.y()) * 0.5f};
	setTarget(viewportToWorld(centre - iPixelDelta, m_target.z()));
}

auto IsometricCamera::worldToViewport(const math::vec3& iWorld) const -> math::vec2 {
	const math::vec2 centre{static_cast<float>(m_viewportSize.x()) * 0.5f,
							static_cast<float>(m_viewportSize.y()) * 0.5f};
	const IsometricConfig local{.tileSize = m_config.tileSize, .zStep = m_config.zStep, .origin = {0.f, 0.f}};
	return centre + (worldToScreen(iWorld, local) - worldToScreen(m_target, local)) * getZoom();
}

auto IsometricCamera::viewportToWorld(const math::vec2& iPixel, const float iWorldZ) const -> math::vec3 {
	const math::vec2 centre{static_cast<float>(m_viewportSize.x()) * 0.5f,
							static_cast<float>(m_viewportSize.y()) * 0.5f};
	const IsometricConfig local{.tileSize = m_config.tileSize, .zStep = m_config.zStep, .origin = {0.f, 0.f}};
	const math::vec2 screen = worldToScreen(m_target, local) + (iPixel - centre) / getZoom();
	return screenToWorld(screen, iWorldZ, local);
}

auto IsometricCamera::getViewDepth(const math::vec3& iWorld) const -> float {
	const math::vec4 viewPoint = m_view * math::vec4{iWorld.x(), iWorld.y(), iWorld.z(), 1.f};
	return viewPoint.z();
}

auto IsometricCamera::makeView(const IsometricConfig& iConfig, const math::vec3& iTarget) -> math::mat4 {
	const float pitch = getIsometricPitch(iConfig);
	const float halfW = static_cast<float>(iConfig.tileSize.x()) * 0.5f;
	const float halfH = halfW * std::sin(pitch);
	const float depthPerTile = halfW * std::cos(pitch);
	// Rows: right (x - y), up (-(x + y) and z), towards the viewer (x + y and z); world Y mirrored, Z scaled by zStep.
	math::mat4 view = math::identity<float, 4>();
	view(0, 0) = halfW;
	view(0, 1) = -halfW;
	view(0, 2) = 0.f;
	view(1, 0) = -halfH;
	view(1, 1) = -halfH;
	view(1, 2) = iConfig.zStep;
	view(2, 0) = depthPerTile;
	view(2, 1) = depthPerTile;
	view(2, 2) = iConfig.zStep * std::tan(pitch);
	for (size_t row = 0; row < 3; ++row)
		view(row, 3) = -(view(row, 0) * iTarget.x() + view(row, 1) * iTarget.y() + view(row, 2) * iTarget.z());
	return view;
}

auto IsometricCamera::makeProjection(const math::vec2ui& iViewport, const float iZoom,
									 const CameraOrtho::ClipSpace iClipSpace) -> math::mat4 {
	const float halfWidth = static_cast<float>(std::max(1u, iViewport.x())) * 0.5f / iZoom;
	const float halfHeight = static_cast<float>(std::max(1u, iViewport.y())) * 0.5f / iZoom;
	return CameraOrtho::makeProjection(-halfWidth, halfWidth, -halfHeight, halfHeight, -depthRange, depthRange,
									   iClipSpace);
}

void IsometricCamera::recalculate() {
	m_view = makeView(m_config, m_target);
	m_projection = makeProjection(m_viewportSize, getZoom(), CameraOrtho::getActiveClipSpace());
	m_viewProjection = m_projection * m_view;
}

// ---------------------------------------------------------------- Helpers

inline namespace detail_rendererisometric {

struct DepthKey {
	float depth = 0.f;
	float bias = 0.f;
	uint32_t index = 0;
};

static auto isFarther(const DepthKey& iFirst, const DepthKey& iSecond) -> bool {
	if (iFirst.depth < iSecond.depth || iSecond.depth < iFirst.depth)
		return iFirst.depth < iSecond.depth;
	return iFirst.bias < iSecond.bias;
}

}// namespace detail_rendererisometric

auto getBackToFrontOrder(const IsometricCamera& iCamera, const std::span<const IsometricBillboard> iBillboards)
		-> std::vector<uint32_t> {
	std::vector<DepthKey> keys;
	keys.reserve(iBillboards.size());
	for (uint32_t index = 0; index < iBillboards.size(); ++index) {
		const auto& billboard = iBillboards[index];
		keys.push_back({.depth = iCamera.getViewDepth(billboard.foot), .bias = billboard.depthBias, .index = index});
	}
	std::ranges::stable_sort(keys, isFarther);
	std::vector<uint32_t> order;
	order.reserve(keys.size());
	for (const auto& key: keys) order.push_back(key.index);
	return order;
}

auto packColor(const math::vec4& iColor) -> uint32_t {
	const auto channel = [](const float iValue) -> uint32_t {
		return static_cast<uint32_t>(std::lround(std::clamp(iValue, 0.f, 1.f) * 255.f));
	};
	return channel(iColor.x()) | (channel(iColor.y()) << 8u) | (channel(iColor.z()) << 16u) |
		   (channel(iColor.w()) << 24u);
}

auto getSpriteScreenRect(const IsometricCamera& iCamera, const IsometricSprite& iSprite) -> math::vec4 {
	const float zoom = iCamera.getZoom();
	const math::vec2 foot = iCamera.worldToViewport(iSprite.foot);
	const float width = iSprite.size.x() * zoom;
	const float height = iSprite.size.y() * zoom;
	const float left = foot.x() - iSprite.anchor.x() * width;
	const float bottom = foot.y() + iSprite.anchor.y() * height;
	return {left, bottom - height, left + width, bottom};
}

auto pickIsometricCell(const IsometricCamera& iCamera, const math::vec2& iPixel, const math::vec3& iMapOrigin,
					   const math::vec2ui& iMapSize) -> std::optional<math::vec2ui> {
	const math::vec3 ground = iCamera.viewportToWorld(iPixel, iMapOrigin.z());
	const float cellX = std::floor(ground.x() - iMapOrigin.x());
	const float cellY = std::floor(ground.y() - iMapOrigin.y());
	if (cellX < 0.f || cellY < 0.f || cellX >= static_cast<float>(iMapSize.x()) ||
		cellY >= static_cast<float>(iMapSize.y()))
		return std::nullopt;
	return math::vec2ui{static_cast<uint32_t>(cellX), static_cast<uint32_t>(cellY)};
}

// ---------------------------------------------------------------- RendererIsometric

inline namespace detail_rendererisometric {

constexpr auto g_rendererKey = "RendererIsometric";
constexpr auto g_shaderFolder = "isometric";
constexpr auto g_shaderName = "billboard";
constexpr auto g_spriteShaderName = "sprite";
constexpr auto g_tileShaderName = "tile";
constexpr uint32_t g_maxTextureSlots = 32;
constexpr float g_cutoutAlpha = 0.5f;
constexpr float g_translucentDiscardAlpha = 0.001f;
constexpr uint16_t g_whiteTexture = 0xFFFF;
// Lit draws: albedo slots 0 to 9, their normal companions at +10 and depth companions at +20 (isometric_light.slangh).
constexpr uint32_t g_litAlbedoSlots = 10;
// Slot of the opacity map of a tileset, after the lit albedo, normal and depth slots.
constexpr size_t g_opacitySlot = 30;
// WebGPU samples sixteen textures per stage: a batch has half the slots, the same layout (isometric_light.slangh).
constexpr uint32_t g_webGpuSlotDivisor = 2;

// The slot counts of the active backend: the halves of the constants above on WebGPU.
static auto slotDivisor(const gpu::RenderDevice& iDevice) -> uint32_t {
	return iDevice.getApi() == gpu::RenderAPI::Type::WebGpu ? g_webGpuSlotDivisor : 1;
}
static auto maxTextureSlots(const gpu::RenderDevice& iDevice) -> uint32_t {
	return g_maxTextureSlots / slotDivisor(iDevice);
}
static auto litAlbedoSlots(const gpu::RenderDevice& iDevice) -> uint32_t {
	return g_litAlbedoSlots / slotDivisor(iDevice);
}
static auto opacitySlot(const gpu::RenderDevice& iDevice) -> size_t { return g_opacitySlot / slotDivisor(iDevice); }
// World height of a full texel of a depth atlas (`Z_RANGE` of `tools/iso_atlas`).
constexpr float g_depthAtlasRange = 8.f;

// Mirrored by `BillboardInstance` in `billboard.slang` (std430).
struct GpuInstance {
	math::vec4 foot;
	math::vec4 size;
	std::array<math::vec2, 4> uv;
	math::vec4 color;
	uint32_t texIndex = 0;
	int32_t entityId = -1;
	uint32_t pad0 = 0;
	uint32_t pad1 = 0;
};
static_assert(sizeof(GpuInstance) == 96, "GpuInstance must match the shader std430 layout");

// Mirrored by `IsometricScene` in `billboard.slang`, `sprite.slang` and `tile.slang`.
struct SceneUbo {
	math::mat4 view = math::identity<float, 4>();
	math::mat4 projection = math::identity<float, 4>();
	math::vec4 params{0.f, 0.f, 0.f, 0.f};
	// Tilemap draws only: back corner of the map.
	math::vec4 origin{0.f, 0.f, 0.f, 0.f};
	// Tilemap draws only: sprite size in pixels, depth slope.
	math::vec4 tile{0.f, 0.f, 0.f, 0.f};
	// x: entity id, z: 1 with the tileset opacity map bound (tilemap draws); y: 1 for a linear target; w: padding.
	std::array<int32_t, 4> ids{-1, 0, 0, 0};
	// x: 2D light count; y: 1 when the 2D lighting is on; z: world height of a full depth-atlas texel.
	math::vec4 light{0.f, 0.f, 0.f, 0.f};
	// rgb: linear ambient of the 2D lights.
	math::vec4 ambient{1.f, 1.f, 1.f, 0.f};
};

// Mirrored by `SpriteInstance` in `sprite.slang` (std430).
struct GpuSprite {
	math::vec4 foot;
	math::vec4 sizeAnchor;
	math::vec4 uvRect;
	uint32_t color = 0xFFFFFFFFu;
	uint32_t texIndex = 0;
	int32_t entityId = -1;
	uint32_t pad = 0;
};
static_assert(sizeof(GpuSprite) == 64, "GpuSprite must match the shader std430 layout");

struct Queued {
	GpuInstance gpu;
	uint16_t frameTexture = g_whiteTexture;
};

struct QueuedSprite {
	GpuSprite gpu;
	uint16_t frameTexture = g_whiteTexture;
};

using scene::component::TilemapChunk;
using scene::component::TilemapLayer;

constexpr uint32_t g_chunkCells = TilemapLayer::chunkSize * TilemapLayer::chunkSize;
constexpr uint32_t g_minChunkCapacity = 64;
// A cell holds a terrain tile and an overlay: two instances at most.
constexpr uint32_t g_maxChunkInstances = 2 * g_chunkCells;

// One tile of a chunk, mirrored by the per-instance attributes of `tile.slang`.
struct TileInstance {
	// xy: foot in map space (the front corner of the cell), z: height of the lowest corner, w: depth bias.
	math::vec4 foot;
	// Texture rectangle: u of the left, v of the bottom, u of the right, v of the top.
	math::vec4 uvRect;
};
static_assert(sizeof(TileInstance) == 32, "TileInstance must match the instance layout of tile.slang");

struct ChunkGpu {
	uint64_t generation = 0;
	uint64_t heightGeneration = 0;
	uint32_t instanceCount = 0;
	uint32_t capacity = 0;
	shared<gpu::DrawData> drawData;
};

struct LayerGpu {
	math::vec2ui size{0, 0};
	math::vec2ui chunkGrid{0, 0};
	uint32_t occupiedChunkCount = 0;
	std::vector<ChunkGpu> chunks;
};

struct AssetGpu {
	std::vector<LayerGpu> layers;
	const scene::Tileset* tileset = nullptr;
	uint64_t tilesetSignature = 0;
	uint64_t lastUsedPrepare = 0;
};

struct PendingTilemap {
	const scene::TilemapAsset* asset = nullptr;
	math::vec3 origin{0.f, 0.f, 0.f};
	int entityId = -1;
};

struct InternalState {
	// The renderer owning this state, its engine renderer and its device.
	RendererIsometric* owner = nullptr;
	Renderer* renderer = nullptr;
	gpu::RenderDevice* device = nullptr;
	bool initialized = false;
	shared<gpu::DrawData> opaqueDraw;
	shared<gpu::DrawData> translucentDraw;
	shared<gpu::DrawData> spriteDraw;
	shared<gpu::StorageBuffer> instances;
	shared<gpu::StorageBuffer> spriteInstances;
	shared<gpu::UniformBuffer> sceneUbo;
	shared<gpu::Texture2D> whiteTexture;
	SceneUbo scene;
	IsometricCamera camera;
	float uprightSlope = 0.f;
	float flatSlope = 0.f;
	std::vector<Queued> opaque;
	std::vector<Queued> translucent;
	std::vector<QueuedSprite> sprites;
	std::vector<PendingTilemap> tilemaps;
	std::unordered_map<const scene::TilemapAsset*, AssetGpu> cache;
	std::vector<TileInstance> tileScratch;
	std::vector<uint32_t> quadIndices{0, 1, 2, 2, 3, 0};
	uint64_t prepareIndex = 0;
	RendererIsometric::PrepareStatistics prepareStats;
	std::vector<DepthKey> translucentKeys;
	std::vector<shared<gpu::Texture2D>> frameTextures;
	const gpu::Texture2D* lastTexture = nullptr;
	uint16_t lastFrameTexture = g_whiteTexture;
	std::vector<GpuInstance> batch;
	std::vector<GpuSprite> spriteBatch;
	float snapZoom = 0.f;
	math::vec2 snapOffset{0.f, 0.f};
	std::vector<shared<gpu::Texture2D>> slots;
	std::vector<int32_t> slotOfFrameTexture;
	RendererIsometric::Statistics stats;
	// Normal and depth atlases found beside an albedo atlas (null when absent), by path of the albedo.
	struct Companions {
		shared<gpu::Texture2D> normal;
		shared<gpu::Texture2D> depth;
	};
	std::unordered_map<std::string, Companions> companions;
	// Defaults of an atlas without companions: a null normal and a depth with no coverage.
	shared<gpu::Texture2D> noNormal;
	shared<gpu::Texture2D> noDepth;
	// The slots of a lit draw: albedos, then their normals, then their depths.
	std::vector<shared<gpu::Texture2D>> litSlots;
	bool lit = false;
};


static auto blockId() -> gpu::RendererId {
	static const gpu::RendererId sId = gpu::RendererDescriptors::getId(g_rendererKey);
	return sId;
}

static auto isReady(const InternalState* iData) -> bool { return iData != nullptr && iData->initialized; }

static auto makeDraw(InternalState& ioData, const gpu::PipelineState& iState) -> shared<gpu::DrawData> {
	std::vector<uint32_t> indices{0, 1, 2, 2, 3, 0};
	auto draw = gpu::DrawData::create(*ioData.device);
	draw->init({{"i_CornerIndex", gpu::ShaderDataType::Int}}, g_shaderFolder, indices, g_shaderName, iState);
	constexpr std::array<int32_t, 4> corners{0, 1, 2, 3};
	draw->setVertexData(corners.data(), static_cast<uint32_t>(corners.size() * sizeof(int32_t)));
	return draw;
}

static auto makeSpriteDraw(InternalState& ioData) -> shared<gpu::DrawData> {
	std::vector<uint32_t> indices{0, 1, 2, 2, 3, 0};
	auto draw = gpu::DrawData::create(*ioData.device);
	draw->init({{"i_CornerIndex", gpu::ShaderDataType::Int}}, g_shaderFolder, indices, g_spriteShaderName,
			   {.blendMode = gpu::BlendMode::Opaque, .depthTest = true, .depthWrite = true});
	constexpr std::array<int32_t, 4> corners{0, 1, 2, 3};
	draw->setVertexData(corners.data(), static_cast<uint32_t>(corners.size() * sizeof(int32_t)));
	return draw;
}

static auto frameTextureOf(InternalState& ioData, const shared<gpu::Texture2D>& iTexture) -> uint16_t {
	if (!iTexture)
		return g_whiteTexture;
	auto& state = ioData;
	if (iTexture.get() == state.lastTexture)
		return state.lastFrameTexture;
	const auto it = std::ranges::find(state.frameTextures, iTexture);
	uint16_t index = 0;
	if (it != state.frameTextures.end()) {
		index = static_cast<uint16_t>(it - state.frameTextures.begin());
	} else {
		if (state.frameTextures.size() >= g_whiteTexture)
			return g_whiteTexture;
		index = static_cast<uint16_t>(state.frameTextures.size());
		state.frameTextures.push_back(iTexture);
	}
	state.lastTexture = iTexture.get();
	state.lastFrameTexture = index;
	return index;
}

static void queueSprite(InternalState& ioData, const uint16_t iFrameTexture, const IsometricSprite& iSprite) {
	auto& state = ioData;
	const auto& viewport = state.camera.getViewportSize();
	const math::vec4 rect = getSpriteScreenRect(state.camera, iSprite);
	if (rect.z() < 0.f || rect.x() > static_cast<float>(viewport.x()) || rect.w() < 0.f ||
		rect.y() > static_cast<float>(viewport.y())) {
		++state.stats.culledSpriteCount;
		return;
	}
	QueuedSprite item;
	item.frameTexture = iFrameTexture;
	item.gpu.foot = math::vec4{iSprite.foot.x(), iSprite.foot.y(), iSprite.foot.z(), iSprite.depthBias};
	item.gpu.sizeAnchor = math::vec4{iSprite.size.x(), iSprite.size.y(), iSprite.anchor.x(), iSprite.anchor.y()};
	item.gpu.uvRect = iSprite.uvRect;
	item.gpu.color = iSprite.color;
	item.gpu.entityId = iSprite.entityId;
	state.sprites.push_back(item);
}

static void queue(InternalState& ioData, const IsometricBillboard& iBillboard) {
	auto& state = ioData;
	Queued item;
	item.gpu.foot = math::vec4{iBillboard.foot.x(), iBillboard.foot.y(), iBillboard.foot.z(), iBillboard.depthBias};
	item.gpu.size = math::vec4{iBillboard.size.x(), iBillboard.size.y(),
							   iBillboard.flat ? state.flatSlope : state.uprightSlope, 0.f};
	item.gpu.uv = iBillboard.textureCoords;
	item.gpu.color = iBillboard.color;
	item.gpu.entityId = iBillboard.entityId;
	item.frameTexture = frameTextureOf(ioData, iBillboard.texture);
	if (iBillboard.color.w() < 1.f)
		state.translucent.push_back(item);
	else
		state.opaque.push_back(item);
}

static auto slotCapacity(InternalState& ioData) -> size_t {
	return ioData.lit ? litAlbedoSlots(*ioData.device) : maxTextureSlots(*ioData.device);
}

static auto findCompanion(InternalState& ioData, const std::filesystem::path& iAlbedo, const std::string_view iSuffix)
		-> shared<gpu::Texture2D> {
	const auto candidate =
			iAlbedo.parent_path() / (iAlbedo.stem().string() + std::string{iSuffix} + iAlbedo.extension().string());
	std::error_code error;
	if (!std::filesystem::exists(candidate, error))
		return nullptr;
	return gpu::Texture2D::create(*ioData.device, candidate);
}

static auto companionsOf(InternalState& ioData, const shared<gpu::Texture2D>& iTexture)
		-> const InternalState::Companions& {
	static const InternalState::Companions s_none;
	if (!iTexture || iTexture->getPath().empty())
		return s_none;
	auto& cache = ioData.companions;
	const auto key = iTexture->getPath().string();
	if (const auto found = cache.find(key); found != cache.end())
		return found->second;
	return cache[key] = {.normal = findCompanion(ioData, iTexture->getPath(), "_normal"),
						 .depth = findCompanion(ioData, iTexture->getPath(), "_depth")};
}

// The lighting of the frame (`Scene::applyLighting2D`) into the scene block, its buffers bound to the draw.
static void applyLighting(InternalState& ioData) {
	auto& state = ioData;
	const auto& lighting = utils::getLighting2DState((*ioData.renderer).get2D());
	state.lit = lighting.ambient.w() != 0.f && lighting.lights && lighting.shadows;
	state.scene.light =
			math::vec4{static_cast<float>(lighting.lightCount), state.lit ? 1.f : 0.f, g_depthAtlasRange, 0.f};
	state.scene.ambient = lighting.ambient;
	if (!state.lit)
		return;
	lighting.lights->bind(/*iBinding=*/5u);
	lighting.shadows->bind(/*iBinding=*/6u);
}

// Bind the albedo slots, followed by their companions when the draw is lit.
static void bindSlots(InternalState& ioData, const std::span<const shared<gpu::Texture2D>> iAlbedos,
					  const shared<gpu::Texture2D>& iOpacity = nullptr) {
	auto& state = ioData;
	if (!state.lit && !iOpacity) {
		ioData.device->bindTextures(iAlbedos);
		return;
	}
	auto& slots = state.litSlots;
	if (!state.lit) {
		slots.assign(iAlbedos.begin(), iAlbedos.end());
		slots.resize(opacitySlot(*ioData.device) + 1, state.whiteTexture);
		slots[opacitySlot(*ioData.device)] = iOpacity;
		ioData.device->bindTextures(slots);
		return;
	}
	const size_t albedoSlots = litAlbedoSlots(*ioData.device);
	slots.assign(iOpacity ? opacitySlot(*ioData.device) + 1 : 3 * albedoSlots, nullptr);
	for (size_t index = 0; index < albedoSlots; ++index) {
		const auto& albedo = index < iAlbedos.size() ? iAlbedos[index] : state.whiteTexture;
		const auto& companions = companionsOf(ioData, albedo);
		slots[index] = albedo;
		slots[albedoSlots + index] = companions.normal ? companions.normal : state.noNormal;
		slots[2 * albedoSlots + index] = companions.depth ? companions.depth : state.noDepth;
	}
	if (iOpacity)
		slots[opacitySlot(*ioData.device)] = iOpacity;
	ioData.device->bindTextures(slots);
}

static void resetSlots(InternalState& ioData) {
	auto& state = ioData;
	state.batch.clear();
	state.spriteBatch.clear();
	state.slots.clear();
	state.slots.push_back(state.whiteTexture);
	state.slotOfFrameTexture.assign(state.frameTextures.size(), -1);
}

static void flushBatch(InternalState& ioData, const shared<gpu::DrawData>& iDraw) {
	auto& state = ioData;
	if (state.batch.empty())
		return;
	const auto count = static_cast<uint32_t>(state.batch.size());
	state.scene.ids[1] = gpu::Framebuffer::isLinearTargetBound() ? 1 : 0;
	state.scene.ids[2] = 0;
	state.sceneUbo->setData(&state.scene, sizeof(SceneUbo), 0);
	bindSlots(ioData, state.slots);
	state.instances->setData(state.batch.data(), static_cast<uint32_t>(count * sizeof(GpuInstance)), 0);
	state.instances->bind();
	ioData.device->drawDataInstanced(iDraw, /*iIndexCount=*/6u, count);
	++state.stats.drawCallCount;
	resetSlots(ioData);
}

static void flushSpriteBatch(InternalState& ioData) {
	auto& state = ioData;
	if (state.spriteBatch.empty())
		return;
	const auto count = static_cast<uint32_t>(state.spriteBatch.size());
	state.scene.ids[1] = gpu::Framebuffer::isLinearTargetBound() ? 1 : 0;
	state.scene.ids[2] = 0;
	state.sceneUbo->setData(&state.scene, sizeof(SceneUbo), 0);
	bindSlots(ioData, state.slots);
	state.spriteInstances->setData(state.spriteBatch.data(), static_cast<uint32_t>(count * sizeof(GpuSprite)), 0);
	state.spriteInstances->bind();
	ioData.device->drawDataInstanced(state.spriteDraw, /*iIndexCount=*/6u, count);
	++state.stats.drawCallCount;
	resetSlots(ioData);
}

static void emitSprite(InternalState& ioData, const QueuedSprite& iItem) {
	auto& state = ioData;
	if (state.spriteBatch.size() >= RendererIsometric::maxSpritesPerBatch)
		flushSpriteBatch(ioData);
	uint32_t slot = 0;
	if (iItem.frameTexture != g_whiteTexture) {
		if (state.slotOfFrameTexture[iItem.frameTexture] < 0) {
			if (state.slots.size() >= slotCapacity(ioData))
				flushSpriteBatch(ioData);
			state.slotOfFrameTexture[iItem.frameTexture] = static_cast<int32_t>(state.slots.size());
			state.slots.push_back(state.frameTextures[iItem.frameTexture]);
		}
		slot = static_cast<uint32_t>(state.slotOfFrameTexture[iItem.frameTexture]);
	}
	state.spriteBatch.push_back(iItem.gpu);
	state.spriteBatch.back().texIndex = slot;
}

static void setPassParams(InternalState& ioData, const float iAlpha) {
	auto& state = ioData;
	state.scene.params = math::vec4{iAlpha, state.snapZoom, state.snapOffset.x(), state.snapOffset.y()};
}

static void emit(InternalState& ioData, const Queued& iItem, const shared<gpu::DrawData>& iDraw) {
	auto& state = ioData;
	if (state.batch.size() >= RendererIsometric::maxBillboardsPerBatch)
		flushBatch(ioData, iDraw);
	uint32_t slot = 0;
	if (iItem.frameTexture != g_whiteTexture) {
		if (state.slotOfFrameTexture[iItem.frameTexture] < 0) {
			if (state.slots.size() >= slotCapacity(ioData))
				flushBatch(ioData, iDraw);
			state.slotOfFrameTexture[iItem.frameTexture] = static_cast<int32_t>(state.slots.size());
			state.slots.push_back(state.frameTextures[iItem.frameTexture]);
		}
		slot = static_cast<uint32_t>(state.slotOfFrameTexture[iItem.frameTexture]);
	}
	state.batch.push_back(iItem.gpu);
	state.batch.back().texIndex = slot;
}

static void drawOpaquePass(InternalState& ioData) {
	auto& state = ioData;
	if (state.opaque.empty())
		return;
	setPassParams(ioData, g_cutoutAlpha);
	resetSlots(ioData);
	for (const auto& item: state.opaque) emit(ioData, item, state.opaqueDraw);
	flushBatch(ioData, state.opaqueDraw);
	state.stats.opaqueCount += static_cast<uint32_t>(state.opaque.size());
}

static void drawSpritePass(InternalState& ioData) {
	auto& state = ioData;
	if (state.sprites.empty())
		return;
	setPassParams(ioData, g_cutoutAlpha);
	resetSlots(ioData);
	for (const auto& item: state.sprites) emitSprite(ioData, item);
	flushSpriteBatch(ioData);
	state.stats.spriteCount += static_cast<uint32_t>(state.sprites.size());
}

static void drawTranslucentPass(InternalState& ioData) {
	auto& state = ioData;
	if (state.translucent.empty())
		return;
	auto& keys = state.translucentKeys;
	keys.clear();
	for (uint32_t index = 0; index < state.translucent.size(); ++index) {
		const auto& foot = state.translucent[index].gpu.foot;
		keys.push_back(
				{.depth = state.camera.getViewDepth({foot.x(), foot.y(), foot.z()}), .bias = foot.w(), .index = index});
	}
	std::ranges::stable_sort(keys, isFarther);
	setPassParams(ioData, g_translucentDiscardAlpha);
	resetSlots(ioData);
	for (const auto& key: keys) emit(ioData, state.translucent[key.index], state.translucentDraw);
	flushBatch(ioData, state.translucentDraw);
	state.stats.translucentCount += static_cast<uint32_t>(state.translucent.size());
}

// True when the screen box of a chunk, raised by the tallest sprite, misses the viewport.
static auto isChunkOutside(const IsometricCamera& iCamera, const math::vec3& iOrigin, const math::vec2ui& iFirst,
						   const math::vec2ui& iLast, const float iSpriteHeight) -> bool {
	const auto x0 = static_cast<float>(iFirst.x());
	const auto y0 = static_cast<float>(iFirst.y());
	const auto x1 = static_cast<float>(iLast.x());
	const auto y1 = static_cast<float>(iLast.y());
	const std::array corners{iCamera.worldToViewport(iOrigin + math::vec3{x0, y0, 0.f}),
							 iCamera.worldToViewport(iOrigin + math::vec3{x1, y0, 0.f}),
							 iCamera.worldToViewport(iOrigin + math::vec3{x1, y1, 0.f}),
							 iCamera.worldToViewport(iOrigin + math::vec3{x0, y1, 0.f})};
	const auto [minX, maxX] =
			std::ranges::minmax(corners | std::views::transform([](const math::vec2& iP) -> float { return iP.x(); }));
	const auto [minY, maxY] =
			std::ranges::minmax(corners | std::views::transform([](const math::vec2& iP) -> float { return iP.y(); }));
	const float raise = iSpriteHeight * iCamera.getZoom();
	const auto& viewport = iCamera.getViewportSize();
	return maxX < 0.f || minX > static_cast<float>(viewport.x()) || maxY < 0.f ||
		   minY - raise > static_cast<float>(viewport.y());
}

static auto makeChunkDraw(InternalState& ioData, const uint32_t iCapacity) -> shared<gpu::DrawData> {
	const gpu::BufferLayout vertexLayout{{"i_CornerIndex", gpu::ShaderDataType::Int}};
	const gpu::BufferLayout instanceLayout{{"i_Foot", gpu::ShaderDataType::Float4},
										   {"i_UvRect", gpu::ShaderDataType::Float4}};
	auto draw = gpu::DrawData::create(*ioData.device);
	draw->initInstanced(vertexLayout, instanceLayout, /*iVertexCapacity=*/4u, iCapacity, g_shaderFolder,
						ioData.quadIndices, g_tileShaderName,
						{.blendMode = gpu::BlendMode::Opaque, .depthTest = true, .depthWrite = true});
	constexpr std::array<int32_t, 4> corners{0, 1, 2, 3};
	draw->setVertexData(corners.data(), static_cast<uint32_t>(corners.size() * sizeof(int32_t)));
	ioData.prepareStats.uploadedBytes += corners.size() * sizeof(int32_t);
	return draw;
}

// Everything of a tileset that decides the slope variant and the texture rectangle of a tile.
static auto getTilesetSignature(const scene::Tileset& iTileset) -> uint64_t {
	uint64_t hash = 14695981039346656037ull;
	const auto mix = [&hash](const uint64_t iValue) -> void { hash = (hash ^ iValue) * 1099511628211ull; };
	mix(iTileset.columns);
	mix(iTileset.rows);
	mix(iTileset.tileWidth);
	mix(iTileset.tileHeight);
	mix(iTileset.slopeSets.size());
	for (const auto& set: iTileset.slopeSets) {
		mix(static_cast<uint32_t>(set.id));
		for (const auto tile: set.tiles) mix(static_cast<uint32_t>(tile));
		for (const auto tile: set.foundations) mix(static_cast<uint32_t>(tile));
	}
	return hash;
}

static void collectChunkTiles(const scene::TilemapAsset& iAsset, const TilemapLayer& iLayer, const math::vec2ui& iChunk,
							  const float iLayerBias, std::vector<TileInstance>& oTiles) {
	oTiles.clear();
	const auto* chunk = iLayer.getChunk(iChunk);
	if (chunk == nullptr)
		return;
	const auto& tileset = *iAsset.tileset;
	const auto& size = iLayer.getSize();
	const uint32_t x0 = iChunk.x() * TilemapLayer::chunkSize;
	const uint32_t y0 = iChunk.y() * TilemapLayer::chunkSize;
	const uint32_t x1 = std::min(size.x(), x0 + TilemapLayer::chunkSize);
	const uint32_t y1 = std::min(size.y(), y0 + TilemapLayer::chunkSize);
	constexpr float overlayBias = RendererIsometric::tilemapLayerBias * 0.5f;
	const auto rectOf = [&tileset](const int32_t iTile) -> math::vec4 {
		const auto uv = tileset.getTileUv(static_cast<uint32_t>(iTile));
		return {uv[0].x(), uv[0].y(), uv[2].x(), uv[2].y()};
	};
	for (uint32_t y = y0; y < y1; ++y) {
		const uint32_t row = (y - y0) * TilemapLayer::chunkSize;
		for (uint32_t x = x0; x < x1; ++x) {
			const size_t cell = row + x - x0;
			const uint16_t id = chunk->terrain[cell];
			const uint16_t overlayId = chunk->overlay[cell];
			if (id == TilemapChunk::emptyId && overlayId == TilemapChunk::emptyId)
				continue;
			const uint8_t slope = iAsset.getCellSlope(x, y);
			const float baseZ = static_cast<float>(iAsset.getCellBaseHeight(x, y)) * scene::terrain::heightStep;
			const auto footX = static_cast<float>(x + 1);
			const auto footY = static_cast<float>(y + 1);
			if (id != TilemapChunk::emptyId) {
				const bool foundation = (chunk->flags[cell] & scene::terrain::foundationFlag) != 0;
				oTiles.push_back({.foot = {footX, footY, baseZ, iLayerBias},
								  .uvRect = rectOf(tileset.resolveTile(id, slope, foundation))});
			}
			if (overlayId != TilemapChunk::emptyId) {
				oTiles.push_back({.foot = {footX, footY, baseZ, iLayerBias + overlayBias},
								  .uvRect = rectOf(tileset.resolveTile(overlayId, slope))});
			}
		}
	}
}

static void buildChunk(InternalState& ioData, const scene::TilemapAsset& iAsset, const size_t iLayerIndex,
					   const math::vec2ui& iChunk, ChunkGpu& ioChunk, const bool iLate) {
	auto& tiles = ioData.tileScratch;
	collectChunkTiles(iAsset, iAsset.layers[iLayerIndex], iChunk,
					  static_cast<float>(iLayerIndex) * RendererIsometric::tilemapLayerBias, tiles);
	ioChunk.generation = iAsset.layers[iLayerIndex].getChunkGeneration(iChunk);
	ioChunk.heightGeneration = iAsset.getChunkHeightGeneration(iChunk);
	ioChunk.instanceCount = static_cast<uint32_t>(tiles.size());
	++ioData.prepareStats.builtChunkCount;
	if (iLate)
		++ioData.prepareStats.lateBuiltChunkCount;
	if (tiles.empty()) {
		ioChunk.drawData.reset();
		ioChunk.capacity = 0;
		return;
	}
	if (!ioChunk.drawData || ioChunk.capacity < ioChunk.instanceCount) {
		ioChunk.capacity =
				std::min(g_maxChunkInstances, std::bit_ceil(std::max(ioChunk.instanceCount, g_minChunkCapacity)));
		ioChunk.drawData = makeChunkDraw(ioData, ioChunk.capacity);
	}
	const auto bytes = static_cast<uint32_t>(tiles.size() * sizeof(TileInstance));
	ioChunk.drawData->setInstanceData(tiles.data(), bytes);
	ioData.prepareStats.uploadedBytes += bytes;
}

static void syncLayer(InternalState& ioData, const scene::TilemapAsset& iAsset, const size_t iLayerIndex,
					  LayerGpu& ioLayer, const bool iStale, const bool iLate) {
	const auto& layer = iAsset.layers[iLayerIndex];
	const auto chunkGrid = layer.getChunkGridSize();
	if (ioLayer.size != layer.getSize() || ioLayer.chunkGrid != chunkGrid) {
		ioLayer.chunks.clear();
		ioLayer.chunks.resize(static_cast<size_t>(chunkGrid.x()) * chunkGrid.y());
		ioLayer.size = layer.getSize();
		ioLayer.chunkGrid = chunkGrid;
	}
	ioLayer.occupiedChunkCount = 0;
	for (uint32_t cy = 0; cy < chunkGrid.y(); ++cy) {
		for (uint32_t cx = 0; cx < chunkGrid.x(); ++cx) {
			auto& chunk = ioLayer.chunks[static_cast<size_t>(cy) * chunkGrid.x() + cx];
			if (iStale || chunk.generation != layer.getChunkGeneration({cx, cy}) ||
				chunk.heightGeneration != iAsset.getChunkHeightGeneration({cx, cy}))
				buildChunk(ioData, iAsset, iLayerIndex, {cx, cy}, chunk, iLate);
			if (chunk.instanceCount > 0)
				++ioLayer.occupiedChunkCount;
		}
	}
}

static auto syncAsset(InternalState& ioData, const scene::TilemapAsset& iAsset, const bool iLate) -> AssetGpu& {
	auto& entry = ioData.cache[&iAsset];
	entry.lastUsedPrepare = ioData.prepareIndex;
	if (entry.layers.size() != iAsset.layers.size())
		entry.layers.resize(iAsset.layers.size());
	const uint64_t signature = getTilesetSignature(*iAsset.tileset);
	const bool stale = entry.tileset != iAsset.tileset.get() || entry.tilesetSignature != signature;
	entry.tileset = iAsset.tileset.get();
	entry.tilesetSignature = signature;
	for (size_t i = 0; i < iAsset.layers.size(); ++i) syncLayer(ioData, iAsset, i, entry.layers[i], stale, iLate);
	return entry;
}

static void drawTilemapChunks(InternalState& ioData, const PendingTilemap& iPending, const AssetGpu& iEntry) {
	auto& state = ioData;
	const auto& asset = *iPending.asset;
	const auto& tileset = *asset.tileset;
	const auto& camera = state.camera;
	const auto tileWidth = static_cast<float>(camera.getConfig().tileSize.x());
	const float pixelScale = tileWidth / static_cast<float>(std::max(1u, tileset.tileWidth));
	const float spriteHeight = static_cast<float>(tileset.tileHeight) * pixelScale;
	const float terrainRaise =
			static_cast<float>(asset.getMaxCornerHeight()) * scene::terrain::heightStep * camera.getConfig().zStep;
	state.scene.origin = math::vec4{iPending.origin.x(), iPending.origin.y(), iPending.origin.z(), 0.f};
	state.scene.tile = math::vec4{tileWidth, spriteHeight, state.flatSlope, 0.f};
	state.scene.ids = {iPending.entityId, gpu::Framebuffer::isLinearTargetBound() ? 1 : 0,
					   tileset.opacityTexture ? 1 : 0, 0};
	state.sceneUbo->setData(&state.scene, sizeof(SceneUbo), 0);
	bindSlots(ioData, std::span{&tileset.texture, 1}, tileset.opacityTexture);
	for (size_t index = 0; index < asset.layers.size(); ++index) {
		if (!asset.layers[index].visible)
			continue;
		const auto& layer = iEntry.layers[index];
		if (layer.occupiedChunkCount == 0)
			continue;
		for (uint32_t cy = 0; cy < layer.chunkGrid.y(); ++cy) {
			for (uint32_t cx = 0; cx < layer.chunkGrid.x(); ++cx) {
				const auto& chunk = layer.chunks[static_cast<size_t>(cy) * layer.chunkGrid.x() + cx];
				if (chunk.instanceCount == 0 || !chunk.drawData)
					continue;
				const math::vec2ui first{cx * TilemapLayer::chunkSize, cy * TilemapLayer::chunkSize};
				const math::vec2ui last{std::min(layer.size.x(), first.x() + TilemapLayer::chunkSize),
										std::min(layer.size.y(), first.y() + TilemapLayer::chunkSize)};
				if (isChunkOutside(camera, iPending.origin, first, last, spriteHeight + terrainRaise)) {
					++state.stats.culledChunkCount;
					continue;
				}
				ioData.device->drawDataInstanced(chunk.drawData, /*iIndexCount=*/6u, chunk.instanceCount);
				++state.stats.drawCallCount;
				state.stats.opaqueCount += chunk.instanceCount;
			}
		}
	}
}

static void drawTilePass(InternalState& ioData) {
	auto& state = ioData;
	if (state.tilemaps.empty())
		return;
	setPassParams(ioData, g_cutoutAlpha);
	for (const auto& pending: state.tilemaps)
		drawTilemapChunks(ioData, pending, syncAsset(ioData, *pending.asset, true));
}

}// namespace detail_rendererisometric

struct RendererIsometric::Data : InternalState {};

RendererIsometric::RendererIsometric(Renderer& ioRenderer) : m_renderer{ioRenderer} {}

RendererIsometric::~RendererIsometric() = default;

void RendererIsometric::init() {
	OWL_PROFILE_FUNCTION()

	if (isReady(mp_data.get()))
		return;
	mp_data = mkUniq<Data>();
	mp_data->owner = this;
	mp_data->renderer = &m_renderer;
	mp_data->device = &m_renderer.getDevice();
	const std::array<gpu::BindingDecl, 5> bindings{
			gpu::BindingDecl{.binding = 0,
							 .type = gpu::BindingType::UniformBuffer,
							 .count = 1,
							 .stages = gpu::ShaderStage::VertexFragment},
			gpu::BindingDecl{.binding = 1,
							 .type = gpu::BindingType::CombinedImageSampler,
							 .count = g_maxTextureSlots,
							 .stages = gpu::ShaderStage::Fragment},
			gpu::BindingDecl{.binding = 2,
							 .type = gpu::BindingType::StorageBuffer,
							 .count = 1,
							 .stages = gpu::ShaderStage::Vertex},
			// The 2D lights at the bindings of Renderer2D, which owns them (global binding points on OpenGL).
			gpu::BindingDecl{.binding = 5,
							 .type = gpu::BindingType::StorageBuffer,
							 .count = 1,
							 .stages = gpu::ShaderStage::Fragment},
			gpu::BindingDecl{.binding = 6,
							 .type = gpu::BindingType::StorageBuffer,
							 .count = 1,
							 .stages = gpu::ShaderStage::Fragment},
	};
	gpu::RendererDescriptors::declare(m_renderer.getDevice(), g_rendererKey, bindings);
	const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};

	mp_data->opaqueDraw =
			makeDraw(*mp_data, {.blendMode = gpu::BlendMode::Opaque, .depthTest = true, .depthWrite = true});
	mp_data->translucentDraw =
			makeDraw(*mp_data, {.blendMode = gpu::BlendMode::Alpha, .depthTest = true, .depthWrite = false});
	mp_data->spriteDraw = makeSpriteDraw(*mp_data);
	mp_data->whiteTexture = gpu::Texture2D::create(
			m_renderer.getDevice(), gpu::Texture2D::Specification{.size = {1, 1}, .format = gpu::ImageFormat::Rgba8});
	uint32_t white = 0xffffffff;
	mp_data->whiteTexture->setData(&white, sizeof(uint32_t));
	mp_data->noNormal = gpu::Texture2D::create(
			m_renderer.getDevice(), gpu::Texture2D::Specification{.size = {1, 1}, .format = gpu::ImageFormat::Rgba8});
	uint32_t zero = 0;
	mp_data->noNormal->setData(&zero, sizeof(uint32_t));
	mp_data->noDepth = gpu::Texture2D::create(
			m_renderer.getDevice(), gpu::Texture2D::Specification{.size = {1, 1}, .format = gpu::ImageFormat::Rgba8});
	mp_data->noDepth->setData(&zero, sizeof(uint32_t));
	mp_data->sceneUbo = gpu::UniformBuffer::create(m_renderer.getDevice(), sizeof(SceneUbo), 0, g_rendererKey);
	mp_data->instances = gpu::StorageBuffer::create(m_renderer.getDevice(), maxBillboardsPerBatch * sizeof(GpuInstance),
													2, g_rendererKey);
	mp_data->spriteInstances = gpu::StorageBuffer::create(m_renderer.getDevice(),
														  maxSpritesPerBatch * sizeof(GpuSprite), 2, g_rendererKey);
	mp_data->batch.reserve(maxBillboardsPerBatch);
	mp_data->initialized = true;
}

void RendererIsometric::shutdown() {
	if (!mp_data)
		return;
	mp_data.reset();
	gpu::RendererDescriptors::release(g_rendererKey);
}

void RendererIsometric::beginScene(const IsometricCamera& iCamera) {
	if (!isReady(mp_data.get()))
		return;
	auto& state = *mp_data;
	state.camera = iCamera;
	state.scene.view = iCamera.getView();
	state.scene.projection = iCamera.getProjection();
	const float pitch = getIsometricPitch(iCamera.getConfig());
	state.uprightSlope = std::tan(pitch);
	state.flatSlope = -1.f / std::tan(pitch);
	const float zoom = iCamera.getZoom();
	state.snapZoom = zoom >= 1.f ? zoom : 0.f;
	const auto& viewport = iCamera.getViewportSize();
	state.snapOffset = {static_cast<float>(viewport.x() % 2u) * 0.5f, static_cast<float>(viewport.y() % 2u) * 0.5f};
	state.opaque.clear();
	state.translucent.clear();
	state.sprites.clear();
	state.tilemaps.clear();
	state.frameTextures.clear();
	state.lastTexture = nullptr;
	state.lastFrameTexture = g_whiteTexture;
}

void RendererIsometric::drawBillboard(const IsometricBillboard& iBillboard) {
	if (!isReady(mp_data.get()))
		return;
	queue(*mp_data, iBillboard);
}

void RendererIsometric::drawSprite(const shared<gpu::Texture2D>& iTexture, const IsometricSprite& iSprite) {
	drawSprites(iTexture, std::span{&iSprite, 1});
}

void RendererIsometric::drawSprites(const shared<gpu::Texture2D>& iTexture,
									const std::span<const IsometricSprite> iSprites) {
	if (!isReady(mp_data.get()) || iSprites.empty())
		return;
	auto& state = *mp_data;
	const uint16_t frameTexture = frameTextureOf(*mp_data, iTexture);
	state.sprites.reserve(state.sprites.size() + iSprites.size());
	for (const auto& sprite: iSprites) queueSprite(*mp_data, frameTexture, sprite);
}

void RendererIsometric::drawObject(const IsometricObjectSet& iSet, const IsometricObjectDef& iObject,
								   const math::vec3& iOrigin, const math::vec4& iColor, const int iEntityId) {
	if (!isReady(mp_data.get()) || !iSet.getTexture())
		return;
	const auto& state = *mp_data;
	const auto& texture = iSet.getTexture();
	const math::vec2ui textureSize = texture->getSize();
	if (textureSize.x() == 0 || textureSize.y() == 0)
		return;
	const auto sheetWidth = static_cast<float>(textureSize.x());
	const auto sheetHeight = static_cast<float>(textureSize.y());
	const float scale = static_cast<float>(state.camera.getConfig().tileSize.x()) / iSet.getTileWidth();
	const uint32_t color = packColor(iColor);
	const uint16_t frameTexture = frameTextureOf(*mp_data, texture);
	const float halfU = 0.5f / sheetWidth;
	const float halfV = 0.5f / sheetHeight;
	for (const auto& slice: iObject.slices) {
		const float rectWidth = slice.rect.z();
		const float rectHeight = slice.rect.w();
		queueSprite(*mp_data, frameTexture,
					{.foot = iOrigin + math::vec3{static_cast<float>(slice.cell.x() + 1),
												  static_cast<float>(slice.cell.y() + 1), 0.f},
					 .size = {rectWidth * scale, rectHeight * scale},
					 .anchor = {slice.anchor.x() / rectWidth, 1.f - slice.anchor.y() / rectHeight},
					 .uvRect = {slice.rect.x() / sheetWidth + halfU,
								1.f - (slice.rect.y() + rectHeight) / sheetHeight + halfV,
								(slice.rect.x() + rectWidth) / sheetWidth - halfU,
								1.f - slice.rect.y() / sheetHeight - halfV},
					 .color = color,
					 .depthBias = spriteBias,
					 .entityId = iEntityId});
	}
}

void RendererIsometric::drawTilemap(const scene::TilemapAsset& iAsset, const math::Transform& iWorldTransform,
									const int iEntityId) {
	if (!isReady(mp_data.get()) || !iAsset.tileset || !iAsset.tileset->texture || iAsset.layers.empty())
		return;
	mp_data->tilemaps.push_back({.asset = &iAsset, .origin = iWorldTransform.translation(), .entityId = iEntityId});
}

void RendererIsometric::beginPrepare() {
	if (!isReady(mp_data.get()))
		return;
	++mp_data->prepareIndex;
	mp_data->prepareStats = PrepareStatistics{};
	std::erase_if(mp_data->cache, [this](const auto& iEntry) -> bool {
		return iEntry.second.lastUsedPrepare + cacheEvictionPrepares < mp_data->prepareIndex;
	});
}

void RendererIsometric::prepareTilemap(const scene::TilemapAsset& iAsset) {
	OWL_PROFILE_FUNCTION()

	if (!isReady(mp_data.get()) || iAsset.layers.empty() || !iAsset.tileset)
		return;
	const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};
	syncAsset(*mp_data, iAsset, false);
}

void RendererIsometric::clearCache() {
	if (mp_data)
		mp_data->cache.clear();
}

auto RendererIsometric::getCachedAssetCount() -> size_t { return mp_data ? mp_data->cache.size() : 0; }

auto RendererIsometric::getPrepareStatistics() -> PrepareStatistics {
	return mp_data ? mp_data->prepareStats : PrepareStatistics{};
}

void RendererIsometric::endScene() {
	OWL_PROFILE_FUNCTION()

	if (!isReady(mp_data.get()))
		return;
	auto& state = *mp_data;
	if (state.opaque.empty() && state.translucent.empty() && state.sprites.empty() && state.tilemaps.empty())
		return;
	const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};
	applyLighting(*mp_data);
	if (state.lit) {
		// Companions load before the batch: an upload inside it would close the render pass.
		for (const auto& texture: state.frameTextures) std::ignore = companionsOf(*mp_data, texture);
		for (const auto& pending: state.tilemaps) std::ignore = companionsOf(*mp_data, pending.asset->tileset->texture);
	}
	gpu::beginRenderPass(m_renderer.getDevice());
	drawTilePass(*mp_data);
	drawOpaquePass(*mp_data);
	drawSpritePass(*mp_data);
	drawTranslucentPass(*mp_data);
	state.opaque.clear();
	state.translucent.clear();
	state.sprites.clear();
	state.tilemaps.clear();
}

auto RendererIsometric::getStatistics() -> Statistics { return mp_data ? mp_data->stats : Statistics{}; }

void RendererIsometric::resetStats() {
	if (mp_data)
		mp_data->stats = Statistics{};
}

}// namespace owl::renderer
