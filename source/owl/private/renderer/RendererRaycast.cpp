/**
 * @file RendererRaycast.cpp
 * @author Silmaen
 * @date 04/05/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "renderer/RendererRaycast.h"

#include "math/Transform.h"
#include "math/trigonometry.h"
#include "renderer/CameraOrtho.h"
#include "renderer/ClipSpace.h"
#include "renderer/RaycastProjection.h"
#include "renderer/Renderer.h"
#include "renderer/Renderer2D.h"
#include "renderer/gpu/DrawData.h"
#include "renderer/gpu/Framebuffer.h"
#include "renderer/gpu/RenderDevice.h"
#include "renderer/gpu/RenderPass.h"
#include "renderer/gpu/RendererDescriptors.h"
#include "renderer/gpu/StorageBuffer.h"
#include "renderer/gpu/Texture.h"
#include "renderer/gpu/UniformBuffer.h"
#include "renderer/utils/BitonicSortPass.h"
#include "renderer/utils/RaycastDDAPass.h"
#include "scene/TilemapAsset.h"
#include "scene/Tileset.h"
#include "scene/component/Tilemap.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <limits>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

namespace owl::renderer {

inline namespace detail_rendererraycast {
// Identifier of this renderer's descriptor block, resolved once.
static auto blockId() -> gpu::RendererId {
	static const gpu::RendererId sId = gpu::RendererDescriptors::getId("RendererRaycast");
	return sId;
}

// std140 layout — must match `StripeParams` in `raycast_stripe.slang`.
static auto spriteBlockId() -> gpu::RendererId {
	static const gpu::RendererId sId = gpu::RendererDescriptors::getId("RendererRaycastSprites");
	return sId;
}

static auto depthBlockId() -> gpu::RendererId {
	static const gpu::RendererId sId = gpu::RendererDescriptors::getId("RendererRaycastDepth");
	return sId;
}

// Texture slots of the `raycast_sprite` shader.
constexpr uint32_t g_spriteTextureSlots = 16;

// std140 layout: must match `SpriteParams` in `raycast_sprite.slang`.
struct SpriteParamsUbo {
	math::mat4 viewProjection;
	math::vec4 floats;// (stripePxWidth, numRays, unused, unused)
	uint32_t spriteCount = 0;
	int32_t linearOutput = 0;
	std::array<int32_t, 2> pad{};
};

static_assert(sizeof(SpriteParamsUbo) == 96, "SpriteParamsUbo must match SpriteParams in raycast_sprite.slang.");

// std430 layout: must match `RaycastSprite` in `raycast_sprite.slang`.
struct GpuSprite {
	math::vec4 rect;// Pixel space: left, centre y, right, height.
	math::vec4 uv;// Left, right, bottom, top.
	math::vec4 color;
	float depth = 0.f;
	int32_t textureSlot = 0;
	int32_t entityId = -1;
	// Depth buffer value of the sprite (`raycast::deviceDepth`).
	float deviceDepth = 0.f;
};

static_assert(sizeof(GpuSprite) == 64, "GpuSprite must match RaycastSprite in raycast_sprite.slang.");

// std140 layout: must match `DepthParams` in `raycast_depth.slang`.
struct DepthParamsUbo {
	math::mat4 viewProjection;
};

// std430 layout: must match `DepthSpan` in `raycast_depth.slang`.
struct GpuDepthSpan {
	math::vec4 rect;// Pixel space: centre x, centre y, width, height.
	float depth = 0.f;// Depth buffer value.
	std::array<float, 3> pad{};
};

static_assert(sizeof(GpuDepthSpan) == 32, "GpuDepthSpan must match DepthSpan in raycast_depth.slang.");

struct StripeParamsUbo {
	math::mat4 viewProjection;
	math::vec4 floats;// (viewportY, horizonY, stripePxWidth, yDarken)
	uint32_t numRays;
	uint32_t maxHits;
	int32_t entityId;
	// 1 when the bound framebuffer stores linear colour.
	int32_t linearOutput;
	// x: 1 when the opacity map of the tileset is bound in the second texture slot; yzw: padding to a std140 vec4.
	std::array<int32_t, 4> maps{};
};
static_assert(sizeof(StripeParamsUbo) == 112, "StripeParamsUbo must match shader UBO layout");

// Per-pass state shared between `beginScene`, the `drawTilemap*` calls, and `endScene`.
struct State {
	// The renderer owning this state, its engine renderer and its device.
	RendererRaycast* owner = nullptr;
	Renderer* renderer = nullptr;
	gpu::RenderDevice* device = nullptr;
	// Camera world position (XY plane).
	math::vec2 cameraPos2D{0.f, 0.f};
	// Camera forward direction (XY plane, unit length).
	math::vec2 cameraDir2D{1.f, 0.f};
	// Camera right direction times tan(fov/2) — encodes both FOV and aspect.
	math::vec2 cameraPlane2D{0.f, 1.f};
	// Pixel-space viewProjection cached for the GPU stripe shader.
	math::mat4 viewProjection = math::identity<float, 4>();
	// Render target dimensions in pixels.
	math::vec2ui viewport{1, 1};
	// Current pass configuration.
	RaycastConfig config;
	// Whether `beginScene` has been called without a matching `endScene`.
	bool sceneOpen = false;
	bool backdropEmitted = false;
	std::vector<float> zBufferPerColumn;
	// Cumulative statistics for the current frame (cleared by `resetStats`).
	RendererRaycast::Statistics stats;
	// GPU compute pass running the per-column DDA. SSBOs grow with the largest tilemap / ray count seen.
	uniq<utils::RaycastDDAPass> ddaPass;
	// Stripe-rendering pipeline (GPU path) — UBO + tileset UV SSBO + dedicated DrawData.
	shared<gpu::UniformBuffer> stripeParams;
	shared<gpu::StorageBuffer> tileUvRectsSsbo;
	shared<gpu::DrawData> stripeDrawData;
	std::vector<math::vec4> tileUvRectsCpu;
	// Tileset last seen by `drawTilemapWalls` — skips the meta upload when stable.
	const scene::Tileset* cachedTileset = nullptr;
	// Tilemap data pointer last seen — paired with `cachedTileset` and `cachedLayerIdx`.
	const scene::TilemapAsset* cachedTilemap = nullptr;
	// Layer index last uploaded to the DDA pass.
	size_t cachedLayerIdx = 0;
	// True once the `RendererRaycast` descriptor block has been declared.
	bool descriptorBlockReady = false;
	// GPU sprite path: one instanced draw in the order `spriteSort` gives, occluded per column in the shader.
	shared<gpu::DrawData> spriteDrawData;
	shared<gpu::UniformBuffer> spriteParams;
	shared<gpu::StorageBuffer> spritesSsbo;
	shared<gpu::StorageBuffer> columnDepthsSsbo;
	uniq<utils::BitonicSortPass> spriteSort;
	uint32_t spriteCapacity = 0;
	uint32_t columnCapacity = 0;
	// True once the `RendererRaycastSprites` descriptor block has been declared.
	bool spriteBlockReady = false;
	// Depth pass: the opaque wall stripes of the frame, written to the depth buffer at `endScene`.
	std::vector<GpuDepthSpan> depthSpans;
	shared<gpu::DrawData> depthDrawData;
	shared<gpu::UniformBuffer> depthParams;
	shared<gpu::StorageBuffer> depthSsbo;
	uint32_t depthCapacity = 0;
	// True once the `RendererRaycastDepth` descriptor block has been declared.
	bool depthBlockReady = false;
};


// Side darkening factor applied to walls hit on a Y-cell-edge (gives a cheap "lighting" cue).
constexpr float g_YSideDarken = 0.7f;

// Numerical floor for perpendicular-distance to avoid division by zero on grazing rays.
constexpr float g_MinPerpDist = 1e-4f;

// Column depth without an opaque wall, as written by `raycast_dda.slang`.
constexpr float g_NoWallDepth = 1e30f;

// Squared-length floor used when picking a fallback for degenerate camera vectors.
constexpr float g_DirEpsilonSq = 1e-8f;

// Screen span of a wall stripe: its centre and its height, in pixels.
struct StripeSpan {
	float centerY;
	float height;
};

static auto stripeSpan(const float iViewportY, const float iHorizonY, const float iPerpDist, const float iWallHeight)
		-> StripeSpan {
	const float lineHeightUnit = std::floor((iViewportY / iPerpDist) * 0.5f) * 2.f;
	return {.centerY = iHorizonY + lineHeightUnit * (iWallHeight - 1.f) * 0.5f, .height = lineHeightUnit * iWallHeight};
}

// Record an opaque wall stripe for the depth pass.
static void recordDepth(State& ioData, const float iStripeX, const float iWidth, const StripeSpan& iSpan,
						const float iPerpDist) {
	if (!ioData.depthDrawData)
		return;
	ioData.depthSpans.push_back({.rect = math::vec4{iStripeX, iSpan.centerY, iWidth, iSpan.height},
								 .depth = raycast::deviceDepth(iPerpDist)});
}

static auto pickActiveLayerIndex(const scene::TilemapAsset& iTilemap) -> size_t {
	for (size_t i = 0; i < iTilemap.layers.size(); ++i) {
		const auto& layer = iTilemap.layers[i];
		if (!layer.visible)
			continue;
		if (layer.getSize().x() == 0 || layer.getSize().y() == 0)
			continue;
		return i;
	}
	return iTilemap.layers.size();
}

// Per-call wall-stripe context shared between the GPU and Null-backend CPU paths.
struct WallStripeContext {
	const scene::TilemapAsset& tilemap;
	const scene::Tileset& tileset;
	const shared<gpu::Texture>& atlas;
	const shared<gpu::Texture2D>& opacity;
	uint32_t numRays;
	int maxSteps;
	int entityId;
	size_t layerIdx;
	float stripePxWidth;
	float horizonY;
	math::vec2 camCellPos;
	math::vec2 camCellDir;
	math::vec2 camCellPlane;
	math::vec2 viewport;
};

struct CpuColumnHit {
	int32_t tileIndex;
	float perpDist;
	float wallX;
	float wallHeight;
	int side;
	bool transparent;
};

// One-column CPU DDA — mirrors the GPU `raycast_dda.slang` algorithm so the Null-backend fallback matches.
static auto cpuWalkColumn(const WallStripeContext& iCtx, const uint32_t iCol, std::vector<CpuColumnHit>& ioHits)
		-> void {
	constexpr size_t kMaxTransparentHits = 8;
	const float cameraX = 2.f * (static_cast<float>(iCol) + 0.5f) / static_cast<float>(iCtx.numRays) - 1.f;
	const math::vec2 rayDir{iCtx.camCellDir.x() + iCtx.camCellPlane.x() * cameraX,
							iCtx.camCellDir.y() + iCtx.camCellPlane.y() * cameraX};
	const float deltaX = (std::abs(rayDir.x()) < 1e-6f) ? 1e30f : std::abs(1.f / rayDir.x());
	const float deltaY = (std::abs(rayDir.y()) < 1e-6f) ? 1e30f : std::abs(1.f / rayDir.y());
	int mapX = static_cast<int>(std::floor(iCtx.camCellPos.x()));
	int mapY = static_cast<int>(std::floor(iCtx.camCellPos.y()));
	const int stepX = (rayDir.x() < 0.f) ? -1 : 1;
	const int stepY = (rayDir.y() < 0.f) ? -1 : 1;
	float sideDistX = (rayDir.x() < 0.f) ? (iCtx.camCellPos.x() - static_cast<float>(mapX)) * deltaX
										 : (static_cast<float>(mapX + 1) - iCtx.camCellPos.x()) * deltaX;
	float sideDistY = (rayDir.y() < 0.f) ? (iCtx.camCellPos.y() - static_cast<float>(mapY)) * deltaY
										 : (static_cast<float>(mapY + 1) - iCtx.camCellPos.y()) * deltaY;
	ioHits.clear();
	int side = 0;
	for (int step = 0; step < iCtx.maxSteps; ++step) {
		if (sideDistX < sideDistY) {
			sideDistX += deltaX;
			mapX += stepX;
			side = 0;
		} else {
			sideDistY += deltaY;
			mapY += stepY;
			side = 1;
		}
		const auto layerId = static_cast<uint32_t>(iCtx.layerIdx);
		const auto cellX = static_cast<uint32_t>(mapX);
		const auto cellY = static_cast<uint32_t>(mapY);
		const int32_t cell = iCtx.tilemap.getTile(layerId, cellX, cellY);
		if (cell < 0)
			continue;
		const auto& meta = iCtx.tileset.getTileMeta(static_cast<uint32_t>(cell));
		const float perpDistCells = (side == 0) ? (sideDistX - deltaX) : (sideDistY - deltaY);
		const float perpDistSafe = std::max(perpDistCells, g_MinPerpDist);
		float wallX = (side == 0) ? (iCtx.camCellPos.y() + perpDistSafe * rayDir.y())
								  : (iCtx.camCellPos.x() + perpDistSafe * rayDir.x());
		wallX -= std::floor(wallX);
		if (side == 0 && rayDir.x() > 0.f)
			wallX = 1.f - wallX;
		if (side == 1 && rayDir.y() < 0.f)
			wallX = 1.f - wallX;
		ioHits.push_back({.tileIndex = cell,
						  .perpDist = perpDistSafe,
						  .wallX = wallX,
						  .wallHeight = std::max(0.f, meta.wallHeight),
						  .side = side,
						  .transparent = meta.transparent});
		if (!meta.transparent)
			break;
		if (ioHits.size() >= kMaxTransparentHits)
			break;
	}
}

// Emit one column's CPU-walked stripe stack as Renderer2D drawcalls. Updates stats + the renderer zBuffer.
static auto cpuEmitColumn(State& ioData, const WallStripeContext& iCtx, const uint32_t iCol,
						  const std::vector<CpuColumnHit>& iHits) -> void {
	ioData.stats.stripeCount++;
	if (iHits.empty()) {
		ioData.stats.missCount++;
		return;
	}
	float opaqueDepth = std::numeric_limits<float>::infinity();
	for (const auto& hit: iHits) {
		if (!hit.transparent) {
			opaqueDepth = hit.perpDist;
			break;
		}
	}
	if (iCol < ioData.zBufferPerColumn.size())
		ioData.zBufferPerColumn[iCol] = opaqueDepth;

	const float stripeX = (static_cast<float>(iCol) + 0.5f) * iCtx.stripePxWidth;
	for (const auto& wallHit: std::ranges::reverse_view(iHits)) {
		ioData.stats.hitCount++;
		const auto span = stripeSpan(iCtx.viewport.y(), iCtx.horizonY, wallHit.perpDist, wallHit.wallHeight);
		const float lineHeight = span.height;
		const float screenCenterY = span.centerY;
		if (!wallHit.transparent)
			recordDepth(ioData, stripeX, iCtx.stripePxWidth, span, wallHit.perpDist);
		const auto tileUv = iCtx.tileset.getTileUv(static_cast<uint32_t>(wallHit.tileIndex));
		const float uvLeft = tileUv[0].x();
		const float uvRight = tileUv[1].x();
		const float uvBottom = tileUv[0].y();
		const float uvTop = tileUv[3].y();
		const float uHit = uvLeft + wallHit.wallX * (uvRight - uvLeft);
		math::Transform stripeTr;
		stripeTr.translation() = math::vec3{stripeX, screenCenterY, 0.f};
		stripeTr.scale() = math::vec3{iCtx.stripePxWidth, lineHeight, 1.f};
		const math::vec4 tint = (wallHit.side == 1) ? math::vec4{g_YSideDarken, g_YSideDarken, g_YSideDarken, 1.f}
													: math::vec4{1.f, 1.f, 1.f, 1.f};
		const std::array<math::vec2, 4> stripeUv{
				math::vec2{uHit, uvBottom},
				math::vec2{uHit, uvBottom},
				math::vec2{uHit, uvTop},
				math::vec2{uHit, uvTop},
		};
		(*ioData.renderer)
				.get2D()
				.drawQuad({.transform = stripeTr,
						   .color = tint,
						   .texture = iCtx.atlas,
						   .textureCoords = stripeUv,
						   .entityId = iCtx.entityId});
	}
}

// CPU-side fallback that drives `Renderer2D::drawQuad` emission for every visible column.
static void emitWallStripesCpu(State& ioData, const WallStripeContext& iCtx) {
	thread_local std::vector<CpuColumnHit> hits;
	for (uint32_t col = 0; col < iCtx.numRays; ++col) {
		cpuWalkColumn(iCtx, col, hits);
		cpuEmitColumn(ioData, iCtx, col, hits);
	}
}

// GPU stripe-emission path — consumes `RaycastDDAPass` output via the `raycast_stripe` shader. Returns false on failure.
static auto emitWallStripesGpu(State& ioData, const WallStripeContext& iCtx) -> bool {
	if (!ioData.stripeDrawData || !ioData.stripeParams || !ioData.tileUvRectsSsbo)
		return false;

	(*ioData.renderer).get2D().nextBatch();

	StripeParamsUbo ubo{};
	ubo.viewProjection = ioData.viewProjection;
	ubo.floats = math::vec4{iCtx.viewport.y(), iCtx.horizonY, iCtx.stripePxWidth, g_YSideDarken};
	ubo.numRays = iCtx.numRays;
	ubo.maxHits = utils::RaycastDDAPass::kMaxHitsPerColumn;
	ubo.entityId = iCtx.entityId;
	ubo.linearOutput = gpu::Framebuffer::isLinearTargetBound() ? 1 : 0;
	ubo.maps[0] = iCtx.opacity ? 1 : 0;

	// Column depths (occlusion) and stats from a CPU walk: a read-back of the GPU pass drains the frame.
	thread_local std::vector<CpuColumnHit> hits;
	ioData.zBufferPerColumn.resize(iCtx.numRays);
	for (uint32_t col = 0; col < iCtx.numRays; ++col) {
		cpuWalkColumn(iCtx, col, hits);
		ioData.stats.stripeCount++;
		if (hits.empty())
			ioData.stats.missCount++;
		else
			ioData.stats.hitCount += static_cast<uint32_t>(hits.size());
		const auto opaque =
				std::ranges::find_if(hits, [](const CpuColumnHit& iHit) -> bool { return !iHit.transparent; });
		ioData.zBufferPerColumn[col] = opaque == hits.end() ? g_NoWallDepth : opaque->perpDist;
		const float stripeX = (static_cast<float>(col) + 0.5f) * iCtx.stripePxWidth;
		for (const auto& hit: hits)
			if (!hit.transparent)
				recordDepth(ioData, stripeX, iCtx.stripePxWidth,
							stripeSpan(iCtx.viewport.y(), iCtx.horizonY, hit.perpDist, hit.wallHeight), hit.perpDist);
	}

	const gpu::RendererDescriptors::ScopedActive scoped{*ioData.device, blockId()};
	ioData.stripeParams->setData(&ubo, static_cast<uint32_t>(sizeof(StripeParamsUbo)), 0);
	ioData.stripeParams->bind();

	if (const auto& hitBuf = ioData.ddaPass->getHitCountBuffer())
		hitBuf->bind(/*iBinding=*/2u);
	if (const auto& colBuf = ioData.ddaPass->getColumnHitBuffer())
		colBuf->bind(/*iBinding=*/3u);
	ioData.tileUvRectsSsbo->bind(/*iBinding=*/4u);
	const auto& instances = ioData.ddaPass->getStripeInstanceBuffer();
	const auto& draw = ioData.ddaPass->getStripeDrawBuffer();
	if (!instances || !draw)
		return false;
	instances->bind(/*iBinding=*/7u);

	gpu::beginRenderPass(*ioData.device);
	const auto atlas = std::dynamic_pointer_cast<gpu::Texture2D>(iCtx.atlas);
	const std::array textures{atlas, iCtx.opacity ? iCtx.opacity : atlas};
	ioData.device->bindTextures(textures);

	ioData.device->drawIndexedIndirectAt(ioData.stripeDrawData, draw, 0);
	return true;
}

}// namespace detail_rendererraycast

