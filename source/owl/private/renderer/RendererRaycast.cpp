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
#include "renderer/Renderer2D.h"
#include "renderer/gpu/DrawData.h"
#include "renderer/gpu/Framebuffer.h"
#include "renderer/gpu/RenderCommand.h"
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

namespace {
// Identifier of this renderer's descriptor block, resolved once.
auto blockId() -> gpu::RendererId {
	static const gpu::RendererId sId = gpu::RendererDescriptors::getId("RendererRaycast");
	return sId;
}

// std140 layout — must match `StripeParams` in `raycast_stripe.slang`.
auto spriteBlockId() -> gpu::RendererId {
	static const gpu::RendererId sId = gpu::RendererDescriptors::getId("RendererRaycastSprites");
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
	int32_t pad = 0;
};

static_assert(sizeof(GpuSprite) == 64, "GpuSprite must match RaycastSprite in raycast_sprite.slang.");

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
};

shared<State> g_state;

// Side darkening factor applied to walls hit on a Y-cell-edge (gives a cheap "lighting" cue).
constexpr float g_YSideDarken = 0.7f;

// Numerical floor for perpendicular-distance to avoid division by zero on grazing rays.
constexpr float g_MinPerpDist = 1e-4f;

// Column depth without an opaque wall, as written by `raycast_dda.slang`.
constexpr float g_NoWallDepth = 1e30f;

// Squared-length floor used when picking a fallback for degenerate camera vectors.
constexpr float g_DirEpsilonSq = 1e-8f;

auto pickActiveLayerIndex(const scene::TilemapAsset& iTilemap) -> size_t {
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
auto cpuWalkColumn(const WallStripeContext& iCtx, const uint32_t iCol, std::vector<CpuColumnHit>& ioHits) -> void {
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
auto cpuEmitColumn(const WallStripeContext& iCtx, const uint32_t iCol, const std::vector<CpuColumnHit>& iHits) -> void {
	g_state->stats.stripeCount++;
	if (iHits.empty()) {
		g_state->stats.missCount++;
		return;
	}
	float opaqueDepth = std::numeric_limits<float>::infinity();
	for (const auto& hit: iHits) {
		if (!hit.transparent) {
			opaqueDepth = hit.perpDist;
			break;
		}
	}
	if (iCol < g_state->zBufferPerColumn.size())
		g_state->zBufferPerColumn[iCol] = opaqueDepth;

	const float stripeX = (static_cast<float>(iCol) + 0.5f) * iCtx.stripePxWidth;
	for (const auto& wallHit: std::ranges::reverse_view(iHits)) {
		g_state->stats.hitCount++;
		const float lineHeightUnit = std::floor((iCtx.viewport.y() / wallHit.perpDist) * 0.5f) * 2.f;
		const float lineHeight = lineHeightUnit * wallHit.wallHeight;
		const float screenCenterY = iCtx.horizonY + lineHeightUnit * (wallHit.wallHeight - 1.f) * 0.5f;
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
		Renderer2D::drawQuad({.transform = stripeTr,
							  .color = tint,
							  .texture = iCtx.atlas,
							  .textureCoords = stripeUv,
							  .entityId = iCtx.entityId});
	}
}

// CPU-side fallback that drives `Renderer2D::drawQuad` emission for every visible column.
void emitWallStripesCpu(const WallStripeContext& iCtx) {
	thread_local std::vector<CpuColumnHit> hits;
	for (uint32_t col = 0; col < iCtx.numRays; ++col) {
		cpuWalkColumn(iCtx, col, hits);
		cpuEmitColumn(iCtx, col, hits);
	}
}

// GPU stripe-emission path — consumes `RaycastDDAPass` output via the `raycast_stripe` shader. Returns false on failure.
auto emitWallStripesGpu(const WallStripeContext& iCtx) -> bool {
	if (!g_state->stripeDrawData || !g_state->stripeParams || !g_state->tileUvRectsSsbo)
		return false;

	Renderer2D::nextBatch();

	StripeParamsUbo ubo{};
	ubo.viewProjection = g_state->viewProjection;
	ubo.floats = math::vec4{iCtx.viewport.y(), iCtx.horizonY, iCtx.stripePxWidth, g_YSideDarken};
	ubo.numRays = iCtx.numRays;
	ubo.maxHits = utils::RaycastDDAPass::kMaxHitsPerColumn;
	ubo.entityId = iCtx.entityId;
	ubo.linearOutput = gpu::Framebuffer::isLinearTargetBound() ? 1 : 0;
	ubo.maps[0] = iCtx.opacity ? 1 : 0;

	// Column depths (occlusion) and stats from a CPU walk: a read-back of the GPU pass drains the frame.
	thread_local std::vector<CpuColumnHit> hits;
	g_state->zBufferPerColumn.resize(iCtx.numRays);
	for (uint32_t col = 0; col < iCtx.numRays; ++col) {
		cpuWalkColumn(iCtx, col, hits);
		g_state->stats.stripeCount++;
		if (hits.empty())
			g_state->stats.missCount++;
		else
			g_state->stats.hitCount += static_cast<uint32_t>(hits.size());
		const auto opaque =
				std::ranges::find_if(hits, [](const CpuColumnHit& iHit) -> bool { return !iHit.transparent; });
		g_state->zBufferPerColumn[col] = opaque == hits.end() ? g_NoWallDepth : opaque->perpDist;
	}

	const gpu::RendererDescriptors::ScopedActive scoped{blockId()};
	g_state->stripeParams->setData(&ubo, static_cast<uint32_t>(sizeof(StripeParamsUbo)), 0);
	g_state->stripeParams->bind();

	if (const auto& hitBuf = g_state->ddaPass->getHitCountBuffer())
		hitBuf->bind(/*iBinding=*/2u);
	if (const auto& colBuf = g_state->ddaPass->getColumnHitBuffer())
		colBuf->bind(/*iBinding=*/3u);
	g_state->tileUvRectsSsbo->bind(/*iBinding=*/4u);

	gpu::RenderCommand::beginBatch();
	const auto atlas = std::dynamic_pointer_cast<gpu::Texture2D>(iCtx.atlas);
	const std::array textures{atlas, iCtx.opacity ? iCtx.opacity : atlas};
	gpu::RenderCommand::bindTextures(textures);

	const uint32_t instanceCount = iCtx.numRays * utils::RaycastDDAPass::kMaxHitsPerColumn;
	gpu::RenderCommand::drawDataInstanced(g_state->stripeDrawData, /*iIndexCount=*/6u, instanceCount);
	gpu::RenderCommand::endBatch();
	return true;
}

}// namespace

namespace {

void initSpritePath() {
	if (gpu::RenderCommand::getApi() == gpu::RenderAPI::Type::Null)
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
	gpu::RendererDescriptors::declare("RendererRaycastSprites", bindings);
	g_state->spriteBlockReady = true;
	const gpu::RendererDescriptors::ScopedActive scoped{spriteBlockId()};
	g_state->spriteParams =
			gpu::UniformBuffer::create(static_cast<uint32_t>(sizeof(SpriteParamsUbo)), 0, "RendererRaycastSprites");
	g_state->spriteDrawData = gpu::DrawData::create();
	std::vector<uint32_t> indices = {0, 1, 2, 2, 3, 0};
	g_state->spriteDrawData->init({{"i_CornerIndex", gpu::ShaderDataType::Int}}, "raycast_sprite", indices,
								  "raycast_sprite", {.blendMode = gpu::BlendMode::Alpha});
	constexpr std::array<int32_t, 4> corners{0, 1, 2, 3};
	g_state->spriteDrawData->setVertexData(corners.data(), static_cast<uint32_t>(corners.size() * sizeof(int32_t)));
	g_state->spriteSort = mkUniq<utils::BitonicSortPass>();
	g_state->spriteSort->init();
}

}// namespace

void RendererRaycast::init() {
	if (g_state) {
		OWL_CORE_WARN("RendererRaycast: Already initiated.")
		g_state.reset();
	}
	g_state = mkShared<State>();
	g_state->ddaPass = mkUniq<utils::RaycastDDAPass>();
	g_state->ddaPass->init();

	{
		const std::array<gpu::BindingDecl, 5> bindings{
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
		};
		gpu::RendererDescriptors::declare("RendererRaycast", bindings);
		g_state->descriptorBlockReady = true;
	}

	const gpu::RendererDescriptors::ScopedActive scoped{blockId()};

	g_state->stripeParams =
			gpu::UniformBuffer::create(static_cast<uint32_t>(sizeof(StripeParamsUbo)), 0, "RendererRaycast");
	// Pre-allocated UV table — 4 KiB covers every realistic tileset (columns × rows; typical 8×8 or 16×16).
	constexpr uint32_t kTileUvCapacity = 4096u;
	g_state->tileUvRectsSsbo = gpu::StorageBuffer::create(kTileUvCapacity * static_cast<uint32_t>(sizeof(math::vec4)),
														  4, "RendererRaycast");
	g_state->tileUvRectsCpu.reserve(kTileUvCapacity);

	g_state->stripeDrawData = gpu::DrawData::create();
	{
		std::vector<uint32_t> indices = {0, 1, 2, 2, 3, 0};
		g_state->stripeDrawData->init({{"i_CornerIndex", gpu::ShaderDataType::Int}}, "raycast_stripe", indices,
									  "raycast_stripe", {});
		constexpr std::array<int32_t, 4> corners{0, 1, 2, 3};
		g_state->stripeDrawData->setVertexData(corners.data(), static_cast<uint32_t>(corners.size() * sizeof(int32_t)));
	}
	initSpritePath();
}

void RendererRaycast::shutdown() {
	if (!g_state)
		return;
	if (g_state->ddaPass)
		g_state->ddaPass->shutdown();
	g_state->stripeParams.reset();
	g_state->tileUvRectsSsbo.reset();
	g_state->stripeDrawData.reset();
	g_state->tileUvRectsCpu.clear();
	g_state->tileUvRectsCpu.shrink_to_fit();
	if (g_state->spriteSort)
		g_state->spriteSort->shutdown();
	g_state->spriteDrawData.reset();
	g_state->spriteParams.reset();
	g_state->spritesSsbo.reset();
	g_state->columnDepthsSsbo.reset();
	const bool wasReady = g_state->descriptorBlockReady;
	const bool spritesReady = g_state->spriteBlockReady;
	g_state.reset();
	if (wasReady)
		gpu::RendererDescriptors::release("RendererRaycast");
	if (spritesReady)
		gpu::RendererDescriptors::release("RendererRaycastSprites");
}

void RendererRaycast::beginScene(const Camera& iCamera, const math::vec2ui& iViewport, const RaycastConfig& iConfig) {
	OWL_PROFILE_FUNCTION()

	if (!g_state) {
		OWL_CORE_ERROR_ONCE("RendererRaycast: beginScene called before init.")
		return;
	}
	g_state->viewport = (iViewport.x() == 0 || iViewport.y() == 0) ? math::vec2ui{1, 1} : iViewport;
	g_state->config = iConfig;
	// Stripes are pixel-space, like Renderer2D's raycast layer setup — match its ortho instead of the world VP.
	const CameraOrtho ortho(0.f, static_cast<float>(g_state->viewport.x()), 0.f,
							static_cast<float>(g_state->viewport.y()));
	g_state->viewProjection = ortho.getViewProjection();

	const math::mat4 invView = inverse(iCamera.getView());
	const math::vec4 worldPos = invView * math::vec4{0.f, 0.f, 0.f, 1.f};
	const math::vec4 worldFwd = invView * math::vec4{0.f, 1.f, 0.f, 0.f};
	const math::vec4 worldRight = invView * math::vec4{1.f, 0.f, 0.f, 0.f};

	g_state->cameraPos2D = math::vec2{worldPos.x(), worldPos.y()};

	math::vec2 dir2D{worldFwd.x(), worldFwd.y()};
	if (dir2D.normSq() < g_DirEpsilonSq)
		dir2D = math::vec2{0.f, 1.f};
	g_state->cameraDir2D = dir2D.normalized();

	math::vec2 right2D{worldRight.x(), worldRight.y()};
	if (right2D.normSq() < g_DirEpsilonSq)
		right2D = math::vec2{1.f, 0.f};
	right2D.normalize();

	const float halfFovTan = std::tan(math::radians(iConfig.fovDegrees) * 0.5f);
	g_state->cameraPlane2D = right2D * halfFovTan;

	g_state->sceneOpen = true;
	g_state->backdropEmitted = false;
	const uint32_t numRaysActive = (iConfig.numRays > 0) ? iConfig.numRays : g_state->viewport.x();
	g_state->zBufferPerColumn.assign(numRaysActive, std::numeric_limits<float>::infinity());
}

namespace {
auto computeHorizonY() -> float {
	if (!g_state)
		return 0.f;
	return std::floor(static_cast<float>(g_state->viewport.y()) * 0.5f);
}

auto computeFogFactor(const float iPerpDist) -> float {
	if (!g_state)
		return 0.f;
	const float fogStart = g_state->config.fogStart;
	const float fogEnd = g_state->config.fogEnd;
	if (fogEnd <= fogStart)
		return 0.f;
	return std::clamp((iPerpDist - fogStart) / (fogEnd - fogStart), 0.f, 1.f);
}

// Lerp `iColor` toward `g_state->config.fogColor` by `iFogFactor`.
auto applyFog(const math::vec4& iColor, const float iFogFactor) -> math::vec4 {
	if (iFogFactor <= 0.f || !g_state)
		return iColor;
	const auto& fog = g_state->config.fogColor;
	const float k = iFogFactor;
	const float inv = 1.f - k;
	return math::vec4{iColor.x() * inv + fog.x() * k, iColor.y() * inv + fog.y() * k, iColor.z() * inv + fog.z() * k,
					  iColor.w()};
}

void emitTexturedBackdrop() {
	const math::vec2 vp{static_cast<float>(g_state->viewport.x()), static_cast<float>(g_state->viewport.y())};
	const float horizonY = computeHorizonY();
	const float halfH = std::max(1.f, horizonY);// pixel "height" of the camera above the floor
	const auto& cfg = g_state->config;
	const math::vec2& camPos = g_state->cameraPos2D;
	const math::vec2& camDir = g_state->cameraDir2D;
	const math::vec2& camPlane = g_state->cameraPlane2D;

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
			const float fogFactor = computeFogFactor(floorDist);
			const math::vec4 tint = applyFog(math::vec4{1.f, 1.f, 1.f, 1.f}, fogFactor);
			// Per-vertex UV order = BL, BR, TR, TL (matches `Quad2DData`).
			const std::array<math::vec2, 4> rowUv{uvL, uvR, uvR, uvL};
			Renderer2D::drawQuad({.transform = tr, .color = tint, .texture = cfg.floorTexture, .textureCoords = rowUv});
			g_state->stats.backdropScanlineCount++;
		}
	} else {
		math::Transform floorTransform;
		floorTransform.translation() = math::vec3{vp.x() * 0.5f, horizonY * 0.5f, 0.f};
		floorTransform.scale() = math::vec3{vp.x(), horizonY, 1.f};
		Renderer2D::drawQuad({.transform = floorTransform, .color = cfg.floorColor});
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
			const float fogFactor = computeFogFactor(ceilDist);
			const math::vec4 tint = applyFog(math::vec4{1.f, 1.f, 1.f, 1.f}, fogFactor);
			const std::array<math::vec2, 4> rowUv{uvL, uvR, uvR, uvL};
			Renderer2D::drawQuad(
					{.transform = tr, .color = tint, .texture = cfg.ceilingTexture, .textureCoords = rowUv});
			g_state->stats.backdropScanlineCount++;
		}
	} else {
		math::Transform skyTransform;
		const float skyHeight = vp.y() - horizonY;
		skyTransform.translation() = math::vec3{vp.x() * 0.5f, horizonY + skyHeight * 0.5f, 0.f};
		skyTransform.scale() = math::vec3{vp.x(), skyHeight, 1.f};
		Renderer2D::drawQuad({.transform = skyTransform, .color = cfg.ceilingColor});
	}
}