inline namespace detail_rendererraycast {

static void initSpritePath(State& ioData) {
	if (ioData.device->getApi() == gpu::RenderAPI::Type::Null)
		return;
	const std::array<gpu::BindingDecl, 5> bindings{
			gpu::BindingDecl{.binding = 0,
							 .type = gpu::BindingType::UniformBuffer,
							 .count = 1,
							 .stages = gpu::ShaderStage::VertexFragment},
			gpu::BindingDecl{.binding = 1,
							 .type = gpu::BindingType::CombinedImageSampler,
							 .count = g_spriteTextureSlots,
							 .stages = gpu::ShaderStage::Fragment},
			gpu::BindingDecl{.binding = 2,
							 .type = gpu::BindingType::StorageBuffer,
							 .count = 1,
							 .stages = gpu::ShaderStage::Vertex},
			gpu::BindingDecl{.binding = 3,
							 .type = gpu::BindingType::StorageBuffer,
							 .count = 1,
							 .stages = gpu::ShaderStage::Vertex},
			gpu::BindingDecl{.binding = 4,
							 .type = gpu::BindingType::StorageBuffer,
							 .count = 1,
							 .stages = gpu::ShaderStage::Fragment},
	};
	gpu::RendererDescriptors::declare(*ioData.device, "RendererRaycastSprites", bindings);
	ioData.spriteBlockReady = true;
	const gpu::RendererDescriptors::ScopedActive scoped{*ioData.device, spriteBlockId()};
	ioData.spriteParams = gpu::UniformBuffer::create(*ioData.device, static_cast<uint32_t>(sizeof(SpriteParamsUbo)), 0,
													 "RendererRaycastSprites");
	ioData.spriteDrawData = gpu::DrawData::create(*ioData.device);
	std::vector<uint32_t> indices = {0, 1, 2, 2, 3, 0};
	ioData.spriteDrawData->init({{"i_CornerIndex", gpu::ShaderDataType::Int}}, "raycast_sprite", indices,
								"raycast_sprite",
								{.blendMode = gpu::BlendMode::Alpha, .depthTest = true, .depthWrite = true});
	constexpr std::array<int32_t, 4> corners{0, 1, 2, 3};
	ioData.spriteDrawData->setVertexData(corners.data(), static_cast<uint32_t>(corners.size() * sizeof(int32_t)));
	ioData.spriteSort = mkUniq<utils::BitonicSortPass>();
	ioData.spriteSort->init(*ioData.device);
}

static void initDepthPath(State& ioData) {
	if (ioData.device->getApi() == gpu::RenderAPI::Type::Null)
		return;
	const std::array<gpu::BindingDecl, 2> bindings{
			gpu::BindingDecl{.binding = 0,
							 .type = gpu::BindingType::UniformBuffer,
							 .count = 1,
							 .stages = gpu::ShaderStage::Vertex},
			gpu::BindingDecl{.binding = 2,
							 .type = gpu::BindingType::StorageBuffer,
							 .count = 1,
							 .stages = gpu::ShaderStage::Vertex},
	};
	gpu::RendererDescriptors::declare(*ioData.device, "RendererRaycastDepth", bindings);
	ioData.depthBlockReady = true;
	const gpu::RendererDescriptors::ScopedActive scoped{*ioData.device, depthBlockId()};
	ioData.depthParams = gpu::UniformBuffer::create(*ioData.device, static_cast<uint32_t>(sizeof(DepthParamsUbo)), 0,
													"RendererRaycastDepth");
	ioData.depthDrawData = gpu::DrawData::create(*ioData.device);
	std::vector<uint32_t> indices = {0, 1, 2, 2, 3, 0};
	ioData.depthDrawData->init(
			{{"i_CornerIndex", gpu::ShaderDataType::Int}}, "raycast_depth", indices, "raycast_depth",
			{.blendMode = gpu::BlendMode::Opaque, .depthTest = true, .depthWrite = true, .colorWrite = false});
	constexpr std::array<int32_t, 4> corners{0, 1, 2, 3};
	ioData.depthDrawData->setVertexData(corners.data(), static_cast<uint32_t>(corners.size() * sizeof(int32_t)));
}

// Write the depth of the opaque wall stripes of the frame, for the meshes of the raycast projection drawn after.
static void flushDepth(State& ioData) {
	if (!ioData.depthDrawData || !ioData.depthParams || ioData.depthSpans.empty())
		return;
	const auto count = static_cast<uint32_t>(ioData.depthSpans.size());
	if (count > ioData.depthCapacity || !ioData.depthSsbo) {
		ioData.depthCapacity = std::max(count, std::max(ioData.depthCapacity * 2, 1024u));
		ioData.depthSsbo = gpu::StorageBuffer::create(
				*ioData.device, ioData.depthCapacity * static_cast<uint32_t>(sizeof(GpuDepthSpan)), 2,
				"RendererRaycastDepth");
	}
	if (!ioData.depthSsbo)
		return;
	const gpu::RendererDescriptors::ScopedActive scoped{*ioData.device, depthBlockId()};
	const DepthParamsUbo ubo{.viewProjection = ioData.viewProjection};
	ioData.depthParams->setData(&ubo, static_cast<uint32_t>(sizeof(DepthParamsUbo)), 0);
	ioData.depthParams->bind();
	ioData.depthSsbo->setData(ioData.depthSpans.data(), count * static_cast<uint32_t>(sizeof(GpuDepthSpan)), 0);
	ioData.depthSsbo->bind(2u);
	gpu::beginRenderPass(*ioData.device);
	ioData.device->drawDataInstanced(ioData.depthDrawData, /*iIndexCount=*/6u, count);
	ioData.depthSpans.clear();
}

}// namespace detail_rendererraycast