void emitBackdropIfNeeded() {
	if (!g_state || g_state->backdropEmitted)
		return;
	emitTexturedBackdrop();
	g_state->backdropEmitted = true;
}

}// namespace

void RendererRaycast::drawTilemapWalls(const scene::TilemapAsset& iTilemap,
									   [[maybe_unused]] const math::Transform& iTilemapWorldTransform,
									   const int iEntityId) {
	OWL_PROFILE_FUNCTION()

	if (!g_state || !g_state->sceneOpen) {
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

	g_state->stats.drawCalls++;

	emitBackdropIfNeeded();

	const float cellSize = (iTilemap.cellSize > 0.f) ? iTilemap.cellSize : 1.f;
	const float invCellSize = 1.f / cellSize;
	const float halfW = static_cast<float>(iTilemap.width) * 0.5f;
	const float halfH = static_cast<float>(iTilemap.height) * 0.5f;
	const math::vec2 camCellPos{
			g_state->cameraPos2D.x() * invCellSize + halfW,
			halfH - g_state->cameraPos2D.y() * invCellSize,
	};
	// Likewise, the ray direction's Y component is negated when expressed in cell space.
	const math::vec2 camCellDir{g_state->cameraDir2D.x(), -g_state->cameraDir2D.y()};
	const math::vec2 camCellPlane{g_state->cameraPlane2D.x(), -g_state->cameraPlane2D.y()};
	const uint32_t numRays = (g_state->config.numRays > 0) ? g_state->config.numRays : g_state->viewport.x();
	if (numRays == 0)
		return;
	const math::vec2 vp = {static_cast<float>(g_state->viewport.x()), static_cast<float>(g_state->viewport.y())};
	const float stripePxWidth = vp.x() / static_cast<float>(numRays);
	const float maxDistCells = std::max(1.f, g_state->config.maxDistance);
	// DDA needs an integer cell budget large enough to reach maxDistance even on near-axis rays.
	const int maxSteps = static_cast<int>(std::ceil(maxDistCells * 2.f));
	const float horizonY = computeHorizonY();
	const auto& tileset = *iTilemap.tileset;
	const auto& atlasTex = tileset.texture;

	// Cache-miss upload of the tilemap grid + tile metadata + per-tile UV rects (typically once per scene).
	if (g_state->ddaPass && (&iTilemap != g_state->cachedTilemap || &tileset != g_state->cachedTileset ||
							 layerIdx != g_state->cachedLayerIdx)) {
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
		g_state->ddaPass->update(flatGrid, iTilemap.width, iTilemap.height, tileMeta);

		if (g_state->tileUvRectsSsbo) {
			const uint32_t tileCount = std::max<uint32_t>(1u, tileset.tileCount());
			g_state->tileUvRectsCpu.resize(tileCount);
			for (uint32_t i = 0; i < tileCount; ++i) {
				const auto uv = tileset.getTileUv(i);
				g_state->tileUvRectsCpu[i] = math::vec4{uv[0].x(), uv[0].y(), uv[1].x(), uv[3].y()};
			}
			g_state->tileUvRectsSsbo->setData(g_state->tileUvRectsCpu.data(),
											  tileCount * static_cast<uint32_t>(sizeof(math::vec4)), 0);
		}

		g_state->cachedTilemap = &iTilemap;
		g_state->cachedTileset = &tileset;
		g_state->cachedLayerIdx = layerIdx;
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
	g_state->ddaPass->dispatch(params);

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

	const bool isNullBackend = (gpu::RenderCommand::getApi() == gpu::RenderAPI::Type::Null);
	if (!isNullBackend && emitWallStripesGpu(ctx))
		return;
	emitWallStripesCpu(ctx);
}

namespace {

// Slab-method intersection result for a single ray against an AABB.
struct SlabHit {
	float perpDist;///< Entry distance along the camera ray (perpendicular-to-plane).
	int side;///< 0 = X slab entered first, 1 = Y slab entered first.
	float wallU;///< Texture U fraction along the hit face (already flipped for Wolf3D convention).
	bool valid;///< False if the ray missed the AABB or the hit is behind the camera.
};

// Run the slab method on one AABB for one ray. Used by both `drawDynamicWalls` and `drawDoors`.
auto castRayAabb(const math::vec2& iRayDir, float iMinX, float iMaxX, float iMinY, float iMaxY) -> SlabHit {
	const float invDx = (std::abs(iRayDir.x()) < 1e-6f) ? std::copysign(1e30f, iRayDir.x() == 0.f ? 1.f : iRayDir.x())
														: 1.f / iRayDir.x();
	const float invDy = (std::abs(iRayDir.y()) < 1e-6f) ? std::copysign(1e30f, iRayDir.y() == 0.f ? 1.f : iRayDir.y())
														: 1.f / iRayDir.y();
	const float tx1 = (iMinX - g_state->cameraPos2D.x()) * invDx;
	const float tx2 = (iMaxX - g_state->cameraPos2D.x()) * invDx;
	const float tEnterX = std::min(tx1, tx2);
	const float tExitX = std::max(tx1, tx2);
	const float ty1 = (iMinY - g_state->cameraPos2D.y()) * invDy;
	const float ty2 = (iMaxY - g_state->cameraPos2D.y()) * invDy;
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
		const float hitY = g_state->cameraPos2D.y() + perpDist * iRayDir.y();
		wallU = (hitY - iMinY) / (iMaxY - iMinY);
		if (iRayDir.x() > 0.f)
			wallU = 1.f - wallU;
	} else {
		const float hitX = g_state->cameraPos2D.x() + perpDist * iRayDir.x();
		wallU = (hitX - iMinX) / (iMaxX - iMinX);
		if (iRayDir.y() < 0.f)
			wallU = 1.f - wallU;
	}
	wallU = std::clamp(wallU, 0.f, 1.f);
	return {.perpDist = perpDist, .side = side, .wallU = wallU, .valid = true};
}

void emitStripe(uint32_t iCol, float iStripeX, float iStripePxWidth, float iHorizonY, const math::vec2& iVp,
				float iPerpDist, int iSide, float iWallU, float iWallHeight, const shared<gpu::Texture>& iTexture,
				const math::vec4& iUvRect, const math::vec4& iTint, int iEntityId) {
	const float lineHeightUnit = std::floor((iVp.y() / iPerpDist) * 0.5f) * 2.f;
	const float lineHeight = lineHeightUnit * iWallHeight;
	const float screenCenterY = iHorizonY + lineHeightUnit * (iWallHeight - 1.f) * 0.5f;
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
	tint = applyFog(tint, computeFogFactor(iPerpDist));
	const std::array<math::vec2, 4> stripeUv{
			math::vec2{uHit, vBottom},
			math::vec2{uHit, vBottom},
			math::vec2{uHit, vTop},
			math::vec2{uHit, vTop},
	};
	Renderer2D::drawQuad({.transform = stripeTr,
						  .color = tint,
						  .texture = iTexture,
						  .textureCoords = stripeUv,
						  .entityId = iEntityId});
	if (iCol < g_state->zBufferPerColumn.size())
		g_state->zBufferPerColumn[iCol] = iPerpDist;
}

}// namespace

void RendererRaycast::drawDynamicWalls(std::span<const RaycastDynamicWallData> iWalls) {
	OWL_PROFILE_FUNCTION()

	if (!g_state || !g_state->sceneOpen) {
		OWL_CORE_WARN_ONCE("RendererRaycast: drawDynamicWalls called outside beginScene/endScene.")
		return;
	}
	if (iWalls.empty())
		return;
	emitBackdropIfNeeded();

	const math::vec2 vp{static_cast<float>(g_state->viewport.x()), static_cast<float>(g_state->viewport.y())};
	const uint32_t numRays = (g_state->config.numRays > 0) ? g_state->config.numRays : g_state->viewport.x();
	if (numRays == 0)
		return;
	const float stripePxWidth = vp.x() / static_cast<float>(numRays);
	const float horizonY = computeHorizonY();
	const float maxDistance = std::max(1.f, g_state->config.maxDistance);
	const math::vec2& dir = g_state->cameraDir2D;
	const math::vec2& plane = g_state->cameraPlane2D;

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
			const auto hit = castRayAabb(rayDir, minX, maxX, minY, maxY);
			if (!hit.valid)
				continue;
			if (hit.perpDist > maxDistance)
				continue;
			const float currentZ = (col < g_state->zBufferPerColumn.size()) ? g_state->zBufferPerColumn[col]
																			: std::numeric_limits<float>::infinity();
			if (hit.perpDist >= currentZ)
				continue;
			const float stripeX = (static_cast<float>(col) + 0.5f) * stripePxWidth;
			emitStripe(col, stripeX, stripePxWidth, horizonY, vp, hit.perpDist, hit.side, hit.wallU, wallHeightScale,
					   wall.texture, wall.uvRect, wall.tint, wall.entityId);
			g_state->stats.dynamicWallStripeCount++;
			wallEmittedAny = true;
		}
		if (wallEmittedAny)
			g_state->stats.dynamicWallCount++;
	}
}