struct RendererRaycast::Data : State {};

RendererRaycast::RendererRaycast(Renderer& ioRenderer) : m_renderer{ioRenderer} {}

RendererRaycast::~RendererRaycast() = default;

void RendererRaycast::init() {
	if (mp_data) {
		OWL_CORE_WARN("RendererRaycast: Already initiated.")
		mp_data.reset();
	}
	mp_data = mkUniq<Data>();
	mp_data->owner = this;
	mp_data->renderer = &m_renderer;
	mp_data->device = &m_renderer.getDevice();
	mp_data->ddaPass = mkUniq<utils::RaycastDDAPass>();
	mp_data->ddaPass->init(m_renderer.getDevice());

	{
		const std::array<gpu::BindingDecl, 6> bindings{
				gpu::BindingDecl{.binding = 0,
								 .type = gpu::BindingType::UniformBuffer,
								 .count = 1,
								 .stages = gpu::ShaderStage::VertexFragment},
				gpu::BindingDecl{.binding = 1,
								 .type = gpu::BindingType::CombinedImageSampler,
								 .count = 2,
								 .stages = gpu::ShaderStage::Fragment},
				gpu::BindingDecl{.binding = 2,
								 .type = gpu::BindingType::StorageBuffer,
								 .count = 1,
								 .stages = gpu::ShaderStage::Vertex},
				gpu::BindingDecl{.binding = 3,
								 .type = gpu::BindingType::StorageBuffer,
								 .count = 1,
								 .stages = gpu::ShaderStage::Vertex},
				gpu::BindingDecl{.binding = 4,
								 .type = gpu::BindingType::StorageBuffer,
								 .count = 1,
								 .stages = gpu::ShaderStage::Vertex},
				gpu::BindingDecl{.binding = 7,
								 .type = gpu::BindingType::StorageBuffer,
								 .count = 1,
								 .stages = gpu::ShaderStage::Vertex},
		};
		gpu::RendererDescriptors::declare(m_renderer.getDevice(), "RendererRaycast", bindings);
		mp_data->descriptorBlockReady = true;
	}

	const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};

	mp_data->stripeParams = gpu::UniformBuffer::create(
			m_renderer.getDevice(), static_cast<uint32_t>(sizeof(StripeParamsUbo)), 0, "RendererRaycast");
	// Pre-allocated UV table — 4 KiB covers every realistic tileset (columns × rows; typical 8×8 or 16×16).
	constexpr uint32_t kTileUvCapacity = 4096u;
	mp_data->tileUvRectsSsbo = gpu::StorageBuffer::create(
			m_renderer.getDevice(), kTileUvCapacity * static_cast<uint32_t>(sizeof(math::vec4)), 4, "RendererRaycast");
	mp_data->tileUvRectsCpu.reserve(kTileUvCapacity);

	mp_data->stripeDrawData = gpu::DrawData::create(m_renderer.getDevice());
	{
		std::vector<uint32_t> indices = {0, 1, 2, 2, 3, 0};
		mp_data->stripeDrawData->init({{"i_CornerIndex", gpu::ShaderDataType::Int}}, "raycast_stripe", indices,
									  "raycast_stripe", {});
		constexpr std::array<int32_t, 4> corners{0, 1, 2, 3};
		mp_data->stripeDrawData->setVertexData(corners.data(), static_cast<uint32_t>(corners.size() * sizeof(int32_t)));
	}
	initSpritePath(*mp_data);
	initDepthPath(*mp_data);
}

void RendererRaycast::shutdown() {
	if (!mp_data)
		return;
	if (mp_data->ddaPass)
		mp_data->ddaPass->shutdown();
	mp_data->stripeParams.reset();
	mp_data->tileUvRectsSsbo.reset();
	mp_data->stripeDrawData.reset();
	mp_data->tileUvRectsCpu.clear();
	mp_data->tileUvRectsCpu.shrink_to_fit();
	if (mp_data->spriteSort)
		mp_data->spriteSort->shutdown();
	mp_data->spriteDrawData.reset();
	mp_data->spriteParams.reset();
	mp_data->spritesSsbo.reset();
	mp_data->columnDepthsSsbo.reset();
	mp_data->depthDrawData.reset();
	mp_data->depthParams.reset();
	mp_data->depthSsbo.reset();
	const bool wasReady = mp_data->descriptorBlockReady;
	const bool spritesReady = mp_data->spriteBlockReady;
	const bool depthReady = mp_data->depthBlockReady;
	mp_data.reset();
	if (wasReady)
		gpu::RendererDescriptors::release("RendererRaycast");
	if (spritesReady)
		gpu::RendererDescriptors::release("RendererRaycastSprites");
	if (depthReady)
		gpu::RendererDescriptors::release("RendererRaycastDepth");
}

void RendererRaycast::beginScene(const Camera& iCamera, const math::vec2ui& iViewport, const RaycastConfig& iConfig) {
	OWL_PROFILE_FUNCTION()

	if (!mp_data) {
		OWL_CORE_ERROR_ONCE("RendererRaycast: beginScene called before init.")
		return;
	}
	mp_data->viewport = (iViewport.x() == 0 || iViewport.y() == 0) ? math::vec2ui{1, 1} : iViewport;
	mp_data->config = iConfig;
	mp_data->depthSpans.clear();
	// Stripes are pixel-space, like Renderer2D's raycast layer setup — match its ortho instead of the world VP.
	const CameraOrtho ortho(0.f, static_cast<float>(mp_data->viewport.x()), 0.f,
							static_cast<float>(mp_data->viewport.y()));
	mp_data->viewProjection = toDeviceClipSpace(m_renderer.getDevice(), ortho.getViewProjection());

	const math::mat4 invView = inverse(iCamera.getView());
	const math::vec4 worldPos = invView * math::vec4{0.f, 0.f, 0.f, 1.f};
	const math::vec4 worldFwd = invView * math::vec4{0.f, 1.f, 0.f, 0.f};
	const math::vec4 worldRight = invView * math::vec4{1.f, 0.f, 0.f, 0.f};

	mp_data->cameraPos2D = math::vec2{worldPos.x(), worldPos.y()};

	math::vec2 dir2D{worldFwd.x(), worldFwd.y()};
	if (dir2D.normSq() < g_DirEpsilonSq)
		dir2D = math::vec2{0.f, 1.f};
	mp_data->cameraDir2D = dir2D.normalized();

	math::vec2 right2D{worldRight.x(), worldRight.y()};
	if (right2D.normSq() < g_DirEpsilonSq)
		right2D = math::vec2{1.f, 0.f};
	right2D.normalize();

	const float halfFovTan = std::tan(math::radians(iConfig.fovDegrees) * 0.5f);
	mp_data->cameraPlane2D = right2D * halfFovTan;

	mp_data->sceneOpen = true;
	mp_data->backdropEmitted = false;
	const uint32_t numRaysActive = (iConfig.numRays > 0) ? iConfig.numRays : mp_data->viewport.x();
	mp_data->zBufferPerColumn.assign(numRaysActive, std::numeric_limits<float>::infinity());
}

inline namespace detail_rendererraycast {
static auto computeHorizonY(State& ioData) -> float {
	return std::floor(static_cast<float>(ioData.viewport.y()) * 0.5f);
}

static auto computeFogFactor(State& ioData, const float iPerpDist) -> float {
	const float fogStart = ioData.config.fogStart;
	const float fogEnd = ioData.config.fogEnd;
	if (fogEnd <= fogStart)
		return 0.f;
	return std::clamp((iPerpDist - fogStart) / (fogEnd - fogStart), 0.f, 1.f);
}

// Lerp `iColor` toward `ioData.config.fogColor` by `iFogFactor`.
static auto applyFog(State& ioData, const math::vec4& iColor, const float iFogFactor) -> math::vec4 {
	if (iFogFactor <= 0.f)
		return iColor;
	const auto& fog = ioData.config.fogColor;
	const float k = iFogFactor;
	const float inv = 1.f - k;
	return math::vec4{iColor.x() * inv + fog.x() * k, iColor.y() * inv + fog.y() * k, iColor.z() * inv + fog.z() * k,
					  iColor.w()};
}

static void emitTexturedBackdrop(State& ioData) {
	const math::vec2 vp{static_cast<float>(ioData.viewport.x()), static_cast<float>(ioData.viewport.y())};
	const float horizonY = computeHorizonY(ioData);
	const float halfH = std::max(1.f, horizonY);// pixel "height" of the camera above the floor
	const auto& cfg = ioData.config;
	const math::vec2& camPos = ioData.cameraPos2D;
	const math::vec2& camDir = ioData.cameraDir2D;
	const math::vec2& camPlane = ioData.cameraPlane2D;

	// --- Floor scanlines ------------------------------------------------------
	if (cfg.floorTexture && cfg.floorTexture->isLoaded()) {
		for (int row = 0; row < static_cast<int>(horizonY); ++row) {
			const float p = horizonY - static_cast<float>(row) - 0.5f;// pixels below horizon (centre of the row)
			if (p <= 0.f)
				continue;
			const float floorDist = halfH / p;
			if (floorDist > cfg.maxDistance && cfg.maxDistance > 0.f)
				continue;
			// World floor position at the two ends of the visible cone.
			const math::vec2 worldL{camPos.x() + floorDist * (camDir.x() - camPlane.x()),
									camPos.y() + floorDist * (camDir.y() - camPlane.y())};
			const math::vec2 worldR{camPos.x() + floorDist * (camDir.x() + camPlane.x()),
									camPos.y() + floorDist * (camDir.y() + camPlane.y())};
			// Remap each world endpoint into the floor tile's atlas sub-rect.
			const auto& uv = cfg.floorUvRect;
			const float uMin = uv.x();
			const float vMin = uv.y();
			const float uMax = uv.z();
			const float vMax = uv.w();
			const auto worldToUv = [&](const math::vec2& iWorld) -> math::vec2 {
				const float uFrac = iWorld.x() - std::floor(iWorld.x());
				const float vFrac = iWorld.y() - std::floor(iWorld.y());
				return {uMin + uFrac * (uMax - uMin), vMin + vFrac * (vMax - vMin)};
			};
			const math::vec2 uvL = worldToUv(worldL);
			const math::vec2 uvR = worldToUv(worldR);
			math::Transform tr;
			tr.translation() = math::vec3{vp.x() * 0.5f, static_cast<float>(row) + 0.5f, 0.f};
			tr.scale() = math::vec3{vp.x(), 1.f, 1.f};
			const float fogFactor = computeFogFactor(ioData, floorDist);
			const math::vec4 tint = applyFog(ioData, math::vec4{1.f, 1.f, 1.f, 1.f}, fogFactor);
			// Per-vertex UV order = BL, BR, TR, TL (matches `Quad2DData`).
			const std::array<math::vec2, 4> rowUv{uvL, uvR, uvR, uvL};
			(*ioData.renderer)
					.get2D()
					.drawQuad({.transform = tr, .color = tint, .texture = cfg.floorTexture, .textureCoords = rowUv});
			ioData.stats.backdropScanlineCount++;
		}
	} else {
		math::Transform floorTransform;
		floorTransform.translation() = math::vec3{vp.x() * 0.5f, horizonY * 0.5f, 0.f};
		floorTransform.scale() = math::vec3{vp.x(), horizonY, 1.f};
		(*ioData.renderer).get2D().drawQuad({.transform = floorTransform, .color = cfg.floorColor});
	}

	// --- Ceiling scanlines ----------------------------------------------------
	if (cfg.ceilingTexture && cfg.ceilingTexture->isLoaded()) {
		for (int row = static_cast<int>(horizonY); row < static_cast<int>(vp.y()); ++row) {
			const float p = static_cast<float>(row) - horizonY + 0.5f;// pixels above horizon
			if (p <= 0.f)
				continue;
			const float ceilDist = halfH / p;
			if (ceilDist > cfg.maxDistance && cfg.maxDistance > 0.f)
				continue;
			const math::vec2 worldL{camPos.x() + ceilDist * (camDir.x() - camPlane.x()),
									camPos.y() + ceilDist * (camDir.y() - camPlane.y())};
			const math::vec2 worldR{camPos.x() + ceilDist * (camDir.x() + camPlane.x()),
									camPos.y() + ceilDist * (camDir.y() + camPlane.y())};
			const auto& uv = cfg.ceilingUvRect;
			const float uMin = uv.x();
			const float vMin = uv.y();
			const float uMax = uv.z();
			const float vMax = uv.w();
			const auto worldToUv = [&](const math::vec2& iWorld) -> math::vec2 {
				const float uFrac = iWorld.x() - std::floor(iWorld.x());
				const float vFrac = iWorld.y() - std::floor(iWorld.y());
				return {uMin + uFrac * (uMax - uMin), vMin + vFrac * (vMax - vMin)};
			};
			const math::vec2 uvL = worldToUv(worldL);
			const math::vec2 uvR = worldToUv(worldR);
			math::Transform tr;
			tr.translation() = math::vec3{vp.x() * 0.5f, static_cast<float>(row) + 0.5f, 0.f};
			tr.scale() = math::vec3{vp.x(), 1.f, 1.f};
			const float fogFactor = computeFogFactor(ioData, ceilDist);
			const math::vec4 tint = applyFog(ioData, math::vec4{1.f, 1.f, 1.f, 1.f}, fogFactor);
			const std::array<math::vec2, 4> rowUv{uvL, uvR, uvR, uvL};
			(*ioData.renderer)
					.get2D()
					.drawQuad({.transform = tr, .color = tint, .texture = cfg.ceilingTexture, .textureCoords = rowUv});
			ioData.stats.backdropScanlineCount++;
		}
	} else {
		math::Transform skyTransform;
		const float skyHeight = vp.y() - horizonY;
		skyTransform.translation() = math::vec3{vp.x() * 0.5f, horizonY + skyHeight * 0.5f, 0.f};
		skyTransform.scale() = math::vec3{vp.x(), skyHeight, 1.f};
		(*ioData.renderer).get2D().drawQuad({.transform = skyTransform, .color = cfg.ceilingColor});
	}
}

static void emitBackdropIfNeeded(State& ioData) {
	if (ioData.backdropEmitted)
		return;
	emitTexturedBackdrop(ioData);
	ioData.backdropEmitted = true;
}

}// namespace detail_rendererraycast