namespace {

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

auto castCubeAabb(const math::vec2& iRayDir, const DoorGeom& iGeom) -> CubeHit {
	const float invDx = (std::abs(iRayDir.x()) < 1e-6f) ? std::copysign(1e30f, iRayDir.x() == 0.f ? 1.f : iRayDir.x())
														: 1.f / iRayDir.x();
	const float invDy = (std::abs(iRayDir.y()) < 1e-6f) ? std::copysign(1e30f, iRayDir.y() == 0.f ? 1.f : iRayDir.y())
														: 1.f / iRayDir.y();
	const float tx1 = (iGeom.cellMinX - g_state->cameraPos2D.x()) * invDx;
	const float tx2 = (iGeom.cellMaxX - g_state->cameraPos2D.x()) * invDx;
	const float tExitX = std::max(tx1, tx2);
	const float ty1 = (iGeom.cellMinY - g_state->cameraPos2D.y()) * invDy;
	const float ty2 = (iGeom.cellMaxY - g_state->cameraPos2D.y()) * invDy;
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

auto tryPlateHit(const math::vec2& iRayDir, const DoorGeom& iGeom, const CubeHit& iCube, const RaycastDoorData& iDoor)
		-> PlateHit {
	if (!iDoor.faceTexture)
		return {.t = 0.f, .pixelU = 0.f, .valid = false};
	if (iGeom.slideAlongY) {
		// N/S opening: plate at x = cx, extends along Y.
		if (std::abs(iRayDir.x()) <= 1e-6f)
			return {.t = 0.f, .pixelU = 0.f, .valid = false};
		const float t = (iDoor.cellCenter.x() - g_state->cameraPos2D.x()) * iCube.invDx;
		if (t < iCube.tNear || t > iCube.tFar || t <= 0.f)
			return {.t = 0.f, .pixelU = 0.f, .valid = false};
		const float hitY = g_state->cameraPos2D.y() + t * iRayDir.y();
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
	const float t = (iDoor.cellCenter.y() - g_state->cameraPos2D.y()) * iCube.invDy;
	if (t < iCube.tNear || t > iCube.tFar || t <= 0.f)
		return {.t = 0.f, .pixelU = 0.f, .valid = false};
	const float hitX = g_state->cameraPos2D.x() + t * iRayDir.x();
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

auto tryLateralHit(const math::vec2& iRayDir, const DoorGeom& iGeom, const CubeHit& iCube, const RaycastDoorData& iDoor)
		-> LateralHit {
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
		const float hitX = g_state->cameraPos2D.x() + iCube.tFar * iRayDir.x();
		wallU = hitX - iGeom.cellMinX;
		side = 1;// match standard Y-slab darkening
		if (iRayDir.y() < 0.f)
			wallU = 1.f - wallU;
	} else {
		const float hitY = g_state->cameraPos2D.y() + iCube.tFar * iRayDir.y();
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

auto renderDoorColumn(uint32_t iCol, float iStripeX, float iStripePxWidth, float iHorizonY, const math::vec2& iVp,
					  float iWallHeightScale, const DoorGeom& iGeom, const PlateHit& iPlate, const LateralHit& iLateral,
					  const DoorColumnCtx& iCtx, const RaycastDoorData& iDoor) -> bool {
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
	emitStripe(iCol, iStripeX, iStripePxWidth, iHorizonY, iVp, bestT, bestSide, bestU, iWallHeightScale, *bestTex,
			   *bestUvRect, iDoor.tint, iDoor.entityId);
	return true;
}

auto buildDoorGeom(const RaycastDoorData& iDoor) -> DoorGeom {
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

}// namespace

void RendererRaycast::drawDoors(std::span<const RaycastDoorData> iDoors) {
	OWL_PROFILE_FUNCTION()

	if (!g_state || !g_state->sceneOpen) {
		OWL_CORE_WARN_ONCE("RendererRaycast: drawDoors called outside beginScene/endScene.")
		return;
	}
	if (iDoors.empty())
		return;
	emitBackdropIfNeeded();

	const math::vec2 vp{static_cast<float>(g_state->viewport.x()), static_cast<float>(g_state->viewport.y())};
	const uint32_t numRays = (g_state->config.numRays > 0) ? g_state->config.numRays : g_state->viewport.x();
	if (numRays == 0)
		return;
	const float stripePxWidth = vp.x() / static_cast<float>(numRays);
	const float horizonY = computeHorizonY();
	const float maxDistance = std::max(1.f, g_state->config.maxDistance);
	const math::vec2& dir = g_state->cameraDir2D;
	const math::vec2& plane = g_state->cameraPlane2D;

	for (const auto& door: iDoors) {
		if (!door.faceTexture && !door.lateralTexture)
			continue;
		const DoorGeom geom = buildDoorGeom(door);
		const float wallHeightScale = std::max(0.f, door.wallHeight);
		bool doorEmittedAny = false;
		for (uint32_t col = 0; col < numRays; ++col) {
			const float cameraX = 2.f * (static_cast<float>(col) + 0.5f) / static_cast<float>(numRays) - 1.f;
			const math::vec2 rayDir{dir.x() + plane.x() * cameraX, dir.y() + plane.y() * cameraX};
			const CubeHit cube = castCubeAabb(rayDir, geom);
			if (!cube.valid)
				continue;
			const PlateHit plate = tryPlateHit(rayDir, geom, cube, door);
			const LateralHit lateral = tryLateralHit(rayDir, geom, cube, door);
			const float currentZ = (col < g_state->zBufferPerColumn.size()) ? g_state->zBufferPerColumn[col]
																			: std::numeric_limits<float>::infinity();
			const DoorColumnCtx ctx{.rayDir = rayDir, .currentZ = currentZ, .maxDistance = maxDistance};
			const float stripeX = (static_cast<float>(col) + 0.5f) * stripePxWidth;
			if (renderDoorColumn(col, stripeX, stripePxWidth, horizonY, vp, wallHeightScale, geom, plate, lateral, ctx,
								 door)) {
				g_state->stats.doorStripeCount++;
				doorEmittedAny = true;
			}
		}
		if (doorEmittedAny)
			g_state->stats.doorCount++;
	}
}

namespace {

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
auto drawSpritesGpu(std::span<const RaycastSpriteData> iSprites, std::span<const PlacedSprite> iPlaced,
					const uint32_t iNumRays, const float iStripePxWidth) -> bool {
	auto& state = *g_state;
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
						   .color = applyFog(source.tint, computeFogFactor(placed.depth)),
						   .depth = placed.depth,
						   .textureSlot = static_cast<int32_t>(std::distance(textures.begin(), slot)),
						   .entityId = source.entityId});
	}
	const auto count = static_cast<uint32_t>(sprites.size());
	if (count > state.spriteCapacity || !state.spritesSsbo) {
		state.spriteCapacity = std::max(count, std::max(state.spriteCapacity * 2, 64u));
		state.spritesSsbo = gpu::StorageBuffer::create(state.spriteCapacity * static_cast<uint32_t>(sizeof(GpuSprite)),
													   2, "RendererRaycastSprites");
	}
	if (iNumRays > state.columnCapacity || !state.columnDepthsSsbo) {
		state.columnCapacity = std::max(iNumRays, 256u);
		state.columnDepthsSsbo = gpu::StorageBuffer::create(state.columnCapacity * static_cast<uint32_t>(sizeof(float)),
															4, "RendererRaycastSprites");
	}
	if (!state.spritesSsbo || !state.columnDepthsSsbo)
		return false;
	state.zBufferPerColumn.resize(iNumRays, std::numeric_limits<float>::infinity());
	// The order is sorted on the GPU before the draw reads it; the sort's dispatch ends the current pass.
	state.spriteSort->sort(order);
	if (!state.spriteSort->getBuffer())
		return false;
	Renderer2D::nextBatch();
	const gpu::RendererDescriptors::ScopedActive scoped{spriteBlockId()};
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
	gpu::RenderCommand::beginBatch();
	gpu::RenderCommand::bindTextures(textures);
	gpu::RenderCommand::drawDataInstanced(state.spriteDrawData, /*iIndexCount=*/6u, count);
	gpu::RenderCommand::endBatch();
	// The scratch list must not keep the textures alive past their owners (nor past the device).
	textures.clear();
	return true;
}

}// namespace

namespace {

struct ProjectedSprite {
	size_t spriteIdx;
	float transformX;
	float transformY;
};

void projectSprites(std::span<const RaycastSpriteData> iSprites, const float iInvDet,
					std::vector<ProjectedSprite>& oVisible) {
	const math::vec2& dir = g_state->cameraDir2D;
	const math::vec2& plane = g_state->cameraPlane2D;
	const float maxDistance = std::max(1.f, g_state->config.maxDistance);
	for (size_t i = 0; i < iSprites.size(); ++i) {
		const auto& sprite = iSprites[i];
		if (!sprite.texture)
			continue;
		const float dx = sprite.worldPosition.x() - g_state->cameraPos2D.x();
		const float dy = sprite.worldPosition.y() - g_state->cameraPos2D.y();
		const float transformX = iInvDet * (dir.y() * dx - dir.x() * dy);
		const float transformY = iInvDet * (-plane.y() * dx + plane.x() * dy);
		if (transformY <= g_MinPerpDist)
			continue;
		if (transformY > maxDistance)
			continue;
		oVisible.push_back({i, transformX, transformY});
	}
}

auto columnDepth(const std::vector<float>& iZBuffer, const int iCol) -> float {
	return static_cast<size_t>(iCol) < iZBuffer.size() ? iZBuffer[static_cast<size_t>(iCol)]
													   : std::numeric_limits<float>::infinity();
}

auto countSpriteStripes(const std::vector<float>& iZBuffer, const ProjectedSprite& iProjected, const int iColStart,
						const int iColEnd) -> bool {
	bool anyColumn = false;
	for (int col = iColStart; col < iColEnd; ++col) {
		if (iProjected.transformY >= columnDepth(iZBuffer, col)) {
			g_state->stats.spriteOccludedCount++;
			continue;
		}
		g_state->stats.spriteStripeCount++;
		anyColumn = true;
	}
	return anyColumn;
}

void placeSprites(std::span<const RaycastSpriteData> iSprites, const std::vector<ProjectedSprite>& iVisible,
				  const uint32_t iNumRays, const float iStripePxWidth, std::vector<PlacedSprite>& oPlaced) {
	const math::vec2 vp{static_cast<float>(g_state->viewport.x()), static_cast<float>(g_state->viewport.y())};
	const float horizonY = computeHorizonY();
	const auto& zBuffer = g_state->zBufferPerColumn;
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
		if (!countSpriteStripes(zBuffer, projected, colStart, colEnd))
			continue;
		g_state->stats.spriteCount++;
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

void drawPlacedSprite(const RaycastSpriteData& iSource, const PlacedSprite& iSprite, const float iStripePxWidth,
					  const std::vector<float>& iZBuffer) {
	const float spriteW = iSprite.right - iSprite.left;
	// Sprites take the same fog tint as the walls / backdrop at their depth.
	const math::vec4 spriteTint = applyFog(iSource.tint, computeFogFactor(iSprite.depth));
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
		Renderer2D::drawQuad({.transform = stripeTr,
							  .color = spriteTint,
							  .texture = iSource.texture,
							  .textureCoords = stripeUv,
							  .entityId = iSource.entityId});
	}
}

}// namespace

void RendererRaycast::drawSprites(std::span<const RaycastSpriteData> iSprites) {
	OWL_PROFILE_FUNCTION()

	if (!g_state || !g_state->sceneOpen) {
		OWL_CORE_WARN_ONCE("RendererRaycast: drawSprites called outside beginScene/endScene.")
		return;
	}
	if (iSprites.empty())
		return;
	emitBackdropIfNeeded();

	const math::vec2& dir = g_state->cameraDir2D;
	const math::vec2& plane = g_state->cameraPlane2D;
	const float det = plane.x() * dir.y() - dir.x() * plane.y();
	if (std::abs(det) < 1e-8f)
		return;
	const float invDet = 1.f / det;

	thread_local std::vector<ProjectedSprite> visible;
	visible.clear();
	visible.reserve(iSprites.size());
	projectSprites(iSprites, invDet, visible);
	if (visible.empty())
		return;

	const uint32_t numRays = (g_state->config.numRays > 0) ? g_state->config.numRays : g_state->viewport.x();
	if (numRays == 0)
		return;
	const float stripePxWidth = static_cast<float>(g_state->viewport.x()) / static_cast<float>(numRays);
	const auto& zBuffer = g_state->zBufferPerColumn;

	thread_local std::vector<PlacedSprite> placed;
	placed.clear();
	placeSprites(iSprites, visible, numRays, stripePxWidth, placed);
	if (placed.empty())
		return;

	if (drawSpritesGpu(iSprites, placed, numRays, stripePxWidth))
		return;

	// Painter's order: farther sprites first so closer sprites overdraw them.
	std::ranges::sort(
			placed, [](const PlacedSprite& iLhs, const PlacedSprite& iRhs) -> bool { return iLhs.depth > iRhs.depth; });
	for (const auto& sprite: placed) drawPlacedSprite(iSprites[sprite.spriteIdx], sprite, stripePxWidth, zBuffer);
}

void RendererRaycast::endScene() {
	if (!g_state)
		return;
	g_state->sceneOpen = false;
	// Renderer2D batch is flushed by the layer's onEndFrame — nothing to do here.
}

void RendererRaycast::resetStats() {
	if (!g_state)
		return;
	g_state->stats = Statistics{};
}

auto RendererRaycast::getStats() -> Statistics {
	if (!g_state)
		return Statistics{};
	return g_state->stats;
}

}// namespace owl::renderer