void RendererRaycast::drawTilemapWalls(const scene::TilemapAsset& iTilemap,
									   [[maybe_unused]] const math::Transform& iTilemapWorldTransform,
									   const int iEntityId) {
	OWL_PROFILE_FUNCTION()

	if (!mp_data || !mp_data->sceneOpen) {
		OWL_CORE_WARN_ONCE("RendererRaycast: drawTilemapWalls called outside beginScene/endScene.")
		return;
	}
	if (!iTilemap.tileset) {
		OWL_CORE_WARN_ONCE("RendererRaycast: The tilemap has no tileset, the walls are skipped.")
		return;
	}
	if (!iTilemap.tileset->texture) {
		OWL_CORE_WARN_ONCE(
				"RendererRaycast: The tileset has no texture, the walls are skipped (asset path not resolved?).")
		return;
	}
	if (iTilemap.width == 0 || iTilemap.height == 0)
		return;
	const size_t layerIdx = pickActiveLayerIndex(iTilemap);
	if (layerIdx >= iTilemap.layers.size()) {
		OWL_CORE_WARN_ONCE("RendererRaycast: The tilemap has no visible non-empty layer, the walls are skipped.")
		return;
	}

	mp_data->stats.drawCalls++;

	emitBackdropIfNeeded(*mp_data);

	const float cellSize = (iTilemap.cellSize > 0.f) ? iTilemap.cellSize : 1.f;
	const float invCellSize = 1.f / cellSize;
	const float halfW = static_cast<float>(iTilemap.width) * 0.5f;
	const float halfH = static_cast<float>(iTilemap.height) * 0.5f;
	const math::vec2 camCellPos{
			mp_data->cameraPos2D.x() * invCellSize + halfW,
			halfH - mp_data->cameraPos2D.y() * invCellSize,
	};
	// Likewise, the ray direction's Y component is negated when expressed in cell space.
	const math::vec2 camCellDir{mp_data->cameraDir2D.x(), -mp_data->cameraDir2D.y()};
	const math::vec2 camCellPlane{mp_data->cameraPlane2D.x(), -mp_data->cameraPlane2D.y()};
	const uint32_t numRays = (mp_data->config.numRays > 0) ? mp_data->config.numRays : mp_data->viewport.x();
	if (numRays == 0)
		return;
	const math::vec2 vp = {static_cast<float>(mp_data->viewport.x()), static_cast<float>(mp_data->viewport.y())};
	const float stripePxWidth = vp.x() / static_cast<float>(numRays);
	const float maxDistCells = std::max(1.f, mp_data->config.maxDistance);
	// DDA needs an integer cell budget large enough to reach maxDistance even on near-axis rays.
	const int maxSteps = static_cast<int>(std::ceil(maxDistCells * 2.f));
	const float horizonY = computeHorizonY(*mp_data);
	const auto& tileset = *iTilemap.tileset;
	const auto& atlasTex = tileset.texture;

	// Cache-miss upload of the tilemap grid + tile metadata + per-tile UV rects (typically once per scene).
	if (mp_data->ddaPass && (&iTilemap != mp_data->cachedTilemap || &tileset != mp_data->cachedTileset ||
							 layerIdx != mp_data->cachedLayerIdx)) {
		thread_local std::vector<int32_t> flatGrid;
		thread_local std::vector<utils::RaycastDDAPass::TileMeta> tileMeta;
		const uint32_t cellCount = iTilemap.width * iTilemap.height;
		flatGrid.resize(cellCount);
		for (uint32_t y = 0; y < iTilemap.height; ++y) {
			for (uint32_t x = 0; x < iTilemap.width; ++x)
				flatGrid[y * iTilemap.width + x] = iTilemap.getTile(static_cast<uint32_t>(layerIdx), x, y);
		}
		const auto& metaTable = tileset.tiles;
		tileMeta.resize(std::max<size_t>(1u, metaTable.size()));
		for (size_t i = 0; i < metaTable.size(); ++i) {
			tileMeta[i].wallHeight = std::max(0.f, metaTable[i].wallHeight);
			tileMeta[i].transparent = metaTable[i].transparent ? 1u : 0u;
		}
		mp_data->ddaPass->update(flatGrid, iTilemap.width, iTilemap.height, tileMeta);

		if (mp_data->tileUvRectsSsbo) {
			const uint32_t tileCount = std::max<uint32_t>(1u, tileset.tileCount());
			mp_data->tileUvRectsCpu.resize(tileCount);
			for (uint32_t i = 0; i < tileCount; ++i) {
				const auto uv = tileset.getTileUv(i);
				mp_data->tileUvRectsCpu[i] = math::vec4{uv[0].x(), uv[0].y(), uv[1].x(), uv[3].y()};
			}
			mp_data->tileUvRectsSsbo->setData(mp_data->tileUvRectsCpu.data(),
											  tileCount * static_cast<uint32_t>(sizeof(math::vec4)), 0);
		}

		mp_data->cachedTilemap = &iTilemap;
		mp_data->cachedTileset = &tileset;
		mp_data->cachedLayerIdx = layerIdx;
	}

	// GPU DDA dispatch — fills hitCount/zBuffer/columnHits SSBOs consumed by the stripe shader on real backends.
	utils::RaycastDDAPass::Params params{};
	params.camCellPos = camCellPos;
	params.camCellDir = camCellDir;
	params.camCellPlane = camCellPlane;
	params.numRays = numRays;
	params.maxSteps = static_cast<uint32_t>(maxSteps);
	params.gridWidth = iTilemap.width;
	params.gridHeight = iTilemap.height;
	params.minPerpDist = g_MinPerpDist;
	mp_data->ddaPass->dispatch(params);

	const WallStripeContext ctx{.tilemap = iTilemap,
								.tileset = tileset,
								.atlas = atlasTex,
								.opacity = tileset.opacityTexture,
								.numRays = numRays,
								.maxSteps = maxSteps,
								.entityId = iEntityId,
								.layerIdx = layerIdx,
								.stripePxWidth = stripePxWidth,
								.horizonY = horizonY,
								.camCellPos = camCellPos,
								.camCellDir = camCellDir,
								.camCellPlane = camCellPlane,
								.viewport = vp};

	const bool isNullBackend = (m_renderer.getDevice().getApi() == gpu::RenderAPI::Type::Null);
	if (!isNullBackend && emitWallStripesGpu(*mp_data, ctx))
		return;
	emitWallStripesCpu(*mp_data, ctx);
}

inline namespace detail_rendererraycast {

// Slab-method intersection result for a single ray against an AABB.
struct SlabHit {
	float perpDist;///< Entry distance along the camera ray (perpendicular-to-plane).
	int side;///< 0 = X slab entered first, 1 = Y slab entered first.
	float wallU;///< Texture U fraction along the hit face (already flipped for Wolf3D convention).
	bool valid;///< False if the ray missed the AABB or the hit is behind the camera.
};

// Run the slab method on one AABB for one ray. Used by both `drawDynamicWalls` and `drawDoors`.
static auto castRayAabb(State& ioData, const math::vec2& iRayDir, float iMinX, float iMaxX, float iMinY, float iMaxY)
		-> SlabHit {
	const float invDx = (std::abs(iRayDir.x()) < 1e-6f) ? std::copysign(1e30f, iRayDir.x() == 0.f ? 1.f : iRayDir.x())
														: 1.f / iRayDir.x();
	const float invDy = (std::abs(iRayDir.y()) < 1e-6f) ? std::copysign(1e30f, iRayDir.y() == 0.f ? 1.f : iRayDir.y())
														: 1.f / iRayDir.y();
	const float tx1 = (iMinX - ioData.cameraPos2D.x()) * invDx;
	const float tx2 = (iMaxX - ioData.cameraPos2D.x()) * invDx;
	const float tEnterX = std::min(tx1, tx2);
	const float tExitX = std::max(tx1, tx2);
	const float ty1 = (iMinY - ioData.cameraPos2D.y()) * invDy;
	const float ty2 = (iMaxY - ioData.cameraPos2D.y()) * invDy;
	const float tEnterY = std::min(ty1, ty2);
	const float tExitY = std::max(ty1, ty2);
	const float tNear = std::max(tEnterX, tEnterY);
	const float tFar = std::min(tExitX, tExitY);
	if (tNear > tFar || tFar < 0.f)
		return {.perpDist = 0.f, .side = 0, .wallU = 0.f, .valid = false};
	const float perpDist = std::max(tNear, g_MinPerpDist);
	const int side = (tEnterX > tEnterY) ? 0 : 1;
	float wallU = 0.f;
	if (side == 0) {
		const float hitY = ioData.cameraPos2D.y() + perpDist * iRayDir.y();
		wallU = (hitY - iMinY) / (iMaxY - iMinY);
		if (iRayDir.x() > 0.f)
			wallU = 1.f - wallU;
	} else {
		const float hitX = ioData.cameraPos2D.x() + perpDist * iRayDir.x();
		wallU = (hitX - iMinX) / (iMaxX - iMinX);
		if (iRayDir.y() < 0.f)
			wallU = 1.f - wallU;
	}
	wallU = std::clamp(wallU, 0.f, 1.f);
	return {.perpDist = perpDist, .side = side, .wallU = wallU, .valid = true};
}

static void emitStripe(State& ioData, uint32_t iCol, float iStripeX, float iStripePxWidth, float iHorizonY,
					   const math::vec2& iVp, float iPerpDist, int iSide, float iWallU, float iWallHeight,
					   const shared<gpu::Texture>& iTexture, const math::vec4& iUvRect, const math::vec4& iTint,
					   int iEntityId) {
	const auto span = stripeSpan(iVp.y(), iHorizonY, iPerpDist, iWallHeight);
	const float lineHeight = span.height;
	const float screenCenterY = span.centerY;
	recordDepth(ioData, iStripeX, iStripePxWidth, span, iPerpDist);
	const auto texSize = iTexture->getSize();
	const float halfU = texSize.x() > 0 ? 0.5f / static_cast<float>(texSize.x()) : 0.f;
	const float halfV = texSize.y() > 0 ? 0.5f / static_cast<float>(texSize.y()) : 0.f;
	const float subUMin = iUvRect.x() + halfU;
	const float subUMax = iUvRect.z() - halfU;
	const float subVMin = iUvRect.y() + halfV;
	const float subVMax = iUvRect.w() - halfV;
	const float clampedLocalU = std::clamp(iWallU, 0.f, 1.f);
	const float uHit = subUMin + clampedLocalU * (subUMax - subUMin);
	const float vBottom = subVMin;
	const float vTop = subVMax;
	math::Transform stripeTr;
	stripeTr.translation() = math::vec3{iStripeX, screenCenterY, 0.f};
	stripeTr.scale() = math::vec3{iStripePxWidth, lineHeight, 1.f};
	math::vec4 tint = iTint;
	if (iSide == 1) {
		tint.x() *= g_YSideDarken;
		tint.y() *= g_YSideDarken;
		tint.z() *= g_YSideDarken;
	}
	tint = applyFog(ioData, tint, computeFogFactor(ioData, iPerpDist));
	const std::array<math::vec2, 4> stripeUv{
			math::vec2{uHit, vBottom},
			math::vec2{uHit, vBottom},
			math::vec2{uHit, vTop},
			math::vec2{uHit, vTop},
	};
	(*ioData.renderer)
			.get2D()
			.drawQuad({.transform = stripeTr,
					   .color = tint,
					   .texture = iTexture,
					   .textureCoords = stripeUv,
					   .entityId = iEntityId});
	if (iCol < ioData.zBufferPerColumn.size())
		ioData.zBufferPerColumn[iCol] = iPerpDist;
}

}// namespace detail_rendererraycast

void RendererRaycast::drawDynamicWalls(std::span<const RaycastDynamicWallData> iWalls) {
	OWL_PROFILE_FUNCTION()

	if (!mp_data || !mp_data->sceneOpen) {
		OWL_CORE_WARN_ONCE("RendererRaycast: drawDynamicWalls called outside beginScene/endScene.")
		return;
	}
	if (iWalls.empty())
		return;
	emitBackdropIfNeeded(*mp_data);

	const math::vec2 vp{static_cast<float>(mp_data->viewport.x()), static_cast<float>(mp_data->viewport.y())};
	const uint32_t numRays = (mp_data->config.numRays > 0) ? mp_data->config.numRays : mp_data->viewport.x();
	if (numRays == 0)
		return;
	const float stripePxWidth = vp.x() / static_cast<float>(numRays);
	const float horizonY = computeHorizonY(*mp_data);
	const float maxDistance = std::max(1.f, mp_data->config.maxDistance);
	const math::vec2& dir = mp_data->cameraDir2D;
	const math::vec2& plane = mp_data->cameraPlane2D;

	for (const auto& wall: iWalls) {
		if (!wall.texture)
			continue;
		const float halfX = std::max(1e-4f, wall.halfExtent.x());
		const float halfY = std::max(1e-4f, wall.halfExtent.y());
		const float minX = wall.worldCenter.x() - halfX;
		const float maxX = wall.worldCenter.x() + halfX;
		const float minY = wall.worldCenter.y() - halfY;
		const float maxY = wall.worldCenter.y() + halfY;
		const float wallHeightScale = std::max(0.f, wall.wallHeight);
		bool wallEmittedAny = false;
		for (uint32_t col = 0; col < numRays; ++col) {
			const float cameraX = 2.f * (static_cast<float>(col) + 0.5f) / static_cast<float>(numRays) - 1.f;
			const math::vec2 rayDir{dir.x() + plane.x() * cameraX, dir.y() + plane.y() * cameraX};
			const auto hit = castRayAabb(*mp_data, rayDir, minX, maxX, minY, maxY);
			if (!hit.valid)
				continue;
			if (hit.perpDist > maxDistance)
				continue;
			const float currentZ = (col < mp_data->zBufferPerColumn.size()) ? mp_data->zBufferPerColumn[col]
																			: std::numeric_limits<float>::infinity();
			if (hit.perpDist >= currentZ)
				continue;
			const float stripeX = (static_cast<float>(col) + 0.5f) * stripePxWidth;
			emitStripe(*mp_data, col, stripeX, stripePxWidth, horizonY, vp, hit.perpDist, hit.side, hit.wallU,
					   wallHeightScale, wall.texture, wall.uvRect, wall.tint, wall.entityId);
			mp_data->stats.dynamicWallStripeCount++;
			wallEmittedAny = true;
		}
		if (wallEmittedAny)
			mp_data->stats.dynamicWallCount++;
	}
}

inline namespace detail_rendererraycast {

struct DoorGeom {
	float cellMinX;///< Cube left edge in world cells.
	float cellMaxX;///< Cube right edge.
	float cellMinY;///< Cube bottom edge.
	float cellMaxY;///< Cube top edge.
	float plateAlongSlide;///< Plate position along the slide axis (signed, cell units).
	float slideSign;///< +1 (N or E opening) / −1 (S or W opening).
	bool slideAlongY;///< True for N/S openings (plate normal along X), false for E/W.
};

// Cube-AABB intersection result reused inside `drawDoors` — holds entry / exit / exit-axis.
struct CubeHit {
	float tNear;///< Entry distance (cells, perp-to-plane).
	float tFar;///< Exit distance.
	float invDx;///< Cached `1 / rayDir.x` (clamped on degenerate rays).
	float invDy;///< Cached `1 / rayDir.y`.
	int exitAxis;///< 0 if X-slab closes first, 1 if Y-slab closes first.
	bool valid;///< False when the ray misses the cube or the exit is behind the camera.
};

static auto castCubeAabb(State& ioData, const math::vec2& iRayDir, const DoorGeom& iGeom) -> CubeHit {
	const float invDx = (std::abs(iRayDir.x()) < 1e-6f) ? std::copysign(1e30f, iRayDir.x() == 0.f ? 1.f : iRayDir.x())
														: 1.f / iRayDir.x();
	const float invDy = (std::abs(iRayDir.y()) < 1e-6f) ? std::copysign(1e30f, iRayDir.y() == 0.f ? 1.f : iRayDir.y())
														: 1.f / iRayDir.y();
	const float tx1 = (iGeom.cellMinX - ioData.cameraPos2D.x()) * invDx;
	const float tx2 = (iGeom.cellMaxX - ioData.cameraPos2D.x()) * invDx;
	const float tExitX = std::max(tx1, tx2);
	const float ty1 = (iGeom.cellMinY - ioData.cameraPos2D.y()) * invDy;
	const float ty2 = (iGeom.cellMaxY - ioData.cameraPos2D.y()) * invDy;
	const float tExitY = std::max(ty1, ty2);
	const float tNear = std::max(std::min(tx1, tx2), std::min(ty1, ty2));
	const float tFar = std::min(tExitX, tExitY);
	const bool valid = (tNear <= tFar) && (tFar >= 0.f);
	const int exitAxis = (tExitX < tExitY) ? 0 : 1;
	return {.tNear = tNear, .tFar = tFar, .invDx = invDx, .invDy = invDy, .exitAxis = exitAxis, .valid = valid};
}

// Plate intersection result emitted by `tryPlateHit`.
struct PlateHit {
	float t;///< Distance along the ray (cells, perp-to-plane).
	float pixelU;///< 0 at min-axis edge of the plate, 1 at max-axis edge.
	bool valid;
};

static auto tryPlateHit(State& ioData, const math::vec2& iRayDir, const DoorGeom& iGeom, const CubeHit& iCube,
						const RaycastDoorData& iDoor) -> PlateHit {
	if (!iDoor.faceTexture)
		return {.t = 0.f, .pixelU = 0.f, .valid = false};
	if (iGeom.slideAlongY) {
		// N/S opening: plate at x = cx, extends along Y.
		if (std::abs(iRayDir.x()) <= 1e-6f)
			return {.t = 0.f, .pixelU = 0.f, .valid = false};
		const float t = (iDoor.cellCenter.x() - ioData.cameraPos2D.x()) * iCube.invDx;
		if (t < iCube.tNear || t > iCube.tFar || t <= 0.f)
			return {.t = 0.f, .pixelU = 0.f, .valid = false};
		const float hitY = ioData.cameraPos2D.y() + t * iRayDir.y();
		const float plateCenterY = iDoor.cellCenter.y() + iGeom.plateAlongSlide;
		const float plateMinY = plateCenterY - 0.5f;
		const float plateMaxY = plateCenterY + 0.5f;
		if (hitY < plateMinY || hitY > plateMaxY)
			return {.t = 0.f, .pixelU = 0.f, .valid = false};
		return {.t = std::max(t, g_MinPerpDist), .pixelU = std::clamp(hitY - plateMinY, 0.f, 1.f), .valid = true};
	}
	// E/W opening: plate at y = cy, extends along X.
	if (std::abs(iRayDir.y()) <= 1e-6f)
		return {.t = 0.f, .pixelU = 0.f, .valid = false};
	const float t = (iDoor.cellCenter.y() - ioData.cameraPos2D.y()) * iCube.invDy;
	if (t < iCube.tNear || t > iCube.tFar || t <= 0.f)
		return {.t = 0.f, .pixelU = 0.f, .valid = false};
	const float hitX = ioData.cameraPos2D.x() + t * iRayDir.x();
	const float plateCenterX = iDoor.cellCenter.x() + iGeom.plateAlongSlide;
	const float plateMinX = plateCenterX - 0.5f;
	const float plateMaxX = plateCenterX + 0.5f;
	if (hitX < plateMinX || hitX > plateMaxX)
		return {.t = 0.f, .pixelU = 0.f, .valid = false};
	return {.t = std::max(t, g_MinPerpDist), .pixelU = std::clamp(hitX - plateMinX, 0.f, 1.f), .valid = true};
}

// Lateral intersection result emitted by `tryLateralHit`.
struct LateralHit {
	float t;
	float wallU;
	int side;
	bool valid;
};

static auto tryLateralHit(State& ioData, const math::vec2& iRayDir, const DoorGeom& iGeom, const CubeHit& iCube,
						  const RaycastDoorData& iDoor) -> LateralHit {
	if (!iDoor.lateralTexture || iCube.tFar <= 0.f)
		return {.t = 0.f, .wallU = 0.f, .side = 0, .valid = false};
	const bool exitOnSlideAxis = iGeom.slideAlongY ? (iCube.exitAxis == 1) : (iCube.exitAxis == 0);
	if (!exitOnSlideAxis)
		return {.t = 0.f, .wallU = 0.f, .side = 0, .valid = false};
	constexpr float kLateralDepthBias = 1e-3f;
	const float t = std::max(g_MinPerpDist, iCube.tFar - kLateralDepthBias);
	float wallU = 0.f;
	int side = 0;
	if (iGeom.slideAlongY) {
		const float hitX = ioData.cameraPos2D.x() + iCube.tFar * iRayDir.x();
		wallU = hitX - iGeom.cellMinX;
		side = 1;// match standard Y-slab darkening
		if (iRayDir.y() < 0.f)
			wallU = 1.f - wallU;
	} else {
		const float hitY = ioData.cameraPos2D.y() + iCube.tFar * iRayDir.y();
		wallU = hitY - iGeom.cellMinY;
		side = 0;
		if (iRayDir.x() > 0.f)
			wallU = 1.f - wallU;
	}
	return {.t = t, .wallU = std::clamp(wallU, 0.f, 1.f), .side = side, .valid = true};
}

// Common per-column input bundle for the door render loop.
struct DoorColumnCtx {
	math::vec2 rayDir;
	float currentZ;
	float maxDistance;
};

static auto renderDoorColumn(State& ioData, uint32_t iCol, float iStripeX, float iStripePxWidth, float iHorizonY,
							 const math::vec2& iVp, float iWallHeightScale, const DoorGeom& iGeom,
							 const PlateHit& iPlate, const LateralHit& iLateral, const DoorColumnCtx& iCtx,
							 const RaycastDoorData& iDoor) -> bool {
	float bestT = std::numeric_limits<float>::infinity();
	float bestU = 0.f;
	int bestSide = 0;
	const shared<gpu::Texture>* bestTex = nullptr;
	const math::vec4* bestUvRect = nullptr;
	if (iPlate.valid && iPlate.t < iCtx.currentZ && iPlate.t <= iCtx.maxDistance) {
		bestT = iPlate.t;
		float u = iPlate.pixelU;
		if (iGeom.slideSign < 0.f)
			u = 1.f - u;
		bestU = std::clamp(u, 0.f, 1.f);
		bestSide = iGeom.slideAlongY ? 0 : 1;
		bestTex = &iDoor.faceTexture;
		bestUvRect = &iDoor.faceUvRect;
	}
	if (iLateral.valid && iLateral.t < bestT && iLateral.t < iCtx.currentZ && iLateral.t <= iCtx.maxDistance) {
		bestT = iLateral.t;
		bestU = iLateral.wallU;
		bestSide = iLateral.side;
		bestTex = &iDoor.lateralTexture;
		bestUvRect = &iDoor.lateralUvRect;
	}
	if (bestTex == nullptr || !*bestTex || bestUvRect == nullptr)
		return false;
	emitStripe(ioData, iCol, iStripeX, iStripePxWidth, iHorizonY, iVp, bestT, bestSide, bestU, iWallHeightScale,
			   *bestTex, *bestUvRect, iDoor.tint, iDoor.entityId);
	return true;
}

static auto buildDoorGeom(const RaycastDoorData& iDoor) -> DoorGeom {
	constexpr float kPlatePixelMargin = 1.f / 64.f;
	const bool slideAlongY = iDoor.openingDirection <= 1;
	const float slideSign = (iDoor.openingDirection == 0 || iDoor.openingDirection == 2) ? 1.f : -1.f;
	const float plateAlongSlide = slideSign * iDoor.plateOffset * (1.f + kPlatePixelMargin);
	return {.cellMinX = iDoor.cellCenter.x() - 0.5f,
			.cellMaxX = iDoor.cellCenter.x() + 0.5f,
			.cellMinY = iDoor.cellCenter.y() - 0.5f,
			.cellMaxY = iDoor.cellCenter.y() + 0.5f,
			.plateAlongSlide = plateAlongSlide,
			.slideSign = slideSign,
			.slideAlongY = slideAlongY};
}

}// namespace detail_rendererraycast

void RendererRaycast::drawDoors(std::span<const RaycastDoorData> iDoors) {
	OWL_PROFILE_FUNCTION()

	if (!mp_data || !mp_data->sceneOpen) {
		OWL_CORE_WARN_ONCE("RendererRaycast: drawDoors called outside beginScene/endScene.")
		return;
	}
	if (iDoors.empty())
		return;
	emitBackdropIfNeeded(*mp_data);

	const math::vec2 vp{static_cast<float>(mp_data->viewport.x()), static_cast<float>(mp_data->viewport.y())};
	const uint32_t numRays = (mp_data->config.numRays > 0) ? mp_data->config.numRays : mp_data->viewport.x();
	if (numRays == 0)
		return;
	const float stripePxWidth = vp.x() / static_cast<float>(numRays);
	const float horizonY = computeHorizonY(*mp_data);
	const float maxDistance = std::max(1.f, mp_data->config.maxDistance);
	const math::vec2& dir = mp_data->cameraDir2D;
	const math::vec2& plane = mp_data->cameraPlane2D;

	for (const auto& door: iDoors) {
		if (!door.faceTexture && !door.lateralTexture)
			continue;
		const DoorGeom geom = buildDoorGeom(door);
		const float wallHeightScale = std::max(0.f, door.wallHeight);
		bool doorEmittedAny = false;
		for (uint32_t col = 0; col < numRays; ++col) {
			const float cameraX = 2.f * (static_cast<float>(col) + 0.5f) / static_cast<float>(numRays) - 1.f;
			const math::vec2 rayDir{dir.x() + plane.x() * cameraX, dir.y() + plane.y() * cameraX};
			const CubeHit cube = castCubeAabb(*mp_data, rayDir, geom);
			if (!cube.valid)
				continue;
			const PlateHit plate = tryPlateHit(*mp_data, rayDir, geom, cube, door);
			const LateralHit lateral = tryLateralHit(*mp_data, rayDir, geom, cube, door);
			const float currentZ = (col < mp_data->zBufferPerColumn.size()) ? mp_data->zBufferPerColumn[col]
																			: std::numeric_limits<float>::infinity();
			const DoorColumnCtx ctx{.rayDir = rayDir, .currentZ = currentZ, .maxDistance = maxDistance};
			const float stripeX = (static_cast<float>(col) + 0.5f) * stripePxWidth;
			if (renderDoorColumn(*mp_data, col, stripeX, stripePxWidth, horizonY, vp, wallHeightScale, geom, plate,
								 lateral, ctx, door)) {
				mp_data->stats.doorStripeCount++;
				doorEmittedAny = true;
			}
		}
		if (doorEmittedAny)
			mp_data->stats.doorCount++;
	}
}

inline namespace detail_rendererraycast {

// Screen span of a visible sprite, shared by the GPU and the CPU sprite paths.
struct PlacedSprite {
	size_t spriteIdx;
	float depth;
	float left;
	float right;
	float centerY;
	float height;
	std::array<float, 4> uv;// Left, right, bottom, top.
	int colStart;
	int colEnd;
};

// One instanced draw of the sprites sorted far to near on the GPU; false when the CPU stripes must draw them.
static auto drawSpritesGpu(State& ioData, std::span<const RaycastSpriteData> iSprites,
						   std::span<const PlacedSprite> iPlaced, const uint32_t iNumRays, const float iStripePxWidth)
		-> bool {
	auto& state = ioData;
	if (!state.spriteDrawData || !state.spriteParams || !state.spriteSort ||
		iPlaced.size() > utils::BitonicSortPass::kSortSize)
		return false;
	thread_local std::vector<shared<gpu::Texture2D>> textures;
	thread_local std::vector<GpuSprite> sprites;
	thread_local std::vector<utils::BitonicSortPass::Item> order;
	textures.clear();
	sprites.clear();
	order.clear();
	for (const auto& placed: iPlaced) {
		const auto& source = iSprites[placed.spriteIdx];
		auto texture = std::dynamic_pointer_cast<gpu::Texture2D>(source.texture);
		if (!texture)
			return false;
		auto slot = std::ranges::find(textures, texture);
		if (slot == textures.end()) {
			if (textures.size() >= g_spriteTextureSlots)
				return false;
			textures.push_back(std::move(texture));
			slot = std::prev(textures.end());
		}
		order.push_back({.key = -placed.depth, .value = static_cast<uint32_t>(sprites.size())});
		sprites.push_back({.rect = math::vec4{placed.left, placed.centerY, placed.right, placed.height},
						   .uv = math::vec4{placed.uv[0], placed.uv[1], placed.uv[2], placed.uv[3]},
						   .color = applyFog(ioData, source.tint, computeFogFactor(ioData, placed.depth)),
						   .depth = placed.depth,
						   .textureSlot = static_cast<int32_t>(std::distance(textures.begin(), slot)),
						   .entityId = source.entityId,
						   .deviceDepth = raycast::deviceDepth(placed.depth)});
	}
	const auto count = static_cast<uint32_t>(sprites.size());
	if (count > state.spriteCapacity || !state.spritesSsbo) {
		state.spriteCapacity = std::max(count, std::max(state.spriteCapacity * 2, 64u));
		state.spritesSsbo = gpu::StorageBuffer::create((*ioData.device),
													   state.spriteCapacity * static_cast<uint32_t>(sizeof(GpuSprite)),
													   2, "RendererRaycastSprites");
	}
	if (iNumRays > state.columnCapacity || !state.columnDepthsSsbo) {
		state.columnCapacity = std::max(iNumRays, 256u);
		state.columnDepthsSsbo = gpu::StorageBuffer::create((*ioData.device),
															state.columnCapacity * static_cast<uint32_t>(sizeof(float)),
															4, "RendererRaycastSprites");
	}
	if (!state.spritesSsbo || !state.columnDepthsSsbo)
		return false;
	state.zBufferPerColumn.resize(iNumRays, std::numeric_limits<float>::infinity());
	// The order is sorted on the GPU before the draw reads it; the sort's dispatch ends the current pass.
	state.spriteSort->sort(order);
	if (!state.spriteSort->getBuffer())
		return false;
	(*ioData.renderer).get2D().nextBatch();
	const gpu::RendererDescriptors::ScopedActive scoped{(*ioData.device), spriteBlockId()};
	SpriteParamsUbo ubo{.viewProjection = state.viewProjection,
						.floats = math::vec4{iStripePxWidth, static_cast<float>(iNumRays), 0.f, 0.f},
						.spriteCount = count,
						.linearOutput = gpu::Framebuffer::isLinearTargetBound() ? 1 : 0};
	state.spriteParams->setData(&ubo, static_cast<uint32_t>(sizeof(SpriteParamsUbo)), 0);
	state.spriteParams->bind();
	state.spritesSsbo->setData(sprites.data(), count * static_cast<uint32_t>(sizeof(GpuSprite)), 0);
	state.columnDepthsSsbo->setData(state.zBufferPerColumn.data(), iNumRays * static_cast<uint32_t>(sizeof(float)), 0);
	state.spritesSsbo->bind(2u);
	state.spriteSort->getBuffer()->bind(3u);
	state.columnDepthsSsbo->bind(4u);
	gpu::beginRenderPass((*ioData.device));
	(*ioData.device).bindTextures(textures);
	(*ioData.device).drawDataInstanced(state.spriteDrawData, /*iIndexCount=*/6u, count);
	// The scratch list must not keep the textures alive past their owners (nor past the device).
	textures.clear();
	return true;
}

}// namespace detail_rendererraycast

inline namespace detail_rendererraycast {

struct ProjectedSprite {
	size_t spriteIdx;
	float transformX;
	float transformY;
};

static void projectSprites(State& ioData, std::span<const RaycastSpriteData> iSprites, const float iInvDet,
						   std::vector<ProjectedSprite>& oVisible) {
	const math::vec2& dir = ioData.cameraDir2D;
	const math::vec2& plane = ioData.cameraPlane2D;
	const float maxDistance = std::max(1.f, ioData.config.maxDistance);
	for (size_t i = 0; i < iSprites.size(); ++i) {
		const auto& sprite = iSprites[i];
		if (!sprite.texture)
			continue;
		const float dx = sprite.worldPosition.x() - ioData.cameraPos2D.x();
		const float dy = sprite.worldPosition.y() - ioData.cameraPos2D.y();
		const float transformX = iInvDet * (dir.y() * dx - dir.x() * dy);
		const float transformY = iInvDet * (-plane.y() * dx + plane.x() * dy);
		if (transformY <= g_MinPerpDist)
			continue;
		if (transformY > maxDistance)
			continue;
		oVisible.push_back({i, transformX, transformY});
	}
}

static auto columnDepth(const std::vector<float>& iZBuffer, const int iCol) -> float {
	return static_cast<size_t>(iCol) < iZBuffer.size() ? iZBuffer[static_cast<size_t>(iCol)]
													   : std::numeric_limits<float>::infinity();
}

static auto countSpriteStripes(State& ioData, const std::vector<float>& iZBuffer, const ProjectedSprite& iProjected,
							   const int iColStart, const int iColEnd) -> bool {
	bool anyColumn = false;
	for (int col = iColStart; col < iColEnd; ++col) {
		if (iProjected.transformY >= columnDepth(iZBuffer, col)) {
			ioData.stats.spriteOccludedCount++;
			continue;
		}
		ioData.stats.spriteStripeCount++;
		anyColumn = true;
	}
	return anyColumn;
}

static void placeSprites(State& ioData, std::span<const RaycastSpriteData> iSprites,
						 const std::vector<ProjectedSprite>& iVisible, const uint32_t iNumRays,
						 const float iStripePxWidth, std::vector<PlacedSprite>& oPlaced) {
	const math::vec2 vp{static_cast<float>(ioData.viewport.x()), static_cast<float>(ioData.viewport.y())};
	const float horizonY = computeHorizonY(ioData);
	const auto& zBuffer = ioData.zBufferPerColumn;
	for (const auto& projected: iVisible) {
		const auto& sprite = iSprites[projected.spriteIdx];
		const float invTy = 1.f / projected.transformY;
		const float spriteH = std::max(0.f, sprite.worldSize.y()) * vp.y() * invTy;
		const float spriteW = std::max(0.f, sprite.worldSize.x()) * vp.y() * invTy;
		if (spriteH < 1.f || spriteW < 1.f)
			continue;
		const float screenCenterX = vp.x() * 0.5f * (1.f + projected.transformX * invTy);
		const float screenLeft = screenCenterX - spriteW * 0.5f;
		const float screenRight = screenCenterX + spriteW * 0.5f;
		const int colStart = std::max(0, static_cast<int>(std::floor(screenLeft / iStripePxWidth)));
		const int colEnd =
				std::min(static_cast<int>(iNumRays), static_cast<int>(std::ceil(screenRight / iStripePxWidth)));
		if (colStart >= colEnd)
			continue;
		const auto& tc = sprite.textureCoords;
		const auto texSize = sprite.texture->getSize();
		const float halfU = texSize.x() > 0 ? 0.5f / static_cast<float>(texSize.x()) : 0.f;
		const float halfV = texSize.y() > 0 ? 0.5f / static_cast<float>(texSize.y()) : 0.f;
		if (!countSpriteStripes(ioData, zBuffer, projected, colStart, colEnd))
			continue;
		ioData.stats.spriteCount++;
		oPlaced.push_back({.spriteIdx = projected.spriteIdx,
						   .depth = projected.transformY,
						   .left = screenLeft,
						   .right = screenRight,
						   .centerY = horizonY + sprite.worldZOffset * vp.y() * invTy,
						   .height = spriteH,
						   .uv = {tc[0].x() + halfU, tc[1].x() - halfU, tc[0].y() + halfV, tc[3].y() - halfV},
						   .colStart = colStart,
						   .colEnd = colEnd});
	}
}

static void drawPlacedSprite(State& ioData, const RaycastSpriteData& iSource, const PlacedSprite& iSprite,
							 const float iStripePxWidth, const std::vector<float>& iZBuffer) {
	const float spriteW = iSprite.right - iSprite.left;
	// Sprites take the same fog tint as the walls / backdrop at their depth.
	const math::vec4 spriteTint = applyFog(ioData, iSource.tint, computeFogFactor(ioData, iSprite.depth));
	for (int col = iSprite.colStart; col < iSprite.colEnd; ++col) {
		if (iSprite.depth >= columnDepth(iZBuffer, col))
			continue;
		const float colCenterX = (static_cast<float>(col) + 0.5f) * iStripePxWidth;
		const float u = std::clamp((colCenterX - iSprite.left) / spriteW, 0.f, 1.f);
		const float uHit = iSprite.uv[0] + u * (iSprite.uv[1] - iSprite.uv[0]);
		math::Transform stripeTr;
		stripeTr.translation() = math::vec3{colCenterX, iSprite.centerY, 0.f};
		stripeTr.scale() = math::vec3{iStripePxWidth, iSprite.height, 1.f};
		const std::array<math::vec2, 4> stripeUv{
				math::vec2{uHit, iSprite.uv[2]},
				math::vec2{uHit, iSprite.uv[2]},
				math::vec2{uHit, iSprite.uv[3]},
				math::vec2{uHit, iSprite.uv[3]},
		};
		(*ioData.renderer)
				.get2D()
				.drawQuad({.transform = stripeTr,
						   .color = spriteTint,
						   .texture = iSource.texture,
						   .textureCoords = stripeUv,
						   .entityId = iSource.entityId});
	}
}

}// namespace detail_rendererraycast

void RendererRaycast::drawSprites(std::span<const RaycastSpriteData> iSprites) {
	OWL_PROFILE_FUNCTION()

	if (!mp_data || !mp_data->sceneOpen) {
		OWL_CORE_WARN_ONCE("RendererRaycast: drawSprites called outside beginScene/endScene.")
		return;
	}
	if (iSprites.empty())
		return;
	emitBackdropIfNeeded(*mp_data);

	const math::vec2& dir = mp_data->cameraDir2D;
	const math::vec2& plane = mp_data->cameraPlane2D;
	const float det = plane.x() * dir.y() - dir.x() * plane.y();
	if (std::abs(det) < 1e-8f)
		return;
	const float invDet = 1.f / det;

	thread_local std::vector<ProjectedSprite> visible;
	visible.clear();
	visible.reserve(iSprites.size());
	projectSprites(*mp_data, iSprites, invDet, visible);
	if (visible.empty())
		return;

	const uint32_t numRays = (mp_data->config.numRays > 0) ? mp_data->config.numRays : mp_data->viewport.x();
	if (numRays == 0)
		return;
	const float stripePxWidth = static_cast<float>(mp_data->viewport.x()) / static_cast<float>(numRays);
	const auto& zBuffer = mp_data->zBufferPerColumn;

	thread_local std::vector<PlacedSprite> placed;
	placed.clear();
	placeSprites(*mp_data, iSprites, visible, numRays, stripePxWidth, placed);
	if (placed.empty())
		return;

	if (drawSpritesGpu(*mp_data, iSprites, placed, numRays, stripePxWidth))
		return;

	// Painter's order: farther sprites first so closer sprites overdraw them.
	std::ranges::sort(
			placed, [](const PlacedSprite& iLhs, const PlacedSprite& iRhs) -> bool { return iLhs.depth > iRhs.depth; });
	for (const auto& sprite: placed)
		drawPlacedSprite(*mp_data, iSprites[sprite.spriteIdx], sprite, stripePxWidth, zBuffer);
}

void RendererRaycast::endScene() {
	if (!mp_data)
		return;
	mp_data->sceneOpen = false;
	flushDepth(*mp_data);
	// Renderer2D batch is flushed by the layer's onEndFrame.
}

void RendererRaycast::resetStats() {
	if (!mp_data)
		return;
	mp_data->stats = Statistics{};
}

auto RendererRaycast::getStats() -> Statistics {
	if (!mp_data)
		return Statistics{};
	return mp_data->stats;
}

}// namespace owl::renderer
